#include "shared_config.hpp"

#include "utils/config.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <fstream>
#include <stdexcept>
#include <string>

namespace ssp4sim
{
    std::filesystem::path SharedConfig::resolve(
        const std::filesystem::path &p) const
    {
        // `operator/` keeps an absolute right-hand side unchanged.
        return (base_dir / p).lexically_normal();
    }

    ExecutorOptions ExecutorOptions::from_json(const nlohmann::json &data)
    {
        utils::Config cfg(data);
        ExecutorOptions o;
        o.method = cfg.getOr("simulation.executor.method", std::string("jacobi"));

        o.jacobi_parallel = cfg.getOr("simulation.executor.jacobi.parallel", false);
        o.jacobi_method = cfg.getOr("simulation.executor.jacobi.method", 1);
        o.workers = cfg.getOr("simulation.executor.thread_pool_workers", 5);

        o.seidel_parallel = cfg.getOr("simulation.executor.seidel.parallel", false);

        o.la2.mode = cfg.getOr("simulation.executor.la2.mode", std::string("linear"));
        o.la2.iterations = cfg.getOr("simulation.executor.la2.iterations", -1);
        o.la2.factor = cfg.getOr("simulation.executor.la2.factor", 0.8);
        o.la2.threshold = utils::time::s_to_ns(cfg.getOr("simulation.executor.la2.threshold", 0.0));
        o.la2.parallel = cfg.getOr("simulation.executor.la2.parallel", false);
        return o;
    }

    InitializationOptions InitializationOptions::from_json(
        const nlohmann::json &data)
    {
        utils::Config cfg(data);
        InitializationOptions o;
        o.method = cfg.getOr("simulation.initialization.method",
                             std::string("dependency"));
        o.iterations = cfg.getOr("simulation.initialization.iterations", 100);
        o.tolerance = cfg.getOr("simulation.initialization.tolerance", 1e-6);
        if (o.iterations < 1)
        {
            throw std::runtime_error(
                "simulation.initialization.iterations must be at least 1");
        }
        if (!std::isfinite(o.tolerance) || o.tolerance <= 0.0)
        {
            throw std::runtime_error(
                "simulation.initialization.tolerance must be positive and finite");
        }
        return o;
    }

    SharedConfig SharedConfig::from_json(const nlohmann::json &data,
                                         ssp4cpp::utils::log::Logger *log)
    {
        SharedConfig config;
        config.load(data, std::filesystem::current_path(), log);
        return config;
    }

    SharedConfig SharedConfig::from_string(std::string_view text,
                                           ssp4cpp::utils::log::Logger *log)
    {
        const utils::Config cfg = utils::Config::fromString(text);
        SharedConfig config;
        config.load(*cfg.resolvePath(""), std::filesystem::current_path(), log);
        return config;
    }

    SharedConfig SharedConfig::from_file(const std::filesystem::path &path,
                                         ssp4cpp::utils::log::Logger *log)
    {
        return from_file(path, std::filesystem::current_path(), log);
    }

    SharedConfig SharedConfig::from_file(const std::filesystem::path &path,
                                         const std::filesystem::path &base_dir,
                                         ssp4cpp::utils::log::Logger *log)
    {
        // Resolve the config file itself against the base directory first, so
        // a relative path is opened relative to `base_dir` (an absolute path
        // passes through).
        const auto resolved_base =
            std::filesystem::absolute(base_dir).lexically_normal();
        const auto config_file = (resolved_base / path).lexically_normal();

        if (!std::filesystem::exists(config_file))
        {
            throw std::runtime_error("Config file does not exist: " +
                                     config_file.string());
        }

        const utils::Config cfg = utils::Config::fromFile(config_file);
        SharedConfig config;
        config.load(*cfg.resolvePath(""), resolved_base, log);
        return config;
    }

