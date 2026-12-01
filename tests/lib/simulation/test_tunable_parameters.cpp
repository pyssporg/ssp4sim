// ---------------------------------------------------------------------------
// Tunable parameter slice: classification and runtime override behaviour.
//
// Tunable parameters reuse the per-model input area so the existing
// set_override/clear_override paths treat them like inputs. Fixed/constant
// parameters stay startup-only in the model's parameter map.
// ---------------------------------------------------------------------------
#include "cpp_api/simulator_core.hpp"

#include "pre/2_analysis_graph/elements/ssp_node.hpp"
#include "pre/2_analysis_graph/ssp_graph_data.hpp"
#include "pre/3_simulation_graph/builder/sim_graph_builder.hpp"
#include "pre/3_simulation_graph/elements/model_connector.hpp"
#include "pre/3_simulation_graph/elements/model_fmu.hpp"

#include "reference_ssp_fixture.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    using ssp4sim::analysis::AnalysisGraphData;
    using ssp4sim::analysis::SspConnector;
    using ssp4sim::analysis::SspConnectorNode;
    using ssp4sim::analysis::SspModel;
    using ssp4sim::analysis::SspModelNode;
    using ssp4sim::graph::ConnectorInfo;
    using ssp4sim::graph::FmuModel;
    using ssp4sim::signal::SignalStorage;
    using ssp4sim::types::Causality;
    using ssp4sim::types::DataType;
    using ssp4sim::types::Variability;

    struct BouncingBallGraph
    {
        AnalysisGraphData data;
        std::unique_ptr<SspModel> model;
    };

    /// Build the smallest analysis graph that exercises GraphBuilder's
    /// storage classification: one model node with its real connectors.
    BouncingBallGraph build_bouncing_ball_graph()
    {
        BouncingBallGraph graph;
        const auto fmu_dir = ssp4sim::tests::reference_ssp::fixture_fmu_dir("BouncingBall");
        REQUIRE(fs::exists(fmu_dir / "modelDescription.xml"));

        graph.model = std::make_unique<SspModel>(
            "fmu", fmu_dir.string(),
            std::map<std::string, ssp4sim::ext::ParameterValue>{});

        auto model_node = std::make_unique<SspModelNode>(graph.model.get());
        for (auto &connector : graph.model->connectors)
        {
            auto conn_node = std::make_unique<SspConnectorNode>(&connector);
            if (connector.causality == Causality::input)
            {
                conn_node->add_child(model_node.get());
            }
            else
            {
                model_node->add_child(conn_node.get());
            }
            graph.data.connector_nodes.push_back(std::move(conn_node));
        }
        graph.data.model_nodes.push_back(std::move(model_node));
        return graph;
    }

    std::vector<std::string> split_csv_row(const std::string &line)
    {
        std::vector<std::string> cells;
        std::istringstream stream(line);
        std::string cell;
        while (std::getline(stream, cell, ','))
        {
            const auto start = cell.find_first_not_of(' ');
            const auto end = cell.find_last_not_of(' ');
            cells.push_back(start == std::string::npos
                                ? std::string{}
                                : cell.substr(start, end - start + 1));
        }
        return cells;
    }

    std::string read_csv_value(const fs::path &path,
                               const std::string &column,
                               double time)
    {
        std::ifstream input(path);
        REQUIRE(input.is_open());

        std::string header;
        REQUIRE(std::getline(input, header));
        const auto columns = split_csv_row(header);

        std::size_t column_index = columns.size();
        for (std::size_t i = 0; i < columns.size(); ++i)
        {
            if (columns[i] == column)
            {
                column_index = i;
                break;
            }
        }
        REQUIRE(column_index < columns.size());

        std::string line;
        while (std::getline(input, line))
        {
            const auto cells = split_csv_row(line);
            if (cells.size() != columns.size())
            {
                continue;
            }
            if (std::abs(std::stod(cells[0]) - time) < 1e-6)
            {
                return cells[column_index];
            }
        }
        FAIL("no CSV row at time " << time << " in " << path);
        return {};
    }
}

// ---------------------------------------------------------------------------
// Description: Tunable parameters enter the input area, fixed/constant ones
//              stay in the parameter map with index -1.
// Rationale:   Only tunable parameters may be written after exit-init, so only
//              they can safely reuse the input-driven override path.
// ---------------------------------------------------------------------------
TEST_CASE("Tunable parameters reuse the input area", "[tunable][sim_graph_builder]")
{
    auto graph = build_bouncing_ball_graph();

    ssp4sim::graph::GraphBuilder builder(false, ssp4sim::FmuModelConfig{});
    auto models = builder.build(&graph.data);

    auto *model = dynamic_cast<FmuModel *>(models.at("fmu").get());
    REQUIRE(model != nullptr);

    // e is variability="tunable" in the BouncingBall FMU.
    auto input_it = model->inputs.find("fmu.e");
    REQUIRE(input_it != model->inputs.end());
    const ConnectorInfo &parameter = input_it->second;
    CHECK(parameter.variability == Variability::tunable);
    CHECK(parameter.is_parameter);
    CHECK(parameter.index != static_cast<uint32_t>(-1));
    CHECK(parameter.storage == model->input_area.get());
    REQUIRE(parameter.initial_value != nullptr);
    REQUIRE(parameter.initial_value->raw_ptr() != nullptr);
    double base_value = 0.0;
    std::memcpy(&base_value, parameter.initial_value->raw_ptr(), sizeof(double));
    CHECK(base_value == Catch::Approx(0.7));

    // g is fixed and remains a startup-only parameter.
    auto fixed_it = model->parameters.find("fmu.g");
    REQUIRE(fixed_it != model->parameters.end());
    CHECK(fixed_it->second.index == static_cast<uint32_t>(-1));
    CHECK(fixed_it->second.variability == Variability::fixed);
    CHECK(model->inputs.find("fmu.g") == model->inputs.end());
}

