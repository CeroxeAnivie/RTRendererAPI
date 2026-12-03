#pragma once

#include "rtxpt_dense_graph_refresh.h"
#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace rtr::upstream {

// Registration callbacks maintain a contiguous view of the native registry.
// Donut still owns registration, indexing and refresh. Reconciliation borrows
// this view only between completed mutations on the graph's owner thread.
template<class AuthoredMesh> class RegisteredSceneGraph final : public donut::engine::SceneGraph {
    using Base=donut::engine::SceneGraph;
    using Instance=donut::engine::MeshInstance;
    using Leaf=donut::engine::SceneGraphLeaf;
    using Mesh=donut::engine::MeshInfo;
    using Instances=std::vector<std::shared_ptr<Instance>>;
public:
    struct MeshEntry {
        std::shared_ptr<donut::engine::MeshInfo> mesh;
        AuthoredMesh* authored=nullptr;
    };

    RegisteredSceneGraph(){
        OnMeshAdded=[this](const auto& mesh){
            ++m_meshRevision;
            if(!m_meshSlots.emplace(mesh.get(),m_denseMeshes.size()).second)
                throw std::logic_error("Duplicate native mesh registration");
            m_denseMeshes.push_back({mesh,dynamic_cast<AuthoredMesh*>(mesh.get())});
            if(mesh->geometries.size()!=1){++m_nonUnitMeshes;m_unitRowsReady=false;}
            MarkMeshRow(m_denseMeshes.size()-1);
        };
        OnMeshRemoved=[this](const auto& mesh){
            ++m_meshRevision;
            const auto found=m_meshSlots.find(mesh.get());
            if(found==m_meshSlots.end())throw std::logic_error("Untracked native mesh removal");
            const size_t slot=found->second,last=m_denseMeshes.size()-1;
            if(mesh->geometries.size()!=1)--m_nonUnitMeshes;
            if(slot!=last){
                m_denseMeshes[slot]=std::move(m_denseMeshes[last]);
                m_meshSlots.at(m_denseMeshes[slot].mesh.get())=slot;
                MarkMeshRow(slot);
            }
            m_denseMeshes.pop_back();m_meshSlots.erase(found);
        };
        OnMaterialAdded=[this](const auto&){++m_materialRevision;};
        OnMaterialRemoved=[this](const auto&){++m_materialRevision;};
    }
    RegisteredSceneGraph(const RegisteredSceneGraph&)=delete;
    RegisteredSceneGraph& operator=(const RegisteredSceneGraph&)=delete;
    uint64_t MeshRegistryRevision()const{return m_meshRevision;}
    uint64_t MaterialRegistryRevision()const{return m_materialRevision;}

    // After a native full publication, adopt its actual GPU row order once.
    // Thereafter append and swap removal keep the mesh vector itself a dense
    // single-row allocator. A mixed-width interval must establish a new base.
    void AdoptPublishedUnitRows(){
        m_unitRowsReady=false;
        if(m_nonUnitMeshes||m_nullInstances||GetGeometryCount()!=m_denseMeshes.size()||!GetSkinnedMeshInstances().empty())return;
        for(size_t i=0;i<m_denseMeshes.size();++i){
            for(;;){
                const size_t home=m_denseMeshes[i].mesh->geometries.front()->globalGeometryIndex;
                if(home==i)break;
                if(home>=m_denseMeshes.size()||size_t(m_denseMeshes[home].mesh->geometries.front()->globalGeometryIndex)==home)
                    throw std::logic_error("Invalid published unit geometry permutation");
                std::swap(m_denseMeshes[i],m_denseMeshes[home]);
            }
        }
        for(size_t i=0;i<m_denseMeshes.size();++i){
            auto& mesh=m_denseMeshes[i].mesh;mesh->globalMeshIndex=int(i);m_meshSlots.at(mesh.get())=i;
        }
        m_indexedMaterialRevision=m_materialRevision;m_unitRowsReady=true;
    }
    void InvalidateUnitRows(){m_unitRowsReady=false;}
    template<class ChangedMesh> bool RefreshUnitRows(uint32_t frameIndex,ChangedMesh&& changed){
        const auto& root=GetRootNode();
        if(!m_unitRowsReady||m_nonUnitMeshes||m_nullInstances||!root||root->GetLeaf()||!HasPendingStructureChanges()
            ||!GetSkinnedMeshInstances().empty()||GetGeometryCount()!=m_denseMeshes.size())return false;
        for(const size_t i:m_changedMeshRows)if(i<m_denseMeshes.size()){
            const auto& entry=m_denseMeshes[i];entry.mesh->globalMeshIndex=int(i);
            entry.mesh->geometries.front()->globalGeometryIndex=int(i);changed(entry,i);
        }
        const auto& live=GetMeshInstances();
        for(const size_t i:m_changedInstanceRows)if(i<live.size())dense_graph::AssignInstance(*live[i],int(i));
        if(m_materialRevision!=m_indexedMaterialRevision){
            int slot=0;for(const auto& material:GetMaterials())material->materialID=slot++;
            m_indexedMaterialRevision=m_materialRevision;
        }
        dense_graph::RefreshHierarchy(*this,frameIndex);return true;
    }

    // Leaf registration keeps dense membership stable with swap removal. Native
    // Refresh still assigns every index and geometry-instance prefix. Consumers
    // reconcile only changed owners and any suffix whose prefix actually changed.
    template<class Visitor> void VisitChangedInstanceRows(Visitor&& visit)const{
        const auto& live=GetMeshInstances();
        if(live.size()!=m_instanceSlots.size())throw std::logic_error("Untracked native instance registry mutation");
        for(const auto index:m_changedInstanceRows)if(index<live.size())visit(live[index]);
        for(size_t index=m_geometryPrefixChangedFrom;index<live.size();++index)visit(live[index]);
    }
    template<class Visitor> void VisitMeshInstances(const Mesh* mesh,Visitor&& visit)const{
        const auto found=m_meshInstances.find(mesh);
        if(found==m_meshInstances.end())return;
        const auto& live=GetMeshInstances();
        for(const auto* instance:found->second)visit(live.at(m_instanceSlots.at(instance).dense));
    }
    void AcknowledgeInstanceRows(){
        for(const auto index:m_changedMeshRows)m_meshRowDirty[index]=0;
        m_changedMeshRows.clear();
        for(const auto index:m_changedInstanceRows)m_instanceRowDirty[index]=0;
        m_changedInstanceRows.clear();m_geometryPrefixChangedFrom=std::numeric_limits<size_t>::max();
    }

    const std::vector<MeshEntry>& DenseMeshes()const{
        if(m_denseMeshes.size()!=GetMeshes().size())throw std::logic_error("Native mesh registry changed without its registration callback");
        return m_denseMeshes;
    }

protected:
    void RegisterLeaf(const std::shared_ptr<Leaf>& leaf)override{
        Base::RegisterLeaf(leaf);
        const auto instance=std::dynamic_pointer_cast<Instance>(leaf);
        if(!instance)return;
        if(!instance->GetMesh())++m_nullInstances;
        const auto& live=GetMeshInstances();
        if(live.empty()||live.back()!=instance)throw std::logic_error("Native instance registration did not append its owner");
        auto& users=m_meshInstances[instance->GetMesh().get()];
        if(!m_instanceSlots.emplace(instance.get(),InstanceSlot{live.size()-1,users.size()}).second)
            throw std::logic_error("Duplicate native instance registration");
        users.push_back(instance.get());MarkInstanceRow(live.size()-1);
        // A reparent unregisters and immediately registers the same leaf. Undo
        // its swap only when both leaves still identify those published native
        // rows; genuine removal/reinsertion after compaction keeps its new slot.
        const int home=instance->GetInstanceIndex();
        const size_t last=live.size()-1;
        if(home>=0&&size_t(home)<last&&live[home]->GetInstanceIndex()==int(last)){
            auto& mutableLive=const_cast<Instances&>(live);
            const auto homeCount=live[home]->GetMesh()->geometries.size();
            const auto lastCount=instance->GetMesh()->geometries.size();
            std::swap(mutableLive[home],mutableLive[last]);
            m_instanceSlots.at(instance.get()).dense=home;
            m_instanceSlots.at(live[last].get()).dense=last;
            MarkInstanceRow(home);
            if(homeCount!=lastCount)m_geometryPrefixChangedFrom=std::min(m_geometryPrefixChangedFrom,size_t(home)+1);
        }
    }
    void UnregisterLeaf(const std::shared_ptr<Leaf>& leaf)override{
        const auto instance=std::dynamic_pointer_cast<Instance>(leaf);
        if(!instance){Base::UnregisterLeaf(leaf);return;}
        if(!instance->GetMesh())--m_nullInstances;
        const auto slot=m_instanceSlots.find(instance.get());
        if(slot==m_instanceSlots.end())throw std::logic_error("Untracked native instance removal");
        // The graph owns this vector; mutate it only inside its registration
        // lifecycle, before native Refresh or any table reader can observe it.
        auto& live=const_cast<Instances&>(GetMeshInstances());
        const size_t index=slot->second.dense,last=live.size()-1;
        if(index>=live.size()||live[index]!=instance)throw std::logic_error("Stale native instance registration slot");
        if(index!=last){
            const auto oldCount=instance->GetMesh()?instance->GetMesh()->geometries.size():0;
            const auto movedCount=live[last]->GetMesh()?live[last]->GetMesh()->geometries.size():0;
            std::swap(live[index],live[last]);m_instanceSlots.at(live[index].get()).dense=index;MarkInstanceRow(index);
            if(oldCount!=movedCount)m_geometryPrefixChangedFrom=std::min(m_geometryPrefixChangedFrom,index+1);
        }
        const auto& mesh=instance->GetMesh();
        if(mesh&&!mesh->skinPrototype)dense_graph::ReleaseLastInstance(*this,instance);
        else Base::UnregisterLeaf(leaf);
        auto users=m_meshInstances.find(instance->GetMesh().get());
        const size_t meshIndex=slot->second.mesh;
        if(meshIndex+1!=users->second.size()){
            users->second[meshIndex]=users->second.back();m_instanceSlots.at(users->second[meshIndex]).mesh=meshIndex;
        }
        users->second.pop_back();if(users->second.empty())m_meshInstances.erase(users);
        m_instanceSlots.erase(slot);
    }

private:
    void MarkMeshRow(size_t index){
        if(!m_unitRowsReady)return;
        if(index>=m_meshRowDirty.size())m_meshRowDirty.resize(index+1);
        if(!m_meshRowDirty[index]){m_meshRowDirty[index]=1;m_changedMeshRows.push_back(index);}
    }
    bool m_unitRowsReady=false;
    size_t m_nonUnitMeshes=0,m_nullInstances=0;
    uint64_t m_indexedMaterialRevision=0;
    std::vector<size_t> m_changedMeshRows;
    std::vector<uint8_t> m_meshRowDirty;
    struct InstanceSlot{size_t dense,mesh;};
    void MarkInstanceRow(size_t index){
        if(m_instanceRowDirty.size()<=index)m_instanceRowDirty.resize(index+1);
        if(!m_instanceRowDirty[index]){m_instanceRowDirty[index]=1;m_changedInstanceRows.push_back(index);}
    }
    std::vector<MeshEntry> m_denseMeshes;
    std::unordered_map<const donut::engine::MeshInfo*,size_t> m_meshSlots;
    uint64_t m_meshRevision=0,m_materialRevision=0;
    std::unordered_map<const Instance*,InstanceSlot> m_instanceSlots;
    std::unordered_map<const Mesh*,std::vector<const Instance*>> m_meshInstances;
    std::vector<size_t> m_changedInstanceRows;
    std::vector<uint8_t> m_instanceRowDirty;
    size_t m_geometryPrefixChangedFrom=std::numeric_limits<size_t>::max();
};

} // namespace rtr::upstream
