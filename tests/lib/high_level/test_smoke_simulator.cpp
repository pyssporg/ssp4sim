#include <catch2/catch_test_macros.hpp>

#include "cpp_api/simulator.hpp"

#include "reference_ssp_fixture.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <algorithm>
#include <chrono>
#include <string>
#include <thread>

namespace
{
    namespace fs = std::filesystem;

    fs::path smoke_ssp_root()
    {
        return ssp4sim::tests::reference_ssp::fixture_root("pyfmi_csv_source_sink");
    }

    fs::path runtime_smoke_ssp_root(const fs::path &workdir)
    {
        const auto runtime_ssp_root = workdir / "ssp";
        fs::remove_all(runtime_ssp_root);
        fs::copy(
            smoke_ssp_root(),
            runtime_ssp_root,
            fs::copy_options::recursive | fs::copy_options::copy_symlinks);
        return runtime_ssp_root;
    }

    fs::path write_smoke_config(const fs::path &workdir)
    {
        const auto config_template = ssp4sim::tests::reference_ssp::project_root() / "resources" / "generic_config.json";
        REQUIRE(fs::exists(config_template));

        fs::create_directories(workdir);

        std::ifstream input(config_template);
        REQUIRE(input.is_open());

        const auto ssp_root = runtime_smoke_ssp_root(workdir);
        REQUIRE(fs::exists(ssp_root / "SystemStructure.ssd"));

        nlohmann::json config;
        input >> config;

        config["simulation"]["ssp"] = ssp_root.string();
        config["simulation"]["ssd"] = "SystemStructure.ssd";
        config["simulation"]["start_time"] = 0.0;
        config["simulation"]["stop_time"] = 1.0;
        config["simulation"]["timestep"] = 0.1;
        config["simulation"]["tolerance"] = 1e-4;
        config["simulation"]["run_dir"] = workdir.string();

        config["simulation"]["recording"]["enable"] = true;
        config["simulation"]["recording"]["wait_for"] = true;
        config["simulation"]["recording"]["interval"] = 0.1;

        config["simulation"]["log"]["level_terminal"] = "error";
        config["simulation"]["log"]["level_file"] = "info";
        config["simulation"]["log"]["level_json"] = "info";

        fs::create_directories(workdir);
        const auto config_path = workdir / "generic_config.json";

        std::ofstream output(config_path, std::ios::trunc);
        REQUIRE(output.is_open());
        output << config.dump(2);

        return config_path;
    }

    fs::path write_snapshot_config(const fs::path &workdir)
    {
        const auto ssp_root = ssp4sim::tests::reference_ssp::fixture_root("Dahlquist");
        REQUIRE(fs::exists(ssp_root / "SystemStructure.ssd"));

        fs::create_directories(workdir);

        nlohmann::json config;
        config["simulation"] = {
            {"ssp", ssp_root.string()},
            {"start_time", 0.0},
            {"stop_time", 2.0},
            {"timestep", 0.01},
            {"tolerance", 1e-6},
            {"speed", 0.1},
            {"run_dir", workdir.string()},
            {"executor", {{"method", "jacobi"}, {"forward_derivatives", false}}},
            {"log", {{"fmu", false},
                     {"level_terminal", "disable"},
                     {"level_file", "disable"},
                     {"level_json", "disable"},
                     {"level_cutelog", "disable"}}},
            {"recording", {{"csv", {{"enable", false}}},
                           {"sqlite", {{"enable", false}}}}}};

        const auto config_path = workdir / "config.json";
        std::ofstream output(config_path, std::ios::trunc);
        REQUIRE(output.is_open());
        output << config.dump(2);
        return config_path;
    }

