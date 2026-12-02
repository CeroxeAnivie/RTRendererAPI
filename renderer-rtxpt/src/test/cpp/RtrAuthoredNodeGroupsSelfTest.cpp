#include "../../main/cpp/rtxpt_authored_node_groups.h"
#include "../../main/cpp/rtxpt_registered_scene_graph.h"

#include <donut/engine/SceneTypes.h>
#include <iostream>
#include <vector>

using namespace donut::engine;
using rtr::upstream::AuthoredNodeGroups;
using Graph = rtr::upstream::RegisteredSceneGraph<MeshInfo>;
using NodePtr = std::shared_ptr<SceneGraphNode>;

static void Require(bool condition,const char* message) {
    if (!condition) throw std::runtime_error(message);
}

static size_t CountVisitedLeaves(SceneGraph& graph) {
    // The test only dirties leaf transforms and subgraph structure. Neither
    // ancestor local transforms nor content invalidations force a descent.
    size_t visited = 0;
    SceneGraphWalker walk(graph.GetRootNode().get());
    while (walk) {
        if (walk->GetLeaf()) ++visited;
        walk.Next((walk->GetDirtyFlags() & SceneGraphNode::DirtyFlags::SubgraphMask) != 0);
    }
    return visited;
}

static void CheckRows(Graph& graph,size_t count) {
    const auto& live = graph.GetMeshInstances();
    Require(live.size() == count,"Incorrect mesh instance count");
    for (size_t i = 0; i < count; ++i) {
        Require(live[i]->GetInstanceIndex() == int(i),"Incorrect native row owner");
        Require(live[i]->GetGeometryInstanceIndex() == int(i),"Incorrect geometry instance prefix");
    }
}

static void CheckPose(const NodePtr& node,double current,double previous) {
    Require(node->GetLocalToWorldTransform().m_translation.x == current,"Incorrect current pose");
    Require(node->GetPrevLocalToWorldTransform().m_translation.x == previous,"Incorrect previous pose");
}

int main() try {
    constexpr size_t count = 4096;
    auto flat = std::make_shared<Graph>();
    auto layered = std::make_shared<Graph>();
    flat->SetRootNode(std::make_shared<SceneGraphNode>());
    layered->SetRootNode(std::make_shared<SceneGraphNode>());
    AuthoredNodeGroups groups;
    auto mesh = std::make_shared<MeshInfo>();
    mesh->objectSpaceBounds = dm::box3(dm::float3(0.f),dm::float3(1.f));
    mesh->geometries.push_back(std::make_shared<MeshGeometry>());
    mesh->geometries.back()->material = std::make_shared<Material>();
    // MeshInfo's index belongs to a single native graph.
    auto flatMesh = std::make_shared<MeshInfo>();
    flatMesh->objectSpaceBounds = mesh->objectSpaceBounds;
    flatMesh->geometries.push_back(std::make_shared<MeshGeometry>());
    flatMesh->geometries.back()->material = std::make_shared<Material>();

    std::vector<NodePtr> flatLeaves, leaves, owners;
    NodePtr flatParent;
    for (size_t i = 0; i < count; ++i) {
        if (i % 64 == 0) flatParent = flat->Attach(flat->GetRootNode(),std::make_shared<SceneGraphNode>());
        flatLeaves.push_back(flat->AttachLeafNode(flatParent,std::make_shared<MeshInstance>(flatMesh)));
        owners.push_back(groups.Acquire(*layered));
        leaves.push_back(layered->AttachLeafNode(owners.back(),std::make_shared<MeshInstance>(mesh)));
    }
    flat->Refresh(1);
    layered->Refresh(1);
    CheckRows(*layered,count);

    for (size_t i = 0; i < count; i += 64) {
        const dm::double3 moved(3.,0.,0.);
        flatLeaves[i]->SetTranslation(moved);
        leaves[i]->SetTranslation(moved);
    }
    const size_t flatVisits = CountVisitedLeaves(*flat);
    const size_t layeredVisits = CountVisitedLeaves(*layered);
    Require(flatVisits == count && layeredVisits == count / 4,"Sparse edits did not skip resident siblings");
    flat->Refresh(2);
    layered->Refresh(2);
    CheckPose(leaves[0],3.,0.);
    CheckPose(leaves[17],0.,0.);
    Require(layered->GetRootNode()->GetGlobalBoundingBox().m_maxs.x == 4.f,"Sparse refresh lost moved bounds");

    auto moving = groups.Acquire(*layered,true);
    layered->Detach(leaves[0]);
    layered->Attach(moving,leaves[0]);
    groups.Release(*layered,owners[0]);
    owners[0] = moving;
    leaves[0]->SetTranslation(dm::double3(5.,0.,0.));
    layered->Refresh(3);
    CheckRows(*layered,count);
    CheckPose(leaves[0],5.,3.);
    CheckPose(leaves[64],3.,3.);
    layered->Refresh(4);
    CheckPose(leaves[0],5.,5.);

    for (size_t i = 0; i < 64; ++i) {
        layered->Detach(leaves[i]);
        groups.Release(*layered,owners[i]);
    }
    layered->Refresh(5);
    CheckRows(*layered,count-64);
    Require(layered->GetRootNode()->GetNumChildren() == (count-64)/64,"Empty branch or moving group leaked");
    Require(layered->GetRootNode()->GetGlobalBoundingBox().m_maxs.x == 4.f,"Removed moving bounds were retained");

    auto replacementGroup = groups.Acquire(*layered);
    auto replacement = layered->AttachLeafNode(replacementGroup,std::make_shared<MeshInstance>(mesh));
    layered->Refresh(6);
    CheckRows(*layered,count-63);
    CheckPose(replacement,0.,0.);
    Require(layered->GetRootNode()->GetNumChildren() == count/64,"Resident branch was not recreated");
    std::cout << "AUTHORED_NODE_GROUPS PASS sparseLeafVisits=" << flatVisits << "->" << layeredVisits << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << "AUTHORED_NODE_GROUPS FAIL " << error.what() << '\n';
    return 1;
}