// ---------------------------------------------------------------------------
// Description: Base parameter values refresh the input slot before the affine
//              override runs, so clear restores the start value.
// Rationale:   A recycled ring slot may hold a stale value unless the base is
//              copied first; this is the Clear-restores-base contract.
// ---------------------------------------------------------------------------
TEST_CASE("Parameter base value is refreshed before overrides",
          "[tunable][sim_graph_builder]")
{
    SignalStorage storage(10, "input");
    const auto index = storage.add_variable("fmu.e", DataType::real, 0);
    storage.allocate();

    ConnectorInfo connector;
    connector.name = "fmu.e";
    connector.type = DataType::real;
    connector.size = sizeof(double);
    connector.index = static_cast<uint32_t>(index);
    connector.storage = &storage;
    connector.is_parameter = true;
    connector.initial_value = std::make_unique<ssp4sim::ext::ParameterValue>("fmu.e", DataType::real);
    double base_value = 0.7;
    connector.initial_value->store_value(&base_value);

    std::unordered_map<std::string, ConnectorInfo> inputs;
    inputs.emplace("fmu.e", std::move(connector));

    const auto area = storage.push(0);
    auto *slot = reinterpret_cast<double *>(storage.get_item(area, index));
    *slot = 99.0; // stale recycled slot

    ConnectorInfo::copy_parameter_values(inputs, &storage, area);
    CHECK(*slot == Catch::Approx(0.7));

    inputs.at("fmu.e").override = ssp4sim::Override{0.0, 0.5};
    ConnectorInfo::apply_overrides(inputs, &storage, area);
    CHECK(*slot == Catch::Approx(0.5));

    inputs.at("fmu.e").override.reset();
    ConnectorInfo::copy_parameter_values(inputs, &storage, area);
    ConnectorInfo::apply_overrides(inputs, &storage, area);
    CHECK(*slot == Catch::Approx(0.7));
}

// ---------------------------------------------------------------------------
// Description: A tunable override changes the recorded input column and clear
//              restores the start value. Fixed parameters never appear.
// Rationale:   End-to-end proof through SimulatorCore and the CSV recorder.
// ---------------------------------------------------------------------------
TEST_CASE("Tunable override is recorded and clear restores the start value",
          "[tunable][high_level]")
{
    const auto workdir = ssp4sim::tests::reference_ssp::project_root() /
                         "build" / "test_cpp_high_level" / "tunable_parameters";
    fs::remove_all(workdir);
    fs::create_directories(workdir);

    const auto ssp_root = ssp4sim::tests::reference_ssp::fixture_root("BouncingBall");
    REQUIRE(fs::exists(ssp_root / "SystemStructure.ssd"));

    nlohmann::json config;
    config["simulation"] = {
        {"ssp", ssp_root.string()},
        {"start_time", 0.0},
        {"stop_time", 0.2},
        {"timestep", 0.05},
        {"tolerance", 1e-6},
        {"speed", 0.0},
        {"working_dir", workdir.string()},
        {"executor", {{"method", "jacobi"}, {"forward_derivatives", false}}},
        {"recording", {{"csv", {{"enable", true},
                                {"file", (workdir / "result.csv").string()},
                                {"interval", 0.0}}},
                       {"record_inputs", true},
                       {"wait_for", false},
                       {"sqlite", {{"enable", false}}}}},
        {"log", {{"fmu", false},
                 {"level_terminal", "disable"},
                 {"level_file", "disable"},
                 {"level_json", "disable"},
                 {"level_cutelog", "disable"}}}};

    ssp4sim::SharedConfig shared =
        ssp4sim::SharedConfig::from_string(config.dump());
    ssp4sim::SimulatorCore core(std::move(shared));

    core.init();

    const auto targets = core.override_targets();
    CHECK(std::any_of(targets.begin(), targets.end(),
                      [](const ssp4sim::OverrideTarget &target) {
                          return target.side == ssp4sim::VariableSide::Input &&
                                 target.model == "fmu" && target.name == "e" &&
                                 target.scalable;
                      }));

    core.start();

    core.apply_override(ssp4sim::VariableSide::Input, "fmu", "e", 0.0, 0.5);
    core.step(); // pre at 0.00 -> recorded e = 0.5
    core.step(); // pre at 0.05 -> recorded e = 0.5

    core.clear_override(ssp4sim::VariableSide::Input, "fmu", "e");
    core.step(); // pre at 0.10 -> recorded e = 0.7
    core.step(); // pre at 0.15 -> recorded e = 0.7

    core.finish();

    const auto csv = workdir / "result.csv";
    REQUIRE(fs::exists(csv));
    CHECK(std::stod(read_csv_value(csv, "fmu.e", 0.05)) ==
          Catch::Approx(0.5));
    CHECK(std::stod(read_csv_value(csv, "fmu.e", 0.15)) ==
          Catch::Approx(0.7));

    std::ifstream input(csv);
    std::string header;
    REQUIRE(std::getline(input, header));
    CHECK(header.find("fmu.e") != std::string::npos);
    CHECK(header.find("fmu.g") == std::string::npos);
    CHECK(header.find("fmu.v_min") == std::string::npos);
}