    void SharedConfig::load(const nlohmann::json &data,
                            const std::filesystem::path &base_dir,
                            ssp4cpp::utils::log::Logger *log)
    {
        this->log = log ? log : ssp4cpp::utils::log::simple_logger();
        this->base_dir = std::filesystem::absolute(base_dir).lexically_normal();

        utils::Config cfg(data);

        LOG_DEBUG(this->log, "[{}] Seting up common config", __func__);
        // Common
        ssp_path = resolve(cfg.getString("simulation.ssp")).string();
        // `ssd` stays raw: it is archive-relative and is not rebased.
        ssd = cfg.getOr("simulation.ssd", "SystemStructure.ssd");

        run_dir = resolve(
            std::filesystem::path(cfg.getOr("simulation.run_dir", "./wd/default")));

        // Optional checkpoint path policy. Absent (or null) leaves it
        // unset, which permits any path.
        if (const auto *snapshot_dir_node = cfg.resolvePath("simulation.snapshot.directory");
            snapshot_dir_node != nullptr && !snapshot_dir_node->is_null())
        {
            if (!snapshot_dir_node->is_string())
            {
                throw std::invalid_argument(
                    "simulation.snapshot.directory must be a string");
            }
            snapshot_dir = resolve(
                std::filesystem::path(snapshot_dir_node->get<std::string>()));
        }

        // Model parameters (owns the experiment times).
        fmu.forward_derivatives = cfg.getOr("simulation.executor.forward_derivatives", true);
        fmu.fmu_logging = cfg.getOr("simulation.log.fmu", false);
        fmu.tolerance = cfg.getDouble("simulation.tolerance");
        fmu.start_time = utils::time::s_to_ns(cfg.getDouble("simulation.start_time"));
        fmu.timestep = utils::time::s_to_ns(cfg.getDouble("simulation.timestep"));
        fmu.end_time = utils::time::s_to_ns(cfg.getDouble("simulation.stop_time"));

        // Executor selection + tuning, parsed centrally here.
        executor = ExecutorOptions::from_json(data);

        // Initialization strategy, parsed centrally here.
        initialization = InitializationOptions::from_json(data);

        // Wall-clock pace: 0 means run as fast as possible.
        speed = cfg.getOr("simulation.speed", 0.0);
        if (!std::isfinite(speed) || speed < 0.0)
        {
            throw std::runtime_error("simulation.speed must be finite and greater than or equal to zero");
        }

        // Recording

        csv.enable = cfg.getOr("simulation.recording.csv.enable", true);
        if (csv.enable)
        {
            const auto csv_interval_s = cfg.getOr("simulation.recording.csv.interval", 0.0);
            if (csv_interval_s < 0.0)
            {
                throw std::runtime_error("simulation.recording.csv.interval must be greater than or equal to zero");
            }
            csv.interval = utils::time::s_to_ns(csv_interval_s);

            const auto csv_flush_interval_s = cfg.getOr("simulation.recording.csv.flush_interval", 1.0);
            if (csv_flush_interval_s < 0.0)
            {
                throw std::runtime_error("simulation.recording.csv.flush_interval must be greater than or equal to zero");
            }
            csv.flush_interval = utils::time::s_to_ns(csv_flush_interval_s);

            auto default_result_file = run_dir / "result.csv";
            csv.file = resolve(
                std::filesystem::path(cfg.getOr("simulation.recording.csv.file", default_result_file.string())));
        }

        sqlite.enable = cfg.getOr("simulation.recording.sqlite.enable", false);
        if (sqlite.enable)
        {
            // When config key is absent or empty, file is nullopt (auto-generate).
            // When present with non-empty string, use it (backward compat, [TIME] supported).
            const auto file_str = cfg.getOr("simulation.recording.sqlite.file", "");
            if (!file_str.empty())
            {
                // Explicit path: relative values resolve against `base_dir`,
                // not `run_dir`.
                sqlite.file = resolve(std::filesystem::path(file_str));
            }

            const auto sqlite_flush_interval_s = cfg.getOr("simulation.recording.sqlite.flush_interval", 1.0);
            if (sqlite_flush_interval_s < 0.0)
            {
                throw std::runtime_error("simulation.recording.sqlite.flush_interval must be greater than or equal to zero");
            }
            sqlite.flush_interval = utils::time::s_to_ns(sqlite_flush_interval_s);
        }
        wait_for_recorder = cfg.getOr("simulation.recording.wait_for", false);
        record_inputs = cfg.getOr("simulation.recording.record_inputs", false);
        record_derivatives = cfg.getOr("simulation.recording.record_derivatives", false);

        enable_recording = csv.enable || sqlite.enable;

        // Log
        auto default_log_file = run_dir / "sim.log";

        log_file = resolve(
            std::filesystem::path(cfg.getOr("simulation.log.file", default_log_file.string())));

        level_terminal = cfg.getOr("simulation.log.level_terminal", "debug");

        level_file = cfg.getOr("simulation.log.level_file", "disable");

        level_json = cfg.getOr("simulation.log.level_json", "disable");

        level_cutelog = cfg.getOr("simulation.log.level_cutelog", "disable");

        // Default stays per-run; an explicit relative value resolves against
        // `base_dir`. An absolute default passes through `resolve` unchanged.
        auto default_start_value_log_file = run_dir / "start_values.csv";

        start_value_log_file = resolve(std::filesystem::path(
            cfg.getOr("simulation.log.start_values", default_start_value_log_file.string())));

        LOG_DEBUG(this->log, "Setup of SharedConfig complete");
    }

}
