#include "../../main/cpp/rtxpt_authored_node_groups.h"
#include "../../main/cpp/rtxpt_registered_scene_graph.h"

#include <donut/engine/SceneTypes.h>
#include <chrono>
#include <iostream>
#include <string_view>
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

static void CheckIncrementalTopology(){
    constexpr size_t count=4096;
    auto graph=std::make_shared<Graph>();
    auto root=std::make_shared<SceneGraphNode>();graph->SetRootNode(root);
    auto material=std::make_shared<Material>();
    auto makeMesh=[&](size_t width){
        auto mesh=std::make_shared<MeshInfo>();mesh->objectSpaceBounds=dm::box3(dm::float3(0.f),dm::float3(1.f));
        while(width--){auto g=std::make_shared<MeshGeometry>();g->material=material;mesh->geometries.push_back(g);}
        return mesh;
    };
    auto attach=[&](const auto& mesh){return graph->AttachLeafNode(root,std::make_shared<MeshInstance>(mesh));};
    std::vector<NodePtr> nodes;for(size_t i=0;i<count;++i)nodes.push_back(attach(makeMesh(1)));
    graph->Refresh(1);graph->AdoptPublishedUnitRows();graph->AcknowledgeInstanceRows();
    auto victim=graph->DenseMeshes()[count/2].mesh,displaced=graph->DenseMeshes().back().mesh;
    auto shared=attach(displaced);auto fresh=makeMesh(1);
    for(const auto& node:nodes)if(std::static_pointer_cast<MeshInstance>(node->GetLeaf())->GetMesh()==victim){graph->Detach(node);break;}
    auto added=attach(fresh);added->SetTranslation(dm::double3(11.,0.,0.));
    size_t touched=0;
    auto checkChanged=[&](const auto& entry,size_t slot){
        Require(entry.mesh==fresh||entry.mesh==displaced,"Untouched geometry was renumbered");
        Require(entry.mesh->geometries.front()->globalGeometryIndex==int(slot),"Wrong geometry row");++touched;
    };
    Require(graph->RefreshUnitRows(2,checkChanged)&&touched==2,"Single edit did not limit geometry work to two rows");
    CheckRows(*graph,count+1);Require(graph->GetGeometryInstancesCount()==count+1,"Stale instance total");
    CheckPose(added,11.,0.);Require(root->GetGlobalBoundingBox().m_maxs.x==12.f,"Incorrect sparse bounds");
    const auto content=root->GetSubgraphContentFlags();
    Require(content!=SceneContentFlags::None,"Missing root content union");
    for(size_t i=0;i<graph->DenseMeshes().size();++i){const auto& mesh=graph->DenseMeshes()[i].mesh;
        Require(mesh->globalMeshIndex==int(i)&&mesh->geometries.front()->globalGeometryIndex==int(i),"Dense mesh slot collision");}
    graph->AcknowledgeInstanceRows();
    graph->Detach(shared);touched=0;
    Require(graph->RefreshUnitRows(3,checkChanged)&&!touched,"Shared instance removal changed geometry slots");
    CheckRows(*graph,count);CheckPose(added,11.,11.);graph->AcknowledgeInstanceRows();
    // Upstream owns mixed-width block layout and instance prefixes; switch
    // back to incremental numbering only after the next full publication.
    auto mixed=attach(makeMesh(3));Require(!graph->RefreshUnitRows(4,checkChanged),"Mixed-width scene used unit slots");
    graph->Refresh(4);Require(graph->GetGeometryInstancesCount()==count+3,"Wrong mixed-width prefix total");
    graph->AdoptPublishedUnitRows();graph->AcknowledgeInstanceRows();graph->Detach(mixed);
    Require(!graph->RefreshUnitRows(5,checkChanged),"Stale unit baseline reused");
    graph->Refresh(5);graph->AdoptPublishedUnitRows();graph->AcknowledgeInstanceRows();
    for(const auto& node:nodes)if(node->GetParent())graph->Detach(node);
    graph->Detach(added);
    Require(graph->RefreshUnitRows(6,checkChanged),"Empty publication fell off the incremental path");
    Require(graph->GetGeometryInstancesCount()==0&&root->GetSubgraphContentFlags()==SceneContentFlags::None
        &&root->GetGlobalBoundingBox().isempty(),"Removed geometry survived in bounds, content or numbering");
    std::cout<<"DENSE_GRAPH_PASS baseline="<<count<<" changedMeshRows=2 sharedRemoval=0 mixedWidthFallback=1 empty=1\n";
}

static void MeasureStreamingRemoval(){
    constexpr size_t residents=9216,batch=64,rounds=128;
    auto graph=std::make_shared<Graph>();
    graph->SetRootNode(std::make_shared<SceneGraphNode>());
    AuthoredNodeGroups groups;
    auto mesh=std::make_shared<MeshInfo>();mesh->geometries.push_back(std::make_shared<MeshGeometry>());
    mesh->geometries.front()->material=std::make_shared<Material>();
    std::vector<NodePtr> parents(residents),nodes(residents);
    auto add=[&](size_t i){parents[i]=groups.Acquire(*graph);nodes[i]=graph->AttachLeafNode(parents[i],std::make_shared<MeshInstance>(mesh));};
    for(size_t i=0;i<residents;++i)add(i);
    std::vector<double> elapsed;
    for(size_t round=0;round<rounds;++round){
        const auto start=std::chrono::steady_clock::now();
        for(size_t i=0;i<batch;++i){const auto slot=(round*batch+i)%residents;graph->Detach(nodes[slot]);groups.Release(*graph,parents[slot]);}
        elapsed.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
        for(size_t i=0;i<batch;++i)add((round*batch+i)%residents);
    }
    graph->Refresh(1);CheckRows(*graph,residents);
    Require(graph->GetMeshes().size()==1&&graph->GetGeometryCount()==1&&graph->GetMaterials().size()==1,"Shared resources lost after stream");
    std::sort(elapsed.begin(),elapsed.end());
    std::cout<<"STREAM_REMOVE residents="<<residents<<" batch="<<batch<<" rounds="<<rounds<<" p50_ms="<<elapsed[rounds/2]<<" p95_ms="<<elapsed[rounds*95/100]<<'\n';
}

int main(int argc,char** argv) try {
    if(argc==2&&std::string_view(argv[1])=="--measure-removal"){MeasureStreamingRemoval();return 0;}
    CheckIncrementalTopology();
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
