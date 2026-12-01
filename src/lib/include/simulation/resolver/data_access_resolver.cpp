#include "resolver/data_access_resolver.hpp"

#include "pre/3_simulation_graph/elements/model_fmu.hpp"
#include "signal/storage.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
    struct Entry
    {
        std::string name;
        std::uint64_t committed_count = 0;
        std::uint64_t committed_time = 0;
        std::size_t latest_area = 0;
    };
}

namespace ssp4sim::graph
{
    // The single install path: hand one shared resolver to every FmuModel in
    // `nodes`. The write path (mark_committed) and the read path
    // (copy_model_inputs) are driven by FmuModel through this instance. This
    // overwrites any resolver an inner executor may have installed, which is
    // the intent: the assembler's resolver is authoritative for the stack.
    void install_resolver(const std::vector<std::shared_ptr<Invocable>> &nodes,
                          std::shared_ptr<DataAccessResolver> resolver)
    {
        for (const auto &node : nodes)
        {
            if (auto *fmu = dynamic_cast<ssp4sim::graph::FmuModel *>(node->resolver_target()))
            {
                fmu->access_resolver = resolver;
            }
        }
    }

    // Assembly-side read policy (the flat counterpart of make_la2_stack's
    // resolver step for the flat executor families): derive a flat
    // DataAccessResolver over the nodes, stamped with the family's `mode`, and
    // install it on every model. The models own it for the pipeline's lifetime.
    void install_flat_resolver(const std::vector<std::shared_ptr<Invocable>> &nodes,
                               ssp4sim::scheduling::AccessMode mode)
    {
        std::vector<Invocable *> raw;
        raw.reserve(nodes.size());
        for (const auto &node : nodes)
        {
            raw.push_back(node->resolver_target());
        }

        std::shared_ptr<ssp4sim::scheduling::DataAccessResolver> resolver =
            std::make_shared<ssp4sim::scheduling::DataAccessResolver>(std::move(raw), mode);

        install_resolver(nodes, std::move(resolver));
    }
}

namespace ssp4sim::scheduling
{
    // Defensive neutral fallbacks for the protected helpers when asked about an
    // unknown model or connection. Never written, so sharing them is safe.
    const EdgeAccessRules k_unknown_edge_rules{};
    const detail::ModelStatus k_unknown_producer{};

    // ------------------------------------------------------------------
    // Opaque implementation state of the resolver. All tables are vectors
    // indexed by the unique, 0..Node::id_count() node id; connections are static
    // after graph build, so per-(model, connection) edge facts are a plain
    // vector-of-vectors lookup — no maps in the read path.
    // ------------------------------------------------------------------
    struct DataAccessResolver::State
    {
        // No-registered-producer sentinel.
        static constexpr std::size_t npos = std::size_t(-1);

        // One registered edge per (model, incoming connection), index-aligned with
        // model->connections so copy_model_inputs can resolve(model, i) directly.
        struct RegisteredEdge
        {
            // Transparent per-edge contract (wire facts + sampling intent); the
            // class policy in resolve_edge() is the authority on sampling.
            EdgeAccessRules access;
            std::size_t source_producer = npos; // status row; npos = unlinked
        };

        std::vector<std::vector<RegisteredEdge>> edges;                 // [model_id][connection_id]
        std::vector<std::unique_ptr<detail::ModelStatus>> status;       // [producer id], nullptr = unregistered

        // Stable producer name -> Node id, for snapshot/restore across a fresh
        // runner (Node ids are process-local).
        std::unordered_map<std::string, std::size_t> producer_by_name;

        // Fallback for source storages with no registered owner (unlinked, uc-14):
        // never committed, so every policy resolves them to invalid (D2/D13 gate).
        detail::ModelStatus never_committed{};
    };

