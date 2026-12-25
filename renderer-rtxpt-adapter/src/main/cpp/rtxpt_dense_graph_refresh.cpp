#include "rtxpt_dense_graph_refresh.h"

namespace rtr::upstream::dense_graph {
using namespace donut::engine;
namespace {
// The pinned Donut revision combines hierarchy refresh with hash-order dense
// numbering in one nonvirtual call. Bind the exact typed members here (explicit
// instantiation, [temp.explicit]); no layout offsets or vendor header changes.
template<class Tag,typename Tag::Member Field> struct Bind {
    friend auto field(Tag) -> typename Tag::Member {return Field;}
};
#define RTR_GRAPH_MEMBER(Tag,Type,Owner,Name) \
    struct Tag {using Member=Type Owner::*;friend Member field(Tag);}; \
    template struct Bind<Tag,&Owner::Name>
using Dirty=SceneGraphNode::DirtyFlags;
RTR_GRAPH_MEMBER(InstanceIndex,int,MeshInstance,m_InstanceIndex);
RTR_GRAPH_MEMBER(GeometryInstanceIndex,int,MeshInstance,m_GeometryInstanceIndex);
RTR_GRAPH_MEMBER(GeometryInstances,size_t,SceneGraph,m_GeometryInstancesCount);
RTR_GRAPH_MEMBER(GeometryCount,size_t,SceneGraph,m_GeometryCount);
RTR_GRAPH_MEMBER(RootDirty,Dirty,SceneGraphNode,m_Dirty);
RTR_GRAPH_MEMBER(RootLeafContent,SceneContentFlags,SceneGraphNode,m_LeafContent);
RTR_GRAPH_MEMBER(RootSubgraphContent,SceneContentFlags,SceneGraphNode,m_SubgraphContent);
#undef RTR_GRAPH_MEMBER
}

void AssignInstance(MeshInstance& instance,int slot){
    instance.*field(InstanceIndex{})=slot;
    instance.*field(GeometryInstanceIndex{})=slot;
}
void ReleaseLastInstance(SceneGraph& graph,const std::shared_ptr<MeshInstance>& instance){
    auto& live=const_cast<std::vector<std::shared_ptr<MeshInstance>>&>(graph.GetMeshInstances());
    const auto& mesh=instance->GetMesh();
    if(live.empty()||live.back()!=instance||!mesh||mesh->skinPrototype)
        throw std::logic_error("Invalid dense instance release");
    // Keep the pinned graph's exact reference-count and callback order. Only
    // the final search for an instance whose position we already own is elided.
    if(const_cast<ResourceTracker<MeshInfo>&>(graph.GetMeshes()).Release(mesh)){
        graph.*field(GeometryCount{})-=mesh->geometries.size();
        if(graph.OnMeshRemoved)graph.OnMeshRemoved(mesh);
    }
    auto& materials=const_cast<ResourceTracker<Material>&>(graph.GetMaterials());
    for(const auto& geometry:mesh->geometries)
        if(materials.Release(geometry->material)&&graph.OnMaterialRemoved)graph.OnMaterialRemoved(geometry->material);
    live.pop_back();
}
void RefreshHierarchy(SceneGraph& graph,uint32_t frameIndex){
    graph.*field(GeometryInstances{})=graph.GetMeshInstances().size();
    auto& root=*graph.GetRootNode();
    // A structural root recomputes its bounds and starts its content union
    // empty. Preserve both behaviours without setting SubgraphContentUpdate:
    // that would force every descendant, even clean branches, to be visited.
    root.*field(RootLeafContent{})=SceneContentFlags::None;
    root.*field(RootSubgraphContent{})=SceneContentFlags::None;
    auto& dirty=root.*field(RootDirty{});
    dirty=(dirty&~Dirty::SubgraphStructure)|Dirty::SubgraphTransforms;
    graph.Refresh(frameIndex);
}
}
