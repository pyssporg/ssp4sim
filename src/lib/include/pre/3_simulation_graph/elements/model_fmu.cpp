#include "model_fmu.hpp"

#include "signal/storage.hpp"
#include "utils/fmi/fmu_info.hpp"
#include "model_connection.hpp"
#include "model_connector.hpp"
#include "resolver/data_access_resolver.hpp"
#include "utils/time/timer.hpp"

#include <algorithm>
#include <memory>
#include <format>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace ssp4sim::graph
{

    FmuModel::FmuModel(std::string name,
                       std::unique_ptr<ssp4sim::handler::FmuInfo> fmu,
                       size_t maxOutputDerivativeOrder,
                       ssp4sim::FmuModelConfig config)
        : log(ssp4cpp::utils::log::make_logger(std::format("models.{}", name)))
    {
        this->fmu = std::move(fmu);
        this->name = std::move(name);
        this->maxOutputDerivativeOrder = maxOutputDerivativeOrder;
        this->model_config = std::move(config);
        forward_derivatives = model_config.forward_derivatives;
        fmu_logging = model_config.fmu_logging;

        input_area = std::make_unique<ssp4sim::signal::SignalStorage>(10, this->name + ".input");
        output_area = std::make_unique<ssp4sim::signal::SignalStorage>(200, this->name + ".output");
    }

    FmuModel::~FmuModel()
    {
        LOG_TRACE_L1(log, "[{func}] Destroying FmuModel", __func__);
        if (fmu && fmu->model)
        {
            fmu->model->terminate();
        }
    }

    std::string FmuModel::to_string() const
    {
        std::ostringstream oss;
        oss << "FmuModel { \n"
            << "Name: " << name
            << "\n}\n";
        return oss.str();
    }

    bool FmuModel::has_feedthrough_outputs() const
    {
        return std::any_of(connections.begin(), connections.end(),
            [](const ConnectionInfo &c) { return c.is_feedthrough; });
    }

    std::vector<ConnectionInfo*> FmuModel::feedthrough_connections()
    {
        std::vector<ConnectionInfo*> result;
        for (auto &c : connections)
        {
            if (c.is_feedthrough) result.push_back(&c);
        }
        return result;
    }

    ConnectorInfo *FmuModel::find_connector(VariableSide side,
                                            const std::string &variable)
    {
        auto &connectors = side == VariableSide::Input ? inputs : outputs;
        auto found = connectors.find(name + "." + variable);
        if (found == connectors.end())
        {
            // Tolerate a caller that already passed the qualified name.
            found = connectors.find(variable);
        }
        if (found == connectors.end())
        {
            return nullptr;
        }
        return &found->second;
    }

    const ConnectorInfo *FmuModel::find_connector(
        VariableSide side, const std::string &variable) const
    {
        const auto &connectors = side == VariableSide::Input ? inputs : outputs;
        auto found = connectors.find(name + "." + variable);
        if (found == connectors.end())
        {
            found = connectors.find(variable);
        }
        if (found == connectors.end())
        {
            return nullptr;
        }
        return &found->second;
    }

    std::string FmuModel::bare_connector_name(
        std::string_view connector_name) const
    {
        const std::string prefix = name + ".";
        if (connector_name.rfind(prefix, 0) == 0)
        {
            return std::string(connector_name.substr(prefix.size()));
        }
        return std::string(connector_name);
    }

    void FmuModel::enter_init()
    {
        LOG_TRACE_L1(log, "[{func}] FmuModel init {}", __func__, name);
        fmu->model->instantiate(false, fmu_logging); // visible, logging on

        LOG_TRACE_L1(log, "[{func}] Input area: {}", __func__, input_area->to_string());
        LOG_TRACE_L1(log, "[{func}] Output area: {}", __func__, output_area->to_string());

        LOG_DEBUG(log, "[{func}] setup_experiment: {model}", __func__, name);

        // The simulation may take one step beyond the stop_time. Some fmus may crash due to this
        // therfore tell the fmus that stop + one step should be ok
        if (!fmu->model->setup_experiment(model_config.start_time, model_config.end_time + model_config.timestep * 10, model_config.tolerance))
        {
            LOG_ERROR(log, "[{func}] setup_experiment failed for {model}, this may be due to a stop time that is larger than the DefaultExperiment specifed in the fmus. ", __func__, name);
            throw std::runtime_error(std::format("[{}] setup_experiment failed for {}", __func__, name));
        }

        LOG_DEBUG(log, "[{func}] enter_initialization_mode: {model}", __func__, name);
        if (!fmu->model->enter_initialization_mode())
        {
            LOG_ERROR(log, "[{func}] enter_initialization_mode failed for {model}", __func__, name);
            throw std::runtime_error(std::format("[{}] enter_initialization_mode failed for {}", __func__, name));
        }

        LOG_TRACE_L1(log, "[{func}] Setup input area", __func__);
        ConnectorInfo::set_initial_input_area(this->input_area.get(), this->inputs, 0);

        LOG_TRACE_L1(log, "[{func}] Set start values to fmu", __func__);
        ConnectorInfo::set_start_values(this->parameters);
        ConnectorInfo::set_start_values(this->inputs);
    }

    void FmuModel::exit_init()
    {
        LOG_TRACE_L1(log, "[{func}] FmuModel init {name}", __func__, name);
        LOG_DEBUG(log, "[{func}] exit_initialization_mode: {name}", __func__, name);
        if (!fmu->model->exit_initialization_mode())
        {
            LOG_ERROR(log, "[{func}] exit_initialization_mode failed for {name}", __func__, name);
            throw std::runtime_error(std::format("[{}] exit_initialization_mode failed for {}", __func__, name));
        }

        LOG_TRACE_L1(log, "[{func}] FmuModel init completed", __func__);
    }

    void FmuModel::pull_initial_inputs(uint64_t time)
    {
        auto target_area = input_area->get_or_push(time);

        if (access_resolver)
        {
            access_resolver->copy_model_inputs(this, target_area, time, time);
        }

        ConnectorInfo::write_data_to_model(inputs, input_area.get(), target_area);
    }

    void FmuModel::publish_initial_outputs(uint64_t time)
    {
        auto area = output_area->get_or_push(time);

        ConnectorInfo::read_values_from_model(outputs, output_area.get(), area);
        // mke sure to log the initialization data to make sure we can debug initialization
        output_area->flag_new_data(area);

        if (access_resolver)
        {
            access_resolver->mark_committed(this->id, time, area);
        }
    }

    uint64_t FmuModel::direct_feedthrough(uint64_t start)
    {
        LOG_WARNING(log, "[{func}] This solution is not ok. Doing direct feedthrough for all variables will overwrite inputs with outputs that are unset. It can only be done for the relevant algebraic loops. Nothing else!", __func__);

        auto target_area = input_area->get_or_push(start);

        IF_LOG({
            LOG_INFO(log, "[{func}] Propagating at start_time {start_time}, input_area {input_area} timestamp {timestamp}", __func__, start, target_area, input_area->ring->timestamps[target_area]);
        });

        if (access_resolver)
        {
            access_resolver->copy_model_inputs(this, target_area, start, start);
        }

        ConnectorInfo::write_data_to_model(inputs, input_area.get(), target_area);

        auto area = output_area->get_or_push(start);

        IF_LOG({
            LOG_INFO(log, "[{func}] Propagating at start_time {start}, output area {area} timestamp {timestamp}", __func__, start, area, output_area->ring->timestamps[area]);
        });

        ConnectorInfo::read_values_from_model(outputs, output_area.get(), area);

        if (access_resolver)
        {
            access_resolver->mark_committed(this->id, start, area);
        }
        return start;
    }

    void FmuModel::pre(uint64_t step_start, uint64_t step_end)
    {
        IF_LOG({
            LOG_TRACE_L1(log, "[{func}] Init. current_time {current_time}, step_start {step_start}", __func__, current_time, step_start);
        });

        auto target_area = input_area->push(step_start);

        if (access_resolver)
        {
            access_resolver->copy_model_inputs(this, target_area, step_start, step_end);
        }

        // Refresh tunable parameter base values before overrides transform
        // them, so a cleared override restores the start value.
        ConnectorInfo::copy_parameter_values(inputs, input_area.get(), target_area);

        ConnectorInfo::apply_overrides(inputs, input_area.get(), target_area);

        // record input data if record_inputs config is enabled; tunable
        // parameters live here too, so they are recorded with the inputs.
        if (record_inputs)
        {
            input_area->flag_new_data(target_area);
        }

        ConnectorInfo::write_data_to_model(inputs, input_area.get(), target_area);

        if (forward_derivatives)
        {
            auto model_timer = utils::time::Timer();
            ConnectorInfo::apply_input_derivatives(inputs, target_area);
            this->walltime_ns += model_timer.stop();
        }

        IF_LOG({
            LOG_TRACE_L1(log, "[{func}] Input area after pre: {input_area}", __func__, input_area->export_area(target_area));
        });
    }

    void FmuModel::post(uint64_t time)
    {
        IF_LOG({
            LOG_TRACE_L1(log, "[{func}] Store results, timestamp: {}", __func__, time);
        });

        auto area = output_area->push(time);

        ConnectorInfo::read_values_from_model(outputs, output_area.get(), area);
        ConnectorInfo::apply_overrides(outputs, output_area.get(), area);

        if (forward_derivatives && current_time != 0)
        {
            auto model_timer = utils::time::Timer();
            ConnectorInfo::fetch_output_derivatives(outputs, area);
            this->walltime_ns += model_timer.stop();
        }
        output_area->flag_new_data(area);

        // Commit this model's frontier: value bytes are fully written and visible
        // (D17 release-store). This is the deterministic anchor that lets the read
        // resolver return committed (not live-head) data to downstream consumers.
        if (access_resolver)
        {
            access_resolver->mark_committed(this->id, time, area);
        }

        IF_LOG({
            LOG_TRACE_L1(log, "[{func}] Output area after post: {area}", __func__, output_area->export_area(area));
        });
    }

    uint64_t FmuModel::step(StepData step_data)
    {
        IF_LOG({
            LOG_DEBUG(log, "[{func}] Init {name}, current_time {current_time}, stepdata: {stepdata}", __func__, name, current_time, step_data.to_string());
        });

        pre(step_data.start_time, step_data.end_time);
        IF_LOG({
            LOG_DEBUG(log, "[{func}] Step until {end_time}", __func__, step_data.end_time);
        });

        auto model_timer = utils::time::Timer();
        current_time = fmu->model->step_until(step_data.end_time);
        this->walltime_ns += model_timer.stop();

        post(step_data.end_time);

        IF_LOG({
            LOG_TRACE_L1(log, "[{func}] Completed, current_time:", __func__, current_time);
        });

        return current_time;
    }

    void FmuModel::serialize(serialize::Writer &out) const
    {
        if (!fmu || !fmu->fmi_instance || !fmu->model)
        {
            throw serialize::Error("serialize: model '" + name + "' has no FMU instance");
        }
        if (!input_area || !output_area)
        {
            throw serialize::Error("serialize: model '" + name +
                                   "' is missing an input or output storage");
        }

        const auto &instance = *fmu->fmi_instance;
        const std::string field_prefix = "model '" + name + "' ";
        serialize::write_text(out, instance.instance_name(),
                              field_prefix + "instance_name");
        serialize::write_text(out, instance.guid(), field_prefix + "guid");
        serialize::write_text(out, instance.model_identifier(),
                              field_prefix + "model_identifier");
        out.write_u64(current_time);

        const std::vector<std::byte> state = fmu->model->serialize_fmu_state();
        out.write_blob(std::span<const std::byte>(state));

        input_area->serialize(out);
        output_area->serialize(out);
    }

    void FmuModel::deserialize(serialize::Reader &in)
    {
        const std::string field_prefix = "model '" + name + "' ";
        const std::string instance_name =
            serialize::read_text(in, field_prefix + "instance_name");
        const std::string guid =
            serialize::read_text(in, field_prefix + "guid");
        const std::string model_identifier =
            serialize::read_text(in, field_prefix + "model_identifier");
        const std::uint64_t current_time_ns = in.read_u64();

        const auto state_span = in.read_blob();

        if (!fmu || !fmu->fmi_instance || !fmu->model)
        {
            throw serialize::Error("serialize: model '" + name + "' has no FMU instance");
        }

        const auto &instance = *fmu->fmi_instance;
        serialize::require_equal(field_prefix + "instance_name",
                                 instance.instance_name(), instance_name);
        serialize::require_equal(field_prefix + "guid", instance.guid(), guid);
        serialize::require_equal(field_prefix + "model_identifier",
                                 instance.model_identifier(),
                                 model_identifier);
        if (!input_area || !output_area)
        {
            throw serialize::Error("serialize: model '" + name +
                                   "' is missing an input or output storage");
        }

        try
        {
            fmu->model->restore_fmu_state(state_span);
            fmu->model->set_current_time(current_time_ns);
            current_time = current_time_ns;
            input_area->deserialize(in);
            output_area->deserialize(in);
        }
        catch (const serialize::Error &)
        {
            throw;
        }
        catch (const std::exception &error)
        {
            throw serialize::Error(error.what());
        }
    }

    uint64_t FmuModel::invoke(StepData step_data)
    {
        return step(step_data);
    }

}