    // ------------------------------------------------------------------
    // Build per-model edge rule tables from the graph nodes. Only FmuModel
    // nodes are registered: pass 1 records output-storage ownership and the
    // per-producer frontier rows, pass 2 snapshots each model's incoming
    // connections as edges in connections order. Wired edges carry `default_mode`
    // as their sampling policy; unlinked edges (no registered owner) are forced
    // to Latest (stale-only intent, uc-14) and also resolve against a
    // never-committed frontier.
    // ------------------------------------------------------------------
    DataAccessResolver::DataAccessResolver(std::vector<Invocable *> nodes,
                                           AccessMode default_mode)
    {
        std::unordered_map<ssp4sim::signal::SignalStorage *, std::size_t> owner;
        std::unordered_map<std::string, std::size_t> producer_by_name;

        // Pass 1: register ownership + the status row for each producer.
        for (const auto &node : nodes)
        {
            auto *fmu = dynamic_cast<ssp4sim::graph::FmuModel *>(node);
            if (fmu == nullptr)
            {
                continue;
            }
            owner.emplace(fmu->output_area.get(), static_cast<std::size_t>(fmu->id));

            // Graph names are unique; a collision here is a broken invariant.
            if (!producer_by_name.emplace(fmu->name, static_cast<std::size_t>(fmu->id)).second)
            {
                throw std::runtime_error(
                    "DataAccessResolver: duplicate producer name '" + fmu->name + "'");
            }
        }

        s_ = new DataAccessResolver::State;
        s_->producer_by_name = std::move(producer_by_name);

        // Tables are indexed by the process-wide Node id; size them to the
        // exclusive bound once — unused slots (non-model / executor ids) are
        // allowed, and every model id stays in range.
        const std::size_t bound =
            ssp4sim::utils::graph::Node::id_count();
        s_->edges.resize(bound);
        s_->status.resize(bound);

        // Pass 2: snapshot each target model's incoming connections as edges,
        // index-aligned with model->connections.
        for (const auto &node : nodes)
        {
            auto *fmu = dynamic_cast<ssp4sim::graph::FmuModel *>(node);
            if (fmu == nullptr)
            {
                continue;
            }

            std::vector<DataAccessResolver::State::RegisteredEdge> model_edges;
            model_edges.reserve(fmu->connections.size());

            for (const ssp4sim::graph::ConnectionInfo &c : fmu->connections)
            {
                DataAccessResolver::State::RegisteredEdge e;
                e.access.delay = static_cast<std::int64_t>(c.delay);

                auto owner_it = owner.find(c.source_storage);
                if (owner_it != owner.end())
                {
                    // Wired edge: the graph guarantees the source is one of the
                    // registered producers; sample with the configured default mode.
                    e.access.mode = default_mode;
                    e.source_producer = owner_it->second;
                }
                else
                {
                    // Unlinked (uc-14): no registered owner, hence no schedule
                    // happens-before. Forced to Latest (stale-only intent) and also
                    // resolves against never_committed, i.e. invalid (D2/D13).
                    e.access.mode = AccessMode::Latest;
                }

                model_edges.push_back(std::move(e));
            }

            s_->edges[fmu->id] = std::move(model_edges);
            s_->status[fmu->id] = std::make_unique<detail::ModelStatus>();
        }
    }

    // ------------------------------------------------------------------
    // Override one registered edge's sampling mode. No-op for unknown
    // model/connection. Graph-structure resolvers stamp edges they built from
    // the uniform default.
    // ------------------------------------------------------------------
    void DataAccessResolver::stamp_edge_mode(std::size_t model_id,
                                             std::size_t connection_id,
                                             AccessMode mode)
    {
        if (s_ == nullptr || model_id >= s_->edges.size())
        {
            return;
        }
        auto &model_edges = s_->edges[model_id];
        if (connection_id >= model_edges.size())
        {
            return;
        }
        model_edges[connection_id].access.mode = mode;
    }

    DataAccessResolver::~DataAccessResolver() noexcept
    {
        delete s_;
        s_ = nullptr;
    }

