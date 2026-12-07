
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "utils/config.hpp"
#include "shared_config.hpp"

#include "ssp4cpp/utils/log.hpp"

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

using namespace ssp4sim::utils;
namespace fs = std::filesystem;

namespace
{
    /// Unique working directory, removed when the test ends.
    class TempDir
    {
    public:
        explicit TempDir(const std::string &tag)
        {
            static std::atomic<unsigned> counter{0};
            const auto stamp = std::chrono::steady_clock::now()
                                   .time_since_epoch()
                                   .count();
            path_ = fs::temp_directory_path() / "ssp4sim_config_tests" /
                    (tag + "_" + std::to_string(stamp) + "_" +
                     std::to_string(counter++));
            fs::remove_all(path_);
            fs::create_directories(path_);
        }

        ~TempDir()
        {
            std::error_code error;
            fs::remove_all(path_, error);
        }

        TempDir(const TempDir &) = delete;
        TempDir &operator=(const TempDir &) = delete;

        const fs::path &path() const { return path_; }

    private:
        fs::path path_;
    };
}

// ---------------------------------------------------------------------------
// Description: Config value-type tests covering file loading, missing/malformed
//              files, required values, defaults, type mismatches, path
//              resolution, and recording config parsing.
// Rationale:   Config is the primary user-facing interface for simulation setup.
// ---------------------------------------------------------------------------
TEST_CASE("Config tests", "[config]")
{
    const fs::path project_root{SSP4SIM_PROJECT_ROOT};
    const std::string config_file = (project_root / "tests" / "resources" / "references" / "test_config.json").string();
    const std::string malformed_config_file = (project_root / "tests" / "resources"  / "references" / "malformed_test_config.json").string();

    SECTION("Load from file")
    {
        REQUIRE_NOTHROW(Config::fromFile(config_file));
    }

    SECTION("Load from non-existent file")
    {
        REQUIRE_THROWS(Config::fromFile("non_existent_file.json"));
    }

    SECTION("Load from malformed file")
    {
        REQUIRE_THROWS(Config::fromFile(malformed_config_file));
    }

    SECTION("Get required value")
    {
        const auto cfg = Config::fromFile(config_file);
        REQUIRE(cfg.getString("name") == "test");
        REQUIRE(cfg.getInt("value") == 123);
        REQUIRE(cfg.getString("nested.key") == "value");
        REQUIRE(cfg.getString("array.0") == "a");
    }

    SECTION("Get required value that does not exist")
    {
        const auto cfg = Config::fromFile(config_file);
        REQUIRE_THROWS(cfg.getString("non_existent_key"));
    }

    SECTION("Get required value with type mismatch")
    {
        const auto cfg = Config::fromFile(config_file);
        REQUIRE_THROWS(cfg.getInt("name"));
    }

    SECTION("Get with default value")
    {
        const auto cfg = Config::fromFile(config_file);
        REQUIRE(cfg.getOr("name", std::string("default")) == "test");
        REQUIRE(cfg.getOr("value", 456) == 123);
        REQUIRE(cfg.getOr("nested.key", std::string("default")) == "value");
        REQUIRE(cfg.getOr("array.0", std::string("default")) == "a");
    }

    SECTION("Get with default value that does not exist")
    {
        const auto cfg = Config::fromFile(config_file);
        REQUIRE(cfg.getOr("non_existent_key", std::string("default")) == "default");
    }

    SECTION("Get with default value with type mismatch")
    {
        const auto cfg = Config::fromFile(config_file);
        REQUIRE_THROWS(cfg.getOr("name", 456));
    }

    SECTION("Resolve path")
    {
        const auto cfg = Config::fromFile(config_file);
        REQUIRE(cfg.resolvePath("name") != nullptr);
        REQUIRE(cfg.resolvePath("nested.key") != nullptr);
        REQUIRE(cfg.resolvePath("array.0") != nullptr);
        REQUIRE(cfg.resolvePath("non_existent_key") == nullptr);
    }

    SECTION("Recording config is parsed")
    {
        auto *log = ssp4cpp::utils::log::simple_logger();
        const auto shared_config = ssp4sim::SharedConfig::from_string(R"json({
            "simulation": {
                "ssp": "./fake.ssp",
                "run_dir": "./wd/test",
                "start_time": 0.0,
                "stop_time": 1.0,
                "timestep": 0.1,
                "tolerance": 1e-6,
                "recording": {
                    "csv": {
                        "enable": true,
                        "interval": 0.5
                    }
                }
            }
        })json", log);

        REQUIRE(shared_config.enable_recording);
        REQUIRE(shared_config.csv.enable);
        REQUIRE(shared_config.csv.file ==
                (fs::current_path() / "./wd/test/result.csv").lexically_normal());
        REQUIRE(shared_config.csv.interval == ssp4sim::utils::time::s_to_ns(0.5));
        REQUIRE(shared_config.csv.flush_interval == ssp4sim::utils::time::s_to_ns(1.0));
    }

    SECTION("CSV flush interval can be explicitly disabled")
    {
        auto *log = ssp4cpp::utils::log::simple_logger();
        const auto shared_config = ssp4sim::SharedConfig::from_string(R"json({
            "simulation": {
                "ssp": "./fake.ssp",
                "start_time": 0.0,
                "stop_time": 1.0,
                "timestep": 0.1,
                "tolerance": 1e-6,
                "recording": {
                    "csv": {
                        "flush_interval": 0.0
                    }
                }
            }
        })json", log);

        REQUIRE(shared_config.csv.flush_interval == 0);
    }

    SECTION("SQLite flush interval defaults to 1.0 s")
    {
        auto *log = ssp4cpp::utils::log::simple_logger();
        const auto shared_config = ssp4sim::SharedConfig::from_string(R"json({
            "simulation": {
                "ssp": "./fake.ssp",
                "start_time": 0.0,
                "stop_time": 1.0,
                "timestep": 0.1,
                "tolerance": 1e-6,
                "recording": {
                    "csv": { "enable": false },
                    "sqlite": { "enable": true }
                }
            }
        })json", log);

        REQUIRE(shared_config.sqlite.flush_interval == ssp4sim::utils::time::s_to_ns(1.0));
    }

    SECTION("SQLite flush interval can be set explicitly")
    {
        auto *log = ssp4cpp::utils::log::simple_logger();
        const auto shared_config = ssp4sim::SharedConfig::from_string(R"json({
            "simulation": {
                "ssp": "./fake.ssp",
                "start_time": 0.0,
                "stop_time": 1.0,
                "timestep": 0.1,
                "tolerance": 1e-6,
                "recording": {
                    "csv": { "enable": false },
                    "sqlite": {
                        "enable": true,
                        "flush_interval": 0.25
                    }
                }
            }
        })json", log);

        REQUIRE(shared_config.sqlite.flush_interval == ssp4sim::utils::time::s_to_ns(0.25));
    }

    SECTION("SQLite flush interval rejects negative values")
    {
        auto *log = ssp4cpp::utils::log::simple_logger();
        REQUIRE_THROWS(ssp4sim::SharedConfig::from_string(R"json({
            "simulation": {
                "ssp": "./fake.ssp",
                "start_time": 0.0,
                "stop_time": 1.0,
                "timestep": 0.1,
                "tolerance": 1e-6,
                "recording": {
                    "csv": { "enable": false },
                    "sqlite": {
                        "enable": true,
                        "flush_interval": -0.1
                    }
                }
            }
        })json", log));
    }

    SECTION("Recording config can be disabled")
    {
        auto *log = ssp4cpp::utils::log::simple_logger();
        const auto shared_config = ssp4sim::SharedConfig::from_string(R"json(
        {
            "simulation": {
                "ssp": "./fake.ssp",
                "start_time": 0.0,
                "stop_time": 1.0,
                "timestep": 0.1,
                "tolerance": 1e-6,
                "recording": {
                    "csv": {
                        "enable": false
                    }
                }
            }
        }
        )json", log);

        REQUIRE_FALSE(shared_config.enable_recording);
        REQUIRE_FALSE(shared_config.csv.enable);
    }

}

