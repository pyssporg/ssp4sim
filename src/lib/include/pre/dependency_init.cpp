#include "pre/dependency_init.hpp"

#include "pre/pre_pipeline.hpp"
#include "pre/3_simulation_graph/elements/model_fmu.hpp"

#include "shared_config.hpp"
#include "utils/graph/graph.hpp"

#include "ssp4cpp/utils/log.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ssp4sim::pre
{
    namespace
    {
        using ssp4sim::utils::graph::Graph;
        using ssp4sim::utils::graph::Node;

        /// Concatenated output bytes of every member, used to detect that a
        /// cycle iteration no longer changes any published value.
        std::vector<std::byte> output_signature(
            const std::vector<graph::FmuModel *> &members,
            uint64_t time)
        {
            std::vector<std::byte> signature;
            for (auto *model : members)
            {
                const auto area = model->output_area->get_or_push(time);
                for (const auto &[name, connector] : model->outputs)
                {
                    (void)name;
                    const std::byte *item =
                        model->output_area->get_item(area, connector.index);
                    if (connector.type == types::DataType::string)
                    {
                        const auto &value = *reinterpret_cast<const std::string *>(item);
                        const auto *begin =
                            reinterpret_cast<const std::byte *>(value.data());
                        signature.insert(signature.end(), begin,
                                         begin + value.size());
                    }
                    else
                    {
                        signature.insert(signature.end(), item,
                                         item + connector.size);
                    }
                }
            }
            return signature;
        }
    } // namespace

    void initialize_dependency_order(SimulationGraph &graph,
                                     const SharedConfig &config)
    {
        std::vector<Node *> nodes;
        for (const auto &model : graph.get_models())
        {
            auto *fmu = dynamic_cast<graph::FmuModel *>(model.get());
            if (fmu != nullptr)
            {
                nodes.push_back(fmu);
            }
        }

        Graph analysis(std::move(nodes));
        analysis.analyze();

        const uint64_t start = config.fmu.start_time;
        const int iterations = config.initialization.iterations;

        for (std::size_t component : analysis.execution_order())
        {
            std::vector<graph::FmuModel *> members;
            members.reserve(analysis.sccs()[component].size());
            for (auto *node : analysis.sccs()[component])
            {
                members.push_back(dynamic_cast<graph::FmuModel *>(node));
            }

            if (!analysis.is_loop()[component])
            {
                auto *model = members.front();
                model->enter_init();
                model->pull_initial_inputs(start);
                model->exit_init();
                model->publish_initial_outputs(start);
                continue;
            }

            for (auto *model : members)
            {
                model->enter_init();
            }

            std::vector<std::byte> previous;
            bool converged = false;
            for (int iteration = 0; iteration < iterations; ++iteration)
            {
                for (auto *model : members)
                {
                    model->pull_initial_inputs(start);
                    model->publish_initial_outputs(start);
                }

                auto current = output_signature(members, start);
                if (iteration > 0 && current == previous)
                {
                    converged = true;
                    break;
                }
                previous = std::move(current);
            }

            if (!converged)
            {
                auto log = ssp4cpp::utils::log::make_logger(
                    "ssp4sim.pre.Initialization");
                LOG_WARNING(log,
                            "[{func}] Cyclic component of {} models did not "
                            "converge in {} iterations; frontier may be "
                            "approximate",
                            __func__,
                            members.size(),
                            iterations);
            }

            for (auto *model : members)
            {
                model->exit_init();
            }
        }
    }
}