    fs::path write_fmu_archive_config(const fs::path &workdir, const fs::path &ssp_archive)
    {
        const auto config_template = ssp4sim::tests::reference_ssp::project_root() / "resources" / "generic_config.json";
        REQUIRE(fs::exists(config_template));

        fs::create_directories(workdir);

        std::ifstream input(config_template);
        REQUIRE(input.is_open());

        REQUIRE(fs::exists(ssp_archive));

        nlohmann::json config;
        input >> config;

        config["simulation"]["ssp"] = ssp_archive.string();
        config["simulation"]["ssd"] = "SystemStructure.ssd";
        config["simulation"]["start_time"] = 0.0;
        config["simulation"]["stop_time"] = 1.0;
        config["simulation"]["timestep"] = 0.1;
        config["simulation"]["tolerance"] = 1e-4;
        config["simulation"]["run_dir"] = workdir.string();

        config["simulation"]["log"]["level_terminal"] = "error";
        config["simulation"]["log"]["level_file"] = "info";
        config["simulation"]["log"]["level_json"] = "info";

        const auto config_path = workdir / "generic_config.json";
        std::ofstream output(config_path, std::ios::trunc);
        REQUIRE(output.is_open());
        output << config.dump(2);

        return config_path;
    }
}

// ---------------------------------------------------------------------------
// Description: Full pipeline: copy fixture, write config, init, simulate,
//              verify result.csv and sim*.log exist
// Rationale:   Top-level smoke test exercising entire simulator entry point.
//              Per tests/README.md, this should be the only C++ high-level test.
// ---------------------------------------------------------------------------
TEST_CASE("Simulator smoke test runs one complete unpacked SSP", "[high_level][smoke]")
{
    const auto workdir = ssp4sim::tests::reference_ssp::project_root() / "build" / "test_cpp_high_level" / "pyfmi_csv_source_sink";
    const auto config_path = write_smoke_config(workdir);

    ssp4sim::Simulator simulator(config_path.string());
    simulator.init();
    simulator.simulate();

    REQUIRE(fs::exists(workdir / "result.csv"));
    const auto has_log_file = std::any_of(
        fs::directory_iterator(workdir),
        fs::directory_iterator{},
        [](const fs::directory_entry &entry)
        {
            const auto name = entry.path().filename().string();
            return entry.is_regular_file() && name.rfind("sim", 0) == 0 && entry.path().extension() == ".log";
        });
    REQUIRE(has_log_file);
}

// ---------------------------------------------------------------------------
// Description: A .ssp archive embedding a .fmu archive loads and simulates:
//              the extracted FMU temp dir stays alive until the model is
//              destroyed, so init()/simulate() run to completion. Regression for
//              docs/archive/deprecated/bug-report-ssp4sim-v030-fmu-extraction.md
// Rationale:   Smoke test for the FMU-archive extraction lifecycle.
// ---------------------------------------------------------------------------
TEST_CASE("Simulator smoke test: .ssp with embedded .fmu archive loads and simulates", "[high_level][smoke][fmu_archive]")
{
    const auto workdir = ssp4sim::tests::reference_ssp::project_root() / "build" / "test_cpp_high_level" / "fmu_archive";
    fs::remove_all(workdir);
    fs::create_directories(workdir);

    const auto fixture = ssp4sim::tests::reference_ssp::project_root() / "tests" / "resources" / "scenario_fmu_archive.ssp";
    REQUIRE(fs::exists(fixture));
    const auto ssp_archive = workdir / "scenario_fmu_archive.ssp";
    fs::copy(fixture, ssp_archive);

    const auto config_path = write_fmu_archive_config(workdir, ssp_archive);

    ssp4sim::Simulator simulator(config_path.string());
    simulator.init();
    simulator.simulate();

    REQUIRE(fs::exists(workdir / "result.csv"));
}

// ---------------------------------------------------------------------------
// Description: Two SharedConfig values parsed from different JSON documents
//              keep their own values (no process-global config state).
// Rationale:   Object-first construction is only safe if configs are values.
// ---------------------------------------------------------------------------
TEST_CASE("SharedConfig instances are independent", "[high_level][smoke][config]")
{
    const auto a = ssp4sim::SharedConfig::from_string(R"json({
        "simulation": {
            "ssp": "./fake.ssp",
            "run_dir": "./wd/a",
            "start_time": 0.0,
            "stop_time": 1.0,
            "timestep": 0.1,
            "tolerance": 1e-6,
            "speed": 1.5,
            "recording": { "csv": { "enable": false } }
        }
    })json");

    const auto b = ssp4sim::SharedConfig::from_string(R"json({
        "simulation": {
            "ssp": "./fake.ssp",
            "run_dir": "./wd/b",
            "start_time": 0.0,
            "stop_time": 1.0,
            "timestep": 0.1,
            "tolerance": 1e-6,
            "speed": 0.5,
            "recording": { "csv": { "enable": false } }
        }
    })json");

    REQUIRE(a.speed == 1.5);
    REQUIRE(b.speed == 0.5);
    REQUIRE(a.run_dir == (fs::current_path() / "./wd/a").lexically_normal());
    REQUIRE(b.run_dir == (fs::current_path() / "./wd/b").lexically_normal());
}

