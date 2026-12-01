#include "pre/dependency_init.hpp"

#include "pre/pre_pipeline.hpp"
#include "pre/3_simulation_graph/elements/model_fmu.hpp"

#include "shared_config.hpp"
#include "utils/graph/graph.hpp"

#include "ssp4cpp/utils/log.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace ssp4sim::pre
{
    namespace
    {
        using ssp4sim::utils::graph::Graph;
        using ssp4sim::utils::graph::Node;

        /// Published output values at one initialization turn. Real values are
        /// compared with tolerance; every other type is compared exactly.
        struct OutputSnapshot
        {
            std::vector<double> reals;
            std::vector<std::byte> exact;
        };

        OutputSnapshot capture_outputs(
            const std::vector<graph::FmuModel *> &members,
            uint64_t time)
        {
            OutputSnapshot snapshot;
            for (auto *model : members)
            {
                const auto area = model->output_area->get_or_push(time);
                for (const auto &[name, connector] : model->outputs)
                {
                    (void)name;
                    const std::byte *item =
                        model->output_area->get_item(area, connector.index);
                    if (connector.type == types::DataType::real)
                    {
                        double value = 0.0;
                        std::memcpy(&value, item, sizeof(value));
                        snapshot.reals.push_back(value);
                    }
                    else if (connector.type == types::DataType::string)
                    {
                        const auto &value = *reinterpret_cast<const std::string *>(item);
                        const auto *begin =
                            reinterpret_cast<const std::byte *>(value.data());
                        snapshot.exact.insert(snapshot.exact.end(), begin,
                                              begin + value.size());
                    }
                    else
                    {
                        snapshot.exact.insert(snapshot.exact.end(), item,
                                              item + connector.size);
                    }
                }
            }
            return snapshot;
        }

        /// Stable when every real output moved less than the tolerance, scaled
        /// by the larger magnitude (with a floor of 1.0), and the exact
        /// (non-real) outputs are byte-identical.
        bool is_stable(const OutputSnapshot &previous,
                       const OutputSnapshot &current,
                       double tolerance)
        {
            if (previous.reals.size() != current.reals.size() ||
                previous.exact != current.exact)
            {
                return false;
            }
            for (std::size_t i = 0; i < current.reals.size(); ++i)
            {
                const double a = previous.reals[i];
                const double b = current.reals[i];
                if (a == b)
                {
                    continue;
                }
                if (!std::isfinite(a) || !std::isfinite(b))
                {
                    return false;
                }
                const double scale = std::max({1.0, std::abs(a), std::abs(b)});
                if (std::abs(a - b) > tolerance * scale)
                {
                    return false;
                }
            }
            return true;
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
        const double tolerance = config.initialization.tolerance;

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

            OutputSnapshot previous;
            bool converged = false;
            for (int iteration = 0; iteration < iterations; ++iteration)
            {
                for (auto *model : members)
                {
                    model->pull_initial_inputs(start);
                    model->publish_initial_outputs(start);
                }

                auto current = capture_outputs(members, start);
                if (iteration > 0 && is_stable(previous, current, tolerance))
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
                            "converge in {} iterations within tolerance {}; "
                            "frontier may be approximate",
                            __func__,
                            members.size(),
                            iterations,
                            tolerance);
            }

            for (auto *model : members)
            {
                model->exit_init();
            }
        }
    }
}
