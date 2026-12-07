#include "ssp4cpp/utils/log.hpp"

#include "cpp_api/simulator.hpp"

#include <exception>
#include <filesystem>
#include <iostream>
#include <string>

#ifndef SSP4SIM_APP_VERSION
#define SSP4SIM_APP_VERSION "unknown"
#endif

static const char *SSP4SIM_DOCS_USAGE =
    "https://github.com/pyssporg/ssp4sim/blob/main/docs/usage.md";
static const char *SSP4SIM_DOCS_CONFIGURATION =
    "https://github.com/pyssporg/ssp4sim/blob/main/docs/configuration.md";

namespace
{
    void print_help(const char *program_name)
    {
        std::cout << "Usage: " << program_name << " [--working-dir <path>] <config.json>\n"
                  << "       " << program_name << " -h | --help\n"
                  << "       " << program_name << " -v | --version\n"
                  << "\n"
                  << "Run an SSP4SIM simulation from a JSON configuration file.\n"
                  << "\n"
                  << "Arguments:\n"
                  << "  config.json          Path to the simulation JSON configuration file.\n"
                  << "\n"
                  << "Options:\n"
                  << "  --working-dir <path> Base directory for relative paths in the config.\n"
                  << "                       Defaults to the current working directory.\n"
                  << "  -h, --help           Show this help message and exit.\n"
                  << "  -v, --version        Show the embedded CLI version and exit.\n"
                  << "\n"
                  << "Documentation:\n"
                  << "  " << SSP4SIM_DOCS_USAGE << "\n"
                  << "                        Usage, examples, and result artifacts.\n"
                  << "  " << SSP4SIM_DOCS_CONFIGURATION << "\n"
                  << "                        Full JSON configuration key reference.\n";
    }
}

int main(int argc, char *argv[])
{
    ssp4cpp::utils::log::Logger* log = ssp4cpp::utils::log::simple_logger();
    LOG_INFO(log, "---SSP4SIM---");

    std::string config_path;
    std::filesystem::path working_dir = std::filesystem::current_path();

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];

        if (arg == "-h" || arg == "--help")
        {
            print_help(argv[0]);
            return 0;
        }

        if (arg == "-v" || arg == "--version")
        {
            std::cout << SSP4SIM_APP_VERSION << '\n';
            return 0;
        }

        if (arg == "--working-dir")
        {
            if (i + 1 >= argc)
            {
                print_help(argv[0]);
                LOG_ERROR(log, "--working-dir requires a path");
                return 1;
            }
            working_dir = argv[++i];
            continue;
        }

        if (!arg.empty() && arg.front() == '-')
        {
            print_help(argv[0]);
            LOG_ERROR(log, "Unknown option: {}", arg);
            return 1;
        }

        if (!config_path.empty())
        {
            print_help(argv[0]);
            LOG_ERROR(log, "Only one config path is allowed");
            return 1;
        }

        config_path = arg;
    }

    if (config_path.empty())
    {
        print_help(argv[0]);
        LOG_ERROR(log, "Need a config path, --help, or --version");
        return 1;
    }

    LOG_INFO(log, "[{}] Config: {}", __func__, config_path);
    LOG_INFO(log, "[{}] Working dir: {}", __func__, working_dir.string());

    try
    {
        auto sim = ssp4sim::Simulator(
            ssp4sim::SharedConfig::from_file(config_path, working_dir));
        sim.init();
        sim.simulate();
    }
    catch (const std::exception &error)
    {
        // Startup and run failures (including a rejected FMU initialization)
        // are reported on stderr with a non-zero exit instead of terminating
        // the process with an unhandled exception.
        std::cerr << "ssp4sim: " << error.what() << '\n';
        return 1;
    }

    LOG_TRACE_L1(log, "[{}] exit", __func__);
    return 0;
}