// ---------------------------------------------------------------------------
// Description: The engine can be built object-first from a SharedConfig loaded
//              from an existing smoke config file.
// Rationale:   Simulator(SharedConfig) must be equivalent to Simulator(path).
// ---------------------------------------------------------------------------
TEST_CASE("Simulator constructs from a SharedConfig (object-first)", "[high_level][smoke]")
{
    const auto workdir = ssp4sim::tests::reference_ssp::project_root() /
                         "build" / "test_cpp_high_level" / "object_first";
    const auto config_path = write_smoke_config(workdir);
    fs::remove(workdir / "result.csv");

    auto config = ssp4sim::SharedConfig::from_file(config_path);
    ssp4sim::Simulator simulator(config);
    simulator.init();
    simulator.simulate();

    REQUIRE(fs::exists(workdir / "result.csv"));
}

// ---------------------------------------------------------------------------
// Description: A blocking snapshot writes a live run's state and a blocking
//              restore replaces the runner and resumes from that state.
// Rationale:   The in-process facade must expose the same snapshot/restore
//              surface as the daemon without leaking its lifecycle.
// ---------------------------------------------------------------------------
TEST_CASE("Simulator snapshot and restore round-trip", "[high_level][snapshot]")
{
    const auto workdir = ssp4sim::tests::reference_ssp::project_root() /
                         "build" / "test_cpp_high_level" / "snapshot_api";
    fs::remove_all(workdir);
    const auto config_path = write_snapshot_config(workdir);

    ssp4sim::Simulator simulator(config_path.string());
    simulator.init();
    simulator.start();
    REQUIRE(simulator.info().state == ssp4sim::RunState::Running);

    const auto snapshot_path = workdir / "state.snap";
    REQUIRE(simulator.snapshot(snapshot_path));
    REQUIRE(fs::exists(snapshot_path));
    REQUIRE(fs::file_size(snapshot_path) > 0);
    const uint64_t snapshot_sim_time_ns = simulator.info().sim_time_ns;

    simulator.stop();
    REQUIRE(simulator.wait() == ssp4sim::RunResult::Stopped);

    simulator.restore(snapshot_path, true);
    REQUIRE(simulator.info().state == ssp4sim::RunState::Running);
    REQUIRE(simulator.info().sim_time_ns >= snapshot_sim_time_ns);

    simulator.stop();
    REQUIRE(simulator.wait() == ssp4sim::RunResult::Stopped);
}

// ---------------------------------------------------------------------------
// Description: Destroying a Simulator while its run thread is live must stop
//              and join the run before conf/ssp are released (no UAF).
// Rationale:   Regression for the SimulatorPrivate destruction-order bug.
// ---------------------------------------------------------------------------
TEST_CASE("Simulator destruction while running joins cleanly", "[high_level][smoke]")
{
    const auto workdir = ssp4sim::tests::reference_ssp::project_root() /
                         "build" / "test_cpp_high_level" / "destructor_running";
    const auto config_path = write_smoke_config(workdir);

    auto config = ssp4sim::SharedConfig::from_file(config_path);
    // Pace the run so it is still live when the Simulator is destroyed.
    config.speed = 1.0;

    {
        ssp4sim::Simulator simulator(config);
        simulator.init();
        simulator.start();
        // start() returns only after the control channel applies Start, so the
        // destructor below exercises the immediate teardown path.
    } // destructor must request stop, wait and join without throwing
}
