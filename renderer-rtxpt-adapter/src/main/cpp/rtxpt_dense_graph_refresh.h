#pragma once

#include <donut/engine/SceneGraph.h>

namespace rtr::upstream::dense_graph {
void AssignInstance(donut::engine::MeshInstance& instance,int slot);
// The registration journal already moved this ordinary mesh instance to the tail.
void ReleaseLastInstance(donut::engine::SceneGraph& graph,const std::shared_ptr<donut::engine::MeshInstance>& instance);
// Only for an empty grouping root, one geometry per live mesh/instance and
// indices already assigned by the registration journal on the graph owner.
void RefreshHierarchy(donut::engine::SceneGraph& graph,uint32_t frameIndex);
}
