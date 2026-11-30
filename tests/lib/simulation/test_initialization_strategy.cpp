#include <catch2/catch_test_macros.hpp>

#include "pre/initialization/initialization_strategy.hpp"
#include "pre/pre_pipeline.hpp"
#include "pre/3_simulation_graph/elements/invocable.hpp"
#include "shared_config.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace
{
    class StubInvocable final : public ssp4sim::graph::Invocable
    {
    public:
        uint64_t invoke(ssp4sim::graph::StepData) override { return 0; }
    };

    /// A strategy defined only by this test: constructing and invoking it
    /// through the interface proves the registry is not required to use one.
    class ProbeStrategy final : public ssp4sim::pre::InitializationStrategy
    {
    public:
        std::string_view name() const override { return "probe"; }

        void initialize(ssp4sim::pre::InitializationContext &) override
        {
            invoked = true;
        }

        bool invoked = false;
    };

    ssp4sim::SharedConfig make_config()
    {
        return ssp4sim::SharedConfig::from_string(R"json({
            "simulation": {
                "ssp": "./unused.ssp",
                "start_time": 0.0,
                "stop_time": 1.0,
                "timestep": 0.1,
                "tolerance": 1e-6,
                "recording": { "csv": { "enable": false } },
                "log": { "level_terminal": "disable" }
            }
        })json");
    }
}

// ---------------------------------------------------------------------------
// Description: The initialization strategy registry exposes the two built-in
//              adapters in order, builds them by name, and rejects unknown
//              names with the available set in the message.
// Rationale:   The factory is the single source of truth for valid methods.
// ---------------------------------------------------------------------------
TEST_CASE("Initialization strategy registry", "[initialization]")
{
    SECTION("Names are ordered and complete")
    {
        const auto names = ssp4sim::pre::initialization_strategy_names();
        REQUIRE(names.size() == 2);
        REQUIRE(names[0] == "independent");
        REQUIRE(names[1] == "dependency");
    }

    SECTION("Factory returns a strategy whose name matches")
    {
        for (const std::string_view method : {"independent", "dependency"})
        {
            const auto strategy =
                ssp4sim::pre::make_initialization_strategy(method);
            REQUIRE(strategy != nullptr);
            REQUIRE(strategy->name() == method);
        }
    }

    SECTION("Unknown method reports the value and available strategies")
    {
        try
        {
            (void)ssp4sim::pre::make_initialization_strategy("topological");
            FAIL("Expected an unknown initialization strategy to throw");
        }
        catch (const std::runtime_error &error)
        {
            const std::string message = error.what();
            REQUIRE(message.find("topological") != std::string::npos);
            REQUIRE(message.find("available") != std::string::npos);
        }
    }

    SECTION("A test-local strategy is usable polymorphically")
    {
        ProbeStrategy probe;
        ssp4sim::pre::InitializationStrategy &strategy = probe;

        ssp4sim::pre::SimulationGraph graph;
        auto config = make_config();
        StubInvocable node;
        ssp4sim::pre::InitializationContext context{graph, config, node};

        strategy.initialize(context);

        REQUIRE(probe.invoked);
        REQUIRE(strategy.name() == "probe");
    }
}
