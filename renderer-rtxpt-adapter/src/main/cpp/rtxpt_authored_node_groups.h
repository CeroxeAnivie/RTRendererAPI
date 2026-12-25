#pragma once

#include <donut/engine/SceneGraph.h>
#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace rtr::upstream {

// Donut visits all siblings below a dirty parent. Keep a wide group for
// frequently moving instances and split resident groups into smaller branches
// so sparse edits visit fewer siblings. The extra parents are all identity
// nodes. Native registration, bounds and previous poses stay with Donut.
class AuthoredNodeGroups {
    using Node = donut::engine::SceneGraphNode;
    using Graph = donut::engine::SceneGraph;
    using NodePtr = std::shared_ptr<Node>;

    static constexpr size_t ResidentGroupCapacity = 16;
    static constexpr size_t GroupsPerBranch = 4;
    static constexpr size_t MovingGroupCapacity = ResidentGroupCapacity * GroupsPerBranch;

    struct Group {
        NodePtr branch;
        size_t members = 0;
    };

    std::unordered_map<Node*,Group> m_groups;
    std::unordered_map<Node*,size_t> m_branchChildren;
    std::vector<NodePtr> m_openResidentGroups, m_openMovingGroups, m_openBranches;

    NodePtr AcquireBranch(Graph& graph) {
        if (m_openBranches.empty()) {
            auto branch = graph.Attach(graph.GetRootNode(),std::make_shared<Node>());
            m_branchChildren.emplace(branch.get(),0);
            m_openBranches.push_back(branch);
        }
        auto branch = m_openBranches.back();
        if (++m_branchChildren.at(branch.get()) == GroupsPerBranch)
            m_openBranches.pop_back();
        return branch;
    }

    void ReleaseBranch(Graph& graph,const NodePtr& branch) {
        auto children = m_branchChildren.find(branch.get());
        if (children->second-- == GroupsPerBranch)
            m_openBranches.push_back(branch);
        if (!children->second) {
            std::erase(m_openBranches,branch);
            graph.Detach(branch);
            m_branchChildren.erase(children);
        }
    }

public:
    static constexpr size_t MovingMinimumInstances = MovingGroupCapacity * 4;

    NodePtr Acquire(Graph& graph,bool moving = false) {
        auto& open = moving ? m_openMovingGroups : m_openResidentGroups;
        if (open.empty()) {
            auto branch = moving ? NodePtr{} : AcquireBranch(graph);
            auto group = graph.Attach(branch ? branch : graph.GetRootNode(),std::make_shared<Node>());
            m_groups.emplace(group.get(),Group{std::move(branch)});
            open.push_back(group);
        }
        auto group = open.back();
        const auto capacity = moving ? MovingGroupCapacity : ResidentGroupCapacity;
        if (++m_groups.at(group.get()).members == capacity)
            open.pop_back();
        return group;
    }

    void Release(Graph& graph,const NodePtr& group) {
        auto state = m_groups.find(group.get());
        if (state == m_groups.end() || !state->second.members)
            throw std::logic_error("Invalid authored node group");
        auto& branch = state->second.branch;
        auto& open = branch ? m_openResidentGroups : m_openMovingGroups;
        const auto capacity = branch ? ResidentGroupCapacity : MovingGroupCapacity;
        if (state->second.members-- == capacity)
            open.push_back(group);
        if (!state->second.members) {
            std::erase(open,group);
            graph.Detach(group);
            if (branch) ReleaseBranch(graph,branch);
            m_groups.erase(state);
        }
    }

    // The corresponding graph has already left the renderer.
    void Clear() {
        m_groups.clear();
        m_branchChildren.clear();
        m_openResidentGroups.clear();
        m_openMovingGroups.clear();
        m_openBranches.clear();
    }
};

} // namespace rtr::upstream
