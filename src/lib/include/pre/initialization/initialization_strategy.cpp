#include "pre/initialization/initialization_strategy.hpp"

#include "pre/dependency_init.hpp"
#include "pre/3_simulation_graph/elements/invocable.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ssp4sim::pre
{
    namespace
    {
        /// Historical behavior: initialize every model in isolation.
        class IndependentInitialization final : public InitializationStrategy
        {
        public:
            std::string_view name() const override { return "independent"; }

            void initialize(InitializationContext &context) override
            {
                context.execution_node.init();
            }
        };

        /// Order initialization by the connection graph; iterate cycles.
        class DependencyInitialization final : public InitializationStrategy
        {
        public:
            std::string_view name() const override { return "dependency"; }

            void initialize(InitializationContext &context) override
            {
                initialize_dependency_order(context.graph, context.config);
            }
        };

        struct Entry
        {
            std::string_view name;
            std::unique_ptr<InitializationStrategy> (*make)();
        };

        std::unique_ptr<InitializationStrategy> make_independent()
        {
            return std::make_unique<IndependentInitialization>();
        }

        std::unique_ptr<InitializationStrategy> make_dependency()
        {
            return std::make_unique<DependencyInitialization>();
        }

        // Add a strategy here; the order is the diagnostic/config order.
        const std::vector<Entry> entries{
            {"independent", &make_independent},
            {"dependency", &make_dependency},
        };
    }

    std::vector<std::string> initialization_strategy_names()
    {
        std::vector<std::string> names;
        names.reserve(entries.size());
        for (const auto &entry : entries)
        {
            names.emplace_back(entry.name);
        }
        return names;
    }

    std::unique_ptr<InitializationStrategy> make_initialization_strategy(
        std::string_view method)
    {
        for (const auto &entry : entries)
        {
            if (entry.name == method)
            {
                return entry.make();
            }
        }

        std::string available;
        for (const auto &entry : entries)
        {
            if (!available.empty())
            {
                available += ", ";
            }
            available += entry.name;
        }

        throw std::runtime_error(
            "No initialization strategy matches method='" + std::string(method) +
            "'; available: " + available);
    }
}
