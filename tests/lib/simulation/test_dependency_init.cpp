#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "pre/dependency_init.hpp"
#include "pre/pre_pipeline.hpp"
#include "pre/3_simulation_graph/elements/model_fmu.hpp"

#include "shared_config.hpp"
#include "simulation/sim_setup.hpp"

#include "reference_ssp_fixture.hpp"

#include "ssp4cpp/ssp.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace
{
    namespace fs = std::filesystem;

    ssp4sim::SharedConfig make_config(const std::string &fixture)
    {
        const auto ssp_root =
            ssp4sim::tests::reference_ssp::fixture_root(fixture);
        REQUIRE(fs::exists(ssp_root / "SystemStructure.ssd"));

        const auto workdir = ssp4sim::tests::reference_ssp::project_root() /
                             "build" / "test_cpp_high_level" /
                             "dependency_init" / fixture;
        fs::create_directories(workdir);

        nlohmann::json config;
        config["simulation"] = {
            {"ssp", ssp_root.string()},
            {"start_time", 0.0},
            {"stop_time", 1.0},
            {"timestep", 0.001},
            {"tolerance", 1e-4},
            {"speed", 0.0},
            {"working_dir", workdir.string()},
            {"initialization", {{"method", "dependency"}, {"iterations", 100}}},
            {"log", {{"fmu", false},
                     {"level_terminal", "disable"},
                     {"level_file", "disable"},
                     {"level_json", "disable"},
                     {"level_cutelog", "disable"}}},
            {"recording", {{"csv", {{"enable", false}}},
                           {"sqlite", {{"enable", false}}}}}};
        return ssp4sim::SharedConfig::from_json(config);
    }

    double read_value(ssp4sim::signal::SignalStorage &storage,
                      const ssp4sim::graph::ConnectorInfo &connector,
                      uint64_t start)
    {
        const auto area = storage.get_or_push(start);
        double value = 0.0;
        std::memcpy(&value, storage.get_item(area, connector.index),
                    sizeof(value));
        return value;
    }

    double output_value(ssp4sim::graph::FmuModel &model,
                        const std::string &name,
                        uint64_t start)
    {
        auto *connector =
            model.find_connector(ssp4sim::VariableSide::Output, name);
        REQUIRE(connector != nullptr);
        return read_value(*model.output_area, *connector, start);
    }

    double input_value(ssp4sim::graph::FmuModel &model,
                       const std::string &name,
                       uint64_t start)
    {
        auto *connector =
            model.find_connector(ssp4sim::VariableSide::Input, name);
        REQUIRE(connector != nullptr);
        return read_value(*model.input_area, *connector, start);
    }
}

// ---------------------------------------------------------------------------
// Description: Dependency initialization orders an acyclic chain so an FMU
//              that rejects a zero input sees the committed upstream output.
// Rationale:   The guard fixture is the loud failure of independent init.
// ---------------------------------------------------------------------------
TEST_CASE("Dependency initialization feeds an acyclic chain guard",
          "[dependency_init][initialization]")
{
    auto config = make_config("signal_init_chain_guard");
    ssp4cpp::Ssp ssp(config.ssp_path, config.ssd);
    auto graph = ssp4sim::pre::build_simulation_graph(&ssp, &config);
    auto simulation = ssp4sim::pre::setup_sim_behaviour(
        graph.models, nullptr, &config);

    REQUIRE_NOTHROW(
        ssp4sim::pre::initialize_dependency_order(graph, config));

    auto *guard = graph.find_model("guard");
    REQUIRE(guard != nullptr);
    REQUIRE(input_value(*guard, "u", config.fmu.start_time) ==
            Catch::Approx(10.0));
    REQUIRE(output_value(*guard, "y", config.fmu.start_time) ==
            Catch::Approx(10.0));
}

// ---------------------------------------------------------------------------
// Description: Dependency initialization iterates a cyclic connection graph to
//              its start-time fixed point.
// Rationale:   No topological order exists for a loop; convergence proves the
//              Gauss-Seidel pass runs to a stable published value.
// ---------------------------------------------------------------------------
TEST_CASE("Dependency initialization iterates a cycle to its fixed point",
          "[dependency_init][initialization]")
{
    auto config = make_config("signal_init_loop");
    ssp4cpp::Ssp ssp(config.ssp_path, config.ssd);
    auto graph = ssp4sim::pre::build_simulation_graph(&ssp, &config);
    auto simulation = ssp4sim::pre::setup_sim_behaviour(
        graph.models, nullptr, &config);

    REQUIRE_NOTHROW(
        ssp4sim::pre::initialize_dependency_order(graph, config));

    auto *gain_a = graph.find_model("gain_a");
    auto *gain_b = graph.find_model("gain_b");
    REQUIRE(gain_a != nullptr);
    REQUIRE(gain_b != nullptr);
    REQUIRE(output_value(*gain_a, "y", config.fmu.start_time) ==
            Catch::Approx(40.0 / 3.0).epsilon(1e-6));
    REQUIRE(output_value(*gain_b, "y", config.fmu.start_time) ==
            Catch::Approx(20.0 / 3.0).epsilon(1e-6));
}

// ---------------------------------------------------------------------------
// Description: A cycle whose FMU rejects a zero input must be entered through
//              its committed upstream producer first.
// Rationale:   Locks the deterministic SCC order that avoids evaluating the
//              divider at its default zero.
// ---------------------------------------------------------------------------
TEST_CASE("Dependency initialization iterates a guarded cycle",
          "[dependency_init][initialization]")
{
    auto config = make_config("signal_init_loop_guard");
    ssp4cpp::Ssp ssp(config.ssp_path, config.ssd);
    auto graph = ssp4sim::pre::build_simulation_graph(&ssp, &config);
    auto simulation = ssp4sim::pre::setup_sim_behaviour(
        graph.models, nullptr, &config);

    REQUIRE_NOTHROW(
        ssp4sim::pre::initialize_dependency_order(graph, config));

    auto *divider = graph.find_model("div");
    REQUIRE(divider != nullptr);
    REQUIRE(input_value(*divider, "u", config.fmu.start_time) >
            1e-6);
}
