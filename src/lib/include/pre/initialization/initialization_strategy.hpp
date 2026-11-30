#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ssp4sim
{
    struct SharedConfig;
}

namespace ssp4sim::graph
{
    class Invocable;
}

namespace ssp4sim::pre
{
    struct SimulationGraph;

    /// Everything an initialization strategy may act on. The execution node
    /// is the root of the model graph; its `init()` is the historical
    /// independent path.
    struct InitializationContext
    {
        pre::SimulationGraph &graph;
        const SharedConfig &config;
        graph::Invocable &execution_node;
    };

    /// One initialization method, selected by `simulation.initialization.method`.
    class InitializationStrategy
    {
    public:
        virtual ~InitializationStrategy() = default;

        virtual std::string_view name() const = 0;

        virtual void initialize(InitializationContext &context) = 0;
    };

    /// Names of every registered strategy, in registry order.
    std::vector<std::string> initialization_strategy_names();

    /// Build the strategy registered for `method`. Throws `std::runtime_error`
    /// naming the requested value and the available strategies when none
    /// matches.
    std::unique_ptr<InitializationStrategy> make_initialization_strategy(
        std::string_view method);
}
