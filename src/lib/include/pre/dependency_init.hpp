#pragma once

namespace ssp4sim
{
    struct SharedConfig;
}

namespace ssp4sim::pre
{
    struct SimulationGraph;

    /// Initialize every model in dependency order: acyclic components exit
    /// initialization only after their upstream outputs are committed; cyclic
    /// components are iterated (Gauss-Seidel) up to
    /// `config.initialization.iterations` turns, stopping when every published
    /// value is stable within `config.initialization.tolerance`, before exiting.
    void initialize_dependency_order(SimulationGraph &graph,
                                     const SharedConfig &config);
}
