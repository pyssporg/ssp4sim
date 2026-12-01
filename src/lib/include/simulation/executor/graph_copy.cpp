#include "executor/graph_copy.hpp"

#include <string>
#include <unordered_map>
#include <utility>

namespace ssp4sim::graph
{
    namespace
    {
        class InvocableProxy final : public Invocable
        {
        public:
            explicit InvocableProxy(std::shared_ptr<Invocable> target)
                : target_(std::move(target))
            {
                name = target_->name;
                temporal_type = target_->temporal_type;
                delay = target_->delay;
                current_time = target_->current_time;
                walltime_ns = target_->walltime_ns;
            }

            void enter_init() override { target_->enter_init(); }
            void exit_init() override { target_->exit_init(); }
            void init() override { target_->init(); }

            uint64_t invoke(StepData data) override
            {
                auto result = target_->invoke(data);
                current_time = target_->current_time;
                walltime_ns = target_->walltime_ns;
                return result;
            }

            Invocable *resolver_target() override { return target_.get(); }

            std::string to_string() const override
            {
                return "InvocableProxy(" + target_->name + ")";
            }

        private:
            std::shared_ptr<Invocable> target_;
        };
    } // namespace

    std::vector<std::shared_ptr<Invocable>> copy_graph(
        const std::vector<std::shared_ptr<Invocable>> &nodes)
    {
        std::unordered_map<Invocable *, std::shared_ptr<Invocable>> proxies;
        std::vector<std::shared_ptr<Invocable>> copy;
        copy.reserve(nodes.size());
        proxies.reserve(nodes.size());

        for (auto &node : nodes)
        {
            auto proxy = std::make_shared<InvocableProxy>(node);
            proxies.emplace(node.get(), proxy);
            copy.push_back(std::move(proxy));
        }

        for (auto &node : nodes)
        {
            auto &proxy = proxies.at(node.get());
            for (auto *child : node->children)
            {
                auto it = proxies.find(static_cast<Invocable *>(child));
                if (it != proxies.end())
                {
                    proxy->add_child(it->second.get());
                }
            }
            for (auto *parent : node->parents)
            {
                auto it = proxies.find(static_cast<Invocable *>(parent));
                if (it != proxies.end())
                {
                    proxy->add_parent(it->second.get());
                }
            }
        }

        return copy;
    }
}