    // ------------------------------------------------------------------
    // Advance one producer's committed frontier. Called ONLY after the producer's
    // output bytes are fully visible (D17). No-op for producers the resolver has
    // not registered.
    // ------------------------------------------------------------------
    void DataAccessResolver::mark_committed(std::size_t model_id,
                                            std::uint64_t output_time,
                                            std::size_t area)
    {
        if (s_ == nullptr || model_id >= s_->status.size())
        {
            return;
        }

        detail::ModelStatus *frontier = s_->status[model_id].get();
        if (frontier == nullptr)
        {
            return;
        }

        // D17: publish the new frontier with release-store ordering and the
        // committed_count gate LAST, so a reader that acquires on the count sees
        // the whole frontier.
        frontier->committed_time.store(output_time, std::memory_order::release);
        frontier->latest_area.store(area, std::memory_order::release);
        frontier->committed_count.fetch_add(1, std::memory_order::release);
    }

    // ------------------------------------------------------------------
    // Per-producer committed frontiers. These are the resolver facts FMI state
    // does not cover. Producers are identified by their stable graph name
    // because Node ids are process-local.
    // ------------------------------------------------------------------
    void DataAccessResolver::serialize(serialize::Writer &out) const
    {
        std::vector<Entry> entries;
        if (s_ != nullptr)
        {
            std::vector<std::pair<std::string, std::size_t>> producers;
            producers.reserve(s_->producer_by_name.size());
            for (const auto &[name, id] : s_->producer_by_name)
            {
                producers.emplace_back(name, id);
            }
            std::sort(producers.begin(), producers.end(),
                      [](const auto &a, const auto &b)
                      {
                          return a.first < b.first;
                      });

            entries.reserve(producers.size());
            for (const auto &[name, id] : producers)
            {
                if (id >= s_->status.size() || s_->status[id] == nullptr)
                {
                    continue;
                }
                const detail::ModelStatus &frontier = *s_->status[id];
                entries.push_back(
                    {name,
                     frontier.committed_count.load(std::memory_order::acquire),
                     frontier.committed_time.load(std::memory_order::acquire),
                     frontier.latest_area.load(std::memory_order::acquire)});
            }
        }

        serialize::write_size(out, entries.size());
        for (const Entry &entry : entries)
        {
            serialize::write_text(out, entry.name, "resolver.frontier.name");
            out.write_u64(entry.committed_count);
            out.write_u64(entry.committed_time);
            serialize::write_size(out, entry.latest_area);
        }
    }

    void DataAccessResolver::deserialize(serialize::Reader &in)
    {
        const std::size_t frontier_count =
            serialize::read_count(in, 4 * sizeof(std::uint64_t));

        std::vector<Entry> entries;
        entries.reserve(frontier_count);
        for (std::size_t i = 0; i < frontier_count; ++i)
        {
            Entry entry;
            entry.name = serialize::read_text(in, "resolver.frontier.name");
            entry.committed_count = in.read_u64();
            entry.committed_time = in.read_u64();
            entry.latest_area = serialize::read_size(in);
            entries.push_back(std::move(entry));
        }

        if (entries.empty())
        {
            return;
        }
        if (s_ == nullptr)
        {
            throw serialize::Error(
                "serialize: DataAccessResolver has no state");
        }

        std::vector<detail::ModelStatus *> targets;
        targets.reserve(entries.size());
        for (const Entry &entry : entries)
        {
            const auto it = s_->producer_by_name.find(entry.name);
            if (it == s_->producer_by_name.end())
            {
                throw serialize::Error(
                    "serialize: unknown producer name '" + entry.name + "'");
            }
            if (it->second >= s_->status.size() || s_->status[it->second] == nullptr)
            {
                throw serialize::Error(
                    "serialize: no frontier for producer '" + entry.name + "'");
            }
            targets.push_back(s_->status[it->second].get());
        }

        // Match mark_committed's publication order: count last, so a reader
        // that acquires on the count sees the restored frontier.
        for (std::size_t i = 0; i < entries.size(); ++i)
        {
            detail::ModelStatus &frontier = *targets[i];
            frontier.committed_time.store(entries[i].committed_time,
                                          std::memory_order::release);
            frontier.latest_area.store(entries[i].latest_area,
                                       std::memory_order::release);
            frontier.committed_count.store(entries[i].committed_count,
                                           std::memory_order::release);
        }
    }

