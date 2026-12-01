#pragma once

#include "executor_base.hpp"

#include <memory>
#include <vector>

namespace ssp4sim::graph
{
    /// Copy the executor graph: one proxy per node, with a copied adjacency.
    /// Proxies delegate invoke/init and expose the original node through
    /// resolver_target(), so resolvers and FMUs keep their identity. Executors
    /// may freely rewire this copy; the original graph is never touched.
    std::vector<std::shared_ptr<Invocable>> copy_graph(
        const std::vector<std::shared_ptr<Invocable>> &nodes);
}
