#include "simulator_core.hpp"

#include "ssp4cpp/ssp.hpp"
#include "ssp4cpp/utils/log.hpp"

#include "pre/pre_pipeline.hpp"
#include "pre/initialization/initialization_strategy.hpp"
#include "pre/3_simulation_graph/elements/model_fmu.hpp"
#include "simulation/sim_setup.hpp"
#include "simulation/snapshot/snapshot.hpp"
#include "executor/executor_base.hpp"

#include "simulation/signal/sinks/csv_recorder_sink.hpp"
#include "simulation/signal/sinks/sqlite_recorder_sink.hpp"
#include "simulation/signal/recorder.hpp"

#include "utils/fmi/data_type_traits.hpp"
#include "utils/io/io.hpp"
#include "utils/primitives/map.hpp"
#include "utils/primitives/uuid.hpp"
#include "utils/time/time.hpp"

#include <algorithm>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace ssp4sim
{
    SnapshotError::SnapshotError(std::string code_value, const std::string &message)
        : std::runtime_error(message), code(std::move(code_value))
    {
    }

    OverrideError::OverrideError(std::string code_value, const std::string &message)
        : std::runtime_error(message), code(std::move(code_value))
    {
    }

    struct SimulatorCore::Impl
    {
        ssp4cpp::utils::log::Logger *log = nullptr;

        // Destruction is reversed: recorder and graph are released before
        // `conf` and `ssp`, which they were built from.
        std::unique_ptr<ssp4cpp::Ssp> ssp;
        std::unique_ptr<SharedConfig> conf;
        std::string session_uuid;
        std::vector<RecordedArtifact> artifacts;

        pre::SimulationGraph sim_graph; // model graph
        pre::SimulationData sim;        // executors, access rules

        std::unique_ptr<signal::DataRecorder> recorder;

        std::shared_ptr<graph::Invocable> simulation_node;

        bool initialized = false;
        bool started = false;
        bool finished = false;

        uint64_t sim_time_ns = 0;

        /// Computed once on the first snapshot call and reused afterwards.
        std::optional<std::string> ssp_fingerprint;

        const std::string &ensure_ssp_fingerprint()
        {
            if (!ssp_fingerprint)
            {
                ssp_fingerprint = snapshot::fingerprint(conf->ssp_path);
            }
            return *ssp_fingerprint;
        }

        /// Advance one step bounded by `limit_ns` and end_time. No pacing.
        bool step_to(uint64_t limit_ns)
        {
            const uint64_t end_time = conf->fmu.end_time;

            if (sim_time_ns >= end_time)
            {
                return true;
            }

            if (limit_ns <= sim_time_ns)
            {
                return false;
            }

            uint64_t step_end = sim_time_ns + conf->fmu.timestep;
            step_end = std::min(step_end, limit_ns);
            step_end = std::min(step_end, end_time);

            simulation_node->invoke(graph::StepData(sim_time_ns, step_end));
            sim_time_ns = step_end;

            return sim_time_ns >= end_time;
        }
    };

    SimulatorCore::SimulatorCore(SharedConfig config,
                                         ssp4cpp::utils::log::Logger *log)
        : p(std::make_unique<Impl>())
    {
        p->log = log ? log : config.log;
        LOG_INFO(p->log, "[{func}] Setting up simulation core", __func__);

        LOG_DEBUG(p->log, "[{func}] - Config loaded", __func__);

        p->conf = std::make_unique<SharedConfig>(std::move(config));

        LOG_INFO(p->log, "[{func}] - Working directory: {}", __func__, p->conf->working_dir.c_str());

        std::filesystem::create_directories(p->conf->working_dir);

        if (!p->conf->log_file.parent_path().empty())
        {
            std::filesystem::create_directories(p->conf->log_file.parent_path());
        }

        if (p->conf->level_terminal != "disable")
        {
            ssp4cpp::utils::log::add_console(quill::loglevel_from_string(p->conf->level_terminal));
        }

        if (p->conf->level_file != "disable")
        {
            ssp4cpp::utils::log::add_file_sink(p->conf->log_file.string(), quill::loglevel_from_string(p->conf->level_file));
        }

        if (p->conf->level_json != "disable")
        {
            ssp4cpp::utils::log::add_json_sink(p->conf->log_file.string() + ".json", quill::loglevel_from_string(p->conf->level_json));
        }

        if (p->conf->level_cutelog != "disable")
        {
            try
            {
                ssp4cpp::utils::log::add_cutelog_sink("127.0.0.1", 19996, quill::loglevel_from_string(p->conf->level_cutelog));
            }
            catch (const std::exception &e)
            {
                LOG_WARNING(p->log, "[{func}] Cutelog sink disabled: {}", __func__, e.what());
            }
        }

        ssp4cpp::utils::log::init_logging();

        p->log = ssp4cpp::utils::log::make_logger("ssp4sim.Simulator");

        LOG_DEBUG(p->log, "[{func}] - Importing SSP", __func__);
        p->ssp = std::make_unique<ssp4cpp::Ssp>(p->conf->ssp_path, p->conf->ssd);
        LOG_DEBUG(p->log, "[{func}] -- SSP: {ssp}", __func__, p->ssp->to_string());

        LOG_INFO(p->log, "[{func}] Creating simulation", __func__);

        p->session_uuid = utils::make_uuid_v4();

        if (p->conf->enable_recording)
        {
            p->recorder = std::make_unique<signal::DataRecorder>(p->conf->wait_for_recorder);

            if (p->conf->csv.enable)
            {
                p->recorder->add_sink(std::make_unique<signal::CsvRecorderSink>(p->conf->csv.file, p->conf->csv.interval, p->conf->csv.flush_interval, p->conf->record_derivatives));
            }

            if (p->conf->sqlite.enable)
            {
                p->recorder->add_sink(std::make_unique<signal::SqliteWALRecorderSink>(p->conf->working_dir, p->session_uuid, p->conf->sqlite.file, p->conf->record_derivatives, p->conf->sqlite.flush_interval));
            }
        }

        p->sim_time_ns = p->conf->fmu.start_time;
    }

    SimulatorCore::~SimulatorCore() = default;

    bool SimulatorCore::initialized() const noexcept
    {
        return p->initialized;
    }

    void SimulatorCore::init()
    {
        if (p->initialized)
        {
            throw std::logic_error("SimulatorCore::init() called twice");
        }

        LOG_INFO(p->log, "[{func}] Initializing simulation", __func__);

        p->sim_graph = pre::build_simulation_graph(p->ssp.get(), p->conf.get());

        // set up executors, data access rules, data recording mechanisms
        p->sim = pre::setup_sim_behaviour(p->sim_graph.models, p->recorder.get(), p->conf.get());
        p->simulation_node = p->sim.execution_node;

        LOG_INFO(p->log, "[{func}] - Init simulation graph", __func__);
        auto strategy = pre::make_initialization_strategy(
            p->conf->initialization.method);
        pre::InitializationContext context{
            p->sim_graph, *p->conf, *p->simulation_node};
        strategy->initialize(context);

        if (p->recorder)
        {
            LOG_INFO(p->log, "[{func}] - Initializing recorder", __func__);
            p->recorder->init();
            p->artifacts = p->recorder->artifacts();
        }

        p->initialized = true;
    }

    const std::string &SimulatorCore::session_id() const noexcept
    {
        return p->session_uuid;
    }

    const std::vector<RecordedArtifact> &SimulatorCore::artifacts() const noexcept
    {
        return p->artifacts;
    }

    void SimulatorCore::start()
    {
        if (!p->initialized)
        {
            throw std::logic_error(
                "SimulatorCore::start() called before init()");
        }

        if (p->started || p->finished)
        {
            throw std::logic_error(
                "SimulatorCore::start() called more than once");
        }

        if (p->conf->fmu.timestep == 0)
        {
            throw std::runtime_error(
                "SimulatorCore::start(): simulation.timestep must be greater than zero");
        }

        if (p->recorder)
        {
            p->recorder->start_recording();
        }

        p->started = true;
    }

    bool SimulatorCore::step()
    {
        if (!p->started || p->finished)
        {
            throw std::logic_error(
                "SimulatorCore::step() called before start() or after finish()");
        }

        if (p->sim_time_ns >= p->conf->fmu.end_time)
        {
            return true;
        }

        return p->step_to(p->sim_time_ns + p->conf->fmu.timestep);
    }

    bool SimulatorCore::advance_to(uint64_t target_ns)
    {
        if (!p->started || p->finished)
        {
            throw std::logic_error(
                "SimulatorCore::advance_to() called before start() or after finish()");
        }

        const uint64_t end_time = p->conf->fmu.end_time;
        if (target_ns > end_time)
        {
            target_ns = end_time;
        }

        if (p->sim_time_ns >= end_time)
        {
            return true;
        }

        while (p->sim_time_ns < target_ns)
        {
            if (p->step_to(target_ns))
            {
                return true;
            }
        }

        return false;
    }

    uint64_t SimulatorCore::sim_time_ns() const noexcept
    {
        return p->sim_time_ns;
    }

    uint64_t SimulatorCore::end_time_ns() const noexcept
    {
        return p->conf ? p->conf->fmu.end_time : 0;
    }

    std::vector<OverrideTarget> SimulatorCore::override_targets() const
    {
        if (!p->initialized)
        {
            throw std::logic_error(
                "SimulatorCore::override_targets() called before init()");
        }

        std::vector<OverrideTarget> targets;
        for (const auto &model_entry : p->sim_graph.models)
        {
            const auto *model = p->sim_graph.find_model(model_entry.first);
            if (model == nullptr)
            {
                continue;
            }

            for (const auto &[name, connector] : model->inputs)
            {
                targets.push_back(OverrideTarget{
                    VariableSide::Input, model_entry.first,
                    model->bare_connector_name(name),
                    utils::fmi::is_scalable(connector.type)});
            }
            for (const auto &[name, connector] : model->outputs)
            {
                targets.push_back(OverrideTarget{
                    VariableSide::Output, model_entry.first,
                    model->bare_connector_name(name),
                    utils::fmi::is_scalable(connector.type)});
            }
        }
        return targets;
    }

    void SimulatorCore::apply_override(VariableSide side,
                                       const std::string &model_name,
                                       const std::string &name,
                                       double k, double m)
    {
        if (!p->initialized)
        {
            throw std::logic_error(
                "SimulatorCore::apply_override() called before init()");
        }

        auto *model = p->sim_graph.find_model(model_name);
        if (model == nullptr)
        {
            throw OverrideError(
                "unknown_variable",
                "unknown model \"" + model_name + "\"");
        }

        auto *connector = model->find_connector(side, name);
        if (connector == nullptr)
        {
            throw OverrideError(
                "unknown_variable",
                "unknown variable \"" + name + "\" on model \"" +
                    model_name + "\"");
        }
        if (!utils::fmi::is_scalable(connector->type))
        {
            throw OverrideError(
                "unsupported_type",
                "variable \"" + name + "\" on model \"" + model_name +
                    "\" has unsupported type " + connector->type.to_string());
        }

        connector->override = Override{k, m};
    }

    void SimulatorCore::clear_override(VariableSide side,
                                       const std::string &model_name,
                                       const std::string &name)
    {
        if (!p->initialized)
        {
            throw std::logic_error(
                "SimulatorCore::clear_override() called before init()");
        }

        auto *model = p->sim_graph.find_model(model_name);
        if (model == nullptr)
        {
            throw OverrideError(
                "unknown_variable",
                "unknown model \"" + model_name + "\"");
        }

        auto *connector = model->find_connector(side, name);
        if (connector == nullptr)
        {
            throw OverrideError(
                "unknown_variable",
                "unknown variable \"" + name + "\" on model \"" +
                    model_name + "\"");
        }

        connector->override.reset();
    }

    bool SimulatorCore::save_snapshot(const std::filesystem::path &path)
    {
        if (!p->initialized)
        {
            throw std::logic_error(
                "SimulatorCore::save_snapshot() called before init()");
        }

        snapshot::Context context;
        context.conf = p->conf.get();
        context.graph = &p->sim_graph;
        context.sim_time_ns = &p->sim_time_ns;
        context.fingerprint = &p->ensure_ssp_fingerprint();

        (void)snapshot::save(context, path);
        return true;
    }

    void SimulatorCore::load_snapshot(const std::filesystem::path &path)
    {
        if (!p->initialized)
        {
            throw std::logic_error(
                "SimulatorCore::load_snapshot() called before init()");
        }

        if (p->started || p->finished)
        {
            throw std::logic_error(
                "SimulatorCore::load_snapshot() requires an initialized, "
                "unstarted, unfinished core");
        }

        snapshot::Context context;
        context.conf = p->conf.get();
        context.graph = &p->sim_graph;
        context.sim_time_ns = &p->sim_time_ns;
        context.fingerprint = &p->ensure_ssp_fingerprint();

        snapshot::load(context, path);

        // Initialization may have queued frontier samples before the restored
        // time; they must not appear in the resumed run's recording.
        if (p->recorder)
        {
            p->recorder->discard_pending();
        }
    }

    void SimulatorCore::finish()
    {
        if (p->finished)
        {
            return;
        }

        p->finished = true;

        log_model_walltimes();

        if (p->recorder)
        {
            p->recorder->stop_recording();
        }
    }

    void SimulatorCore::log_model_walltimes() const
    {
        uint64_t total_model_time = 0;

        for (const auto &[key, node] : p->sim_graph.models)
        {
            const auto model_walltime = node->walltime_ns;
            LOG_INFO(p->log, "[{func}] Model {model} walltime: {walltime}",
                     __func__, node->name, utils::time::ns_to_s(model_walltime));
            total_model_time += model_walltime;
        }

        LOG_INFO(p->log, "[{func}] Model walltime: {walltime}", __func__,
                 utils::time::ns_to_s(total_model_time));
    }
}