    // ------------------------------------------------------------------
    // Protected helpers backing copy_model_inputs and graph-aware stamping.
    // ------------------------------------------------------------------

    // Single-lookup edge view: the transparent per-edge contract + the source
    // producer's committed frontier in one bundle. Unknown (model, connection)
    // yields neutral defaults; unlinked edges resolve against never_committed.
    DataAccessResolver::EdgeAccess DataAccessResolver::edge(std::size_t model_id,
                                                            std::size_t connection_id)
    {
        EdgeAccess e{&k_unknown_edge_rules, &k_unknown_producer};
        if (s_ == nullptr || model_id >= s_->edges.size())
        {
            return e; // unknown model
        }
        const auto &model_edges = s_->edges[model_id];
        if (connection_id >= model_edges.size())
        {
            return e; // unknown connection
        }

        const DataAccessResolver::State::RegisteredEdge &re = model_edges[connection_id];
        e.rules = &re.access;
        e.status = &s_->never_committed; // unlinked (uc-14) unless a producer is registered
        if (re.source_producer != DataAccessResolver::State::npos &&
            re.source_producer < s_->status.size() &&
            s_->status[re.source_producer] != nullptr)
        {
            e.status = s_->status[re.source_producer].get();
        }
        return e;
    }

    // The (model, connection) edge's source producer (a Node id); npos when
    // unlinked (/ unknown). Backs graph-aware stamping (e.g. la2 intra-SCC edges).
    std::size_t DataAccessResolver::edge_source_producer(std::size_t model_id,
                                                         std::size_t connection_id)
    {
        if (s_ == nullptr || model_id >= s_->edges.size())
        {
            return no_producer;
        }
        const auto &model_edges = s_->edges[model_id];
        if (connection_id >= model_edges.size())
        {
            return no_producer;
        }
        const std::size_t src = model_edges[connection_id].source_producer;
        return (src == DataAccessResolver::State::npos) ? no_producer : src;
    }

    // The shared, per-mode dispatch: the edge's stamped AccessMode decides the
    // resolution recipe. This is the only resolve implementation needed now that
    // policy differences are pure construction-time data (default mode + stamps).
    ResolvedRead DataAccessResolver::resolve(std::size_t model_id,
                                             std::size_t connection_id,
                                             std::uint64_t step_start,
                                             std::uint64_t step_end)
    {
        const auto e = edge(model_id, connection_id);
        return detail::resolve_edge(*e.rules, *e.status, step_start, step_end);
    }

    // ------------------------------------------------------------------
    // The entire read path: one resolve() call + one copy per connection.
    // resolve() is the shared per-mode dispatch (policy differences are
    // construction-time data: default mode + stamp_edge_mode).
    // ------------------------------------------------------------------
    void DataAccessResolver::copy_model_inputs(ssp4sim::graph::FmuModel *target,
                                               std::size_t target_area,
                                               std::uint64_t step_start,
                                               std::uint64_t step_end)
    {
        if (s_ == nullptr || target == nullptr)
        {
            return;
        }

        const std::vector<ssp4sim::graph::ConnectionInfo> &connections = target->connections;

        for (std::size_t i = 0; i < connections.size(); ++i)
        {
            // Intentionally cheap per connection; the resolver's own edges are
            // index-aligned with target->connections.
            const ResolvedRead r = resolve(target->id, i, step_start, step_end);
            detail::copy_connection(connections[i], target_area, r);
        }
    }

}