// ---------------------------------------------------------------------------
// Description: Initialization strategy parsing: default dependency, explicit
//              method with iteration bound, and arbitrary method preservation.
// Rationale:   The factory is the single source of truth for valid methods;
//              config parsing only carries the selected name through.
// ---------------------------------------------------------------------------
TEST_CASE("Initialization config parsing", "[config][initialization]")
{
    const auto make_json = [](const std::string &extra)
    {
        return std::string(R"json({
            "simulation": {
                "ssp": "./fake.ssp",
                "start_time": 0.0,
                "stop_time": 1.0,
                "timestep": 0.1,
                "tolerance": 1e-6,
                "recording": { "csv": { "enable": false } })json") +
               extra + "}}";
    };

    SECTION("Default is dependency with 100 iterations")
    {
        const auto config =
            ssp4sim::SharedConfig::from_string(make_json(""));
        REQUIRE(config.initialization.method == "dependency");
        REQUIRE(config.initialization.iterations == 100);
        REQUIRE(config.initialization.tolerance == Catch::Approx(1e-6));
    }

    SECTION("Independent method, iterations and tolerance are parsed")
    {
        const auto config = ssp4sim::SharedConfig::from_string(
            make_json(R"(,
                "initialization": {
                    "method": "independent",
                    "iterations": 25,
                    "tolerance": 1e-6
                })"));
        REQUIRE(config.initialization.method == "independent");
        REQUIRE(config.initialization.iterations == 25);
        REQUIRE(config.initialization.tolerance == Catch::Approx(1e-6));
    }

    SECTION("Non-positive initialization tolerance is rejected")
    {
        REQUIRE_THROWS_AS(
            ssp4sim::SharedConfig::from_string(
                make_json(R"(,
                "initialization": { "tolerance": 0.0 })")),
            std::runtime_error);
    }

    SECTION("Arbitrary method is preserved for the factory")
    {
        const auto config = ssp4sim::SharedConfig::from_string(
            make_json(R"(,
                "initialization": { "method": "topological" })"));
        REQUIRE(config.initialization.method == "topological");
    }
}

// ---------------------------------------------------------------------------
// Description: Loading from file with an explicit base directory resolves every
//              relative path against that base, while absolute inputs pass
//              through unchanged.
// Rationale:   The daemon supplies its working directory as the resolution base.
// ---------------------------------------------------------------------------
TEST_CASE("SharedConfig resolves config paths against a base directory",
          "[config][paths]")
{
    const TempDir temp("base");
    const fs::path base = temp.path() / "working";
    fs::create_directories(base);

    const auto write_config = [&](const std::string &name,
                                  const nlohmann::json &simulation)
    {
        const auto path = base / name;
        std::ofstream out(path, std::ios::trunc);
        REQUIRE(out.is_open());
        out << nlohmann::json{{"simulation", simulation}}.dump(2);
        return path;
    };

    SECTION("Relative paths resolve under the base")
    {
        const auto config_path = write_config(
            "relative.json",
            {{"ssp", "model/fake.ssp"},
             {"run_dir", "run"},
             {"start_time", 0.0},
             {"stop_time", 1.0},
             {"timestep", 0.1},
             {"tolerance", 1e-6},
             {"snapshot", {{"directory", "snapshots"}}},
             {"recording",
              {{"csv", {{"enable", true}, {"file", "out/data.csv"}}},
               {"sqlite",
                {{"enable", true}, {"file", "out/data.sqlite"}}}}},
             {"log",
              {{"file", "out/sim.log"},
               {"start_values", "out/start_values.csv"}}}});

        const auto config =
            ssp4sim::SharedConfig::from_file(config_path, base);

        REQUIRE(config.base_dir == fs::absolute(base).lexically_normal());
        REQUIRE(config.ssp_path ==
                (base / "model/fake.ssp").lexically_normal().string());
        REQUIRE(config.run_dir == (base / "run").lexically_normal());
        REQUIRE(config.csv.file ==
                (base / "out/data.csv").lexically_normal());
        // An explicit sqlite file is base_dir-relative, not run_dir-relative.
        REQUIRE(config.sqlite.file.has_value());
        REQUIRE(*config.sqlite.file ==
                (base / "out/data.sqlite").lexically_normal());
        REQUIRE(config.log_file ==
                (base / "out/sim.log").lexically_normal());
        // An explicit start_values file is base_dir-relative, not run_dir-relative.
        REQUIRE(config.start_value_log_file ==
                (base / "out/start_values.csv").lexically_normal());
        REQUIRE(config.snapshot_dir.has_value());
        REQUIRE(*config.snapshot_dir ==
                (base / "snapshots").lexically_normal());
    }

    SECTION("Defaults stay under run_dir")
    {
        const auto config_path = write_config(
            "defaults.json",
            {{"ssp", "model/fake.ssp"},
             {"run_dir", "run"},
             {"start_time", 0.0},
             {"stop_time", 1.0},
             {"timestep", 0.1},
             {"tolerance", 1e-6},
             {"recording", {{"csv", {{"enable", true}}}}}});

        const auto config =
            ssp4sim::SharedConfig::from_file(config_path, base);

        // The per-run defaults are built from run_dir first, so `resolve` is
        // a no-op on them and they stay under run_dir.
        REQUIRE(config.csv.file ==
                (base / "run/result.csv").lexically_normal());
        REQUIRE(config.log_file ==
                (base / "run/sim.log").lexically_normal());
        REQUIRE(config.start_value_log_file ==
                (base / "run/start_values.csv").lexically_normal());
        REQUIRE_FALSE(config.sqlite.file.has_value());
    }

    SECTION("ssd stays raw (archive-relative)")
    {
        const auto config_path = write_config(
            "ssd.json",
            {{"ssp", "model/fake.ssp"},
             {"ssd", "nested/SystemStructure.ssd"},
             {"start_time", 0.0},
             {"stop_time", 1.0},
             {"timestep", 0.1},
             {"tolerance", 1e-6},
             {"recording", {{"csv", {{"enable", false}}}}}});

        const auto config =
            ssp4sim::SharedConfig::from_file(config_path, base);

        REQUIRE(config.ssd == "nested/SystemStructure.ssd");
    }

    SECTION("Relative config file path resolves against base")
    {
        write_config(
            "relative-file.json",
            {{"ssp", "model/fake.ssp"},
             {"start_time", 0.0},
             {"stop_time", 1.0},
             {"timestep", 0.1},
             {"tolerance", 1e-6},
             {"recording", {{"csv", {{"enable", false}}}}}});

        // The file name is relative; it must be opened against `base`, not
        // the process working directory.
        const auto config =
            ssp4sim::SharedConfig::from_file("relative-file.json", base);

        REQUIRE(config.base_dir == fs::absolute(base).lexically_normal());
        REQUIRE(config.ssp_path ==
                (base / "model/fake.ssp").lexically_normal().string());
    }

    SECTION("Absolute paths pass through unchanged")
    {
        const auto abs_ssp = (base / "abs/model.ssp").lexically_normal();
        const auto abs_run = (base / "abs_run").lexically_normal();
        const auto abs_csv = (base / "abs/out.csv").lexically_normal();
        const auto abs_sqlite = (base / "abs/out.sqlite").lexically_normal();
        const auto abs_log = (base / "abs/sim.log").lexically_normal();
        const auto abs_start = (base / "abs/start_values.csv").lexically_normal();
        const auto abs_snapshot = (base / "abs/snapshots").lexically_normal();

        const auto config_path = write_config(
            "absolute.json",
            {{"ssp", abs_ssp.string()},
             {"run_dir", abs_run.string()},
             {"start_time", 0.0},
             {"stop_time", 1.0},
             {"timestep", 0.1},
             {"tolerance", 1e-6},
             {"snapshot", {{"directory", abs_snapshot.string()}}},
             {"recording",
              {{"csv", {{"enable", true}, {"file", abs_csv.string()}}},
               {"sqlite",
                {{"enable", true}, {"file", abs_sqlite.string()}}}}},
             {"log",
              {{"file", abs_log.string()},
               {"start_values", abs_start.string()}}}});

        const auto config = ssp4sim::SharedConfig::from_file(
            config_path, base / "unrelated_base");

        REQUIRE(config.ssp_path == abs_ssp.string());
        REQUIRE(config.run_dir == abs_run);
        REQUIRE(config.csv.file == abs_csv);
        REQUIRE(config.sqlite.file.has_value());
        REQUIRE(*config.sqlite.file == abs_sqlite);
        REQUIRE(config.log_file == abs_log);
        REQUIRE(config.start_value_log_file == abs_start);
        REQUIRE(config.snapshot_dir.has_value());
        REQUIRE(*config.snapshot_dir == abs_snapshot);
    }
}
