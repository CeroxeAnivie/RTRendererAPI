#pragma once
#include <algorithm>
#include <array>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <vector>
#include <donut/engine/SceneGraph.h>
#include <donut/engine/ThreadPool.h>
#include <nvrhi/nvrhi.h>
#include <nvrhi/common/misc.h>
#include "rtxpt_scene_delta.h"
#include "rtxpt_diagnostics.h"

namespace rtr::upstream {
// Direct requests have their own retained frame inputs, as GPUScene did in 5.0.
// Sample's CPU/GPU TLAS switch owns exact-count temporary buffers and frame-wide
// worker caches. Neither is needed to translate authored instances to DXR.
// Native scene IDs and transforms remain authoritative; NVRHI owns all builds,
// barriers, upload storage and fence-aware command-list resource references.
class DirectFrameInputs final {
    nvrhi::BufferHandle m_instances;
    std::vector<nvrhi::rt::InstanceDesc> m_rows;
    std::vector<uint32_t> m_dirty;
    // Full reconciliation reads an immutable, densely reindexed graph. Each
    // lane owns disjoint descriptor rows and appends only to its own journal.
    // Only the owner merges them and records NVRHI commands.
    static constexpr size_t MinRowsPerLane=1024, MaxLanes=4;
    // PayloadPack subject "Direct TLAS input rows". Low bits are shared diagnostic flags.
    enum PackFlag : uint64_t { InputGrew=1ull<<16, NoBaseline=1ull<<17, PolicyChanged=1ull<<18,
        BlasRevisionChanged=1ull<<19, GraphSnapshot=1ull<<20, WholeBufferUpload=1ull<<21 };
    std::array<std::vector<uint32_t>,MaxLanes> m_denseChanges;
    std::vector<uint64_t> m_marks;
    uint64_t m_epoch=0,m_blasRevision=0;
    bool m_policy=false,m_valid=false;
public:
    void Reset(){m_instances=nullptr;m_rows.clear();m_dirty.clear();m_marks.clear();m_valid=false;}
    template<class CopyCurrentPose,class FindInstance,class MaskLookup,class ChangedMasks>
    void Build(nvrhi::IDevice* device,nvrhi::ICommandList* commands,
        nvrhi::rt::IAccelStruct* tlas,const donut::engine::SceneGraph& graph,donut::engine::ThreadPool& workers,bool forceOpaque,
        const RtrSceneRowChanges& changes,uint64_t blasRevision,CopyCurrentPose&& copyCurrentPose,
        FindInstance&& findInstance,MaskLookup&& instanceMask,const ChangedMasks& changedMasks){
        const auto& instances=graph.GetMeshInstances();
        if(instances.empty()||!tlas||!graph.GetSkinnedMeshInstances().empty())
            throw std::logic_error("Direct frame requires live authored non-skinned instances");
        const size_t previousCount=m_rows.size();
        const bool baselineValid=m_valid;
        // A failed growth or a partial CPU update must force complete publication on retry.
        m_valid=false;
        m_rows.resize(instances.size());m_dirty.clear();
        const bool allocate=!m_instances||m_instances->getDesc().byteSize<instances.size()*sizeof(m_rows[0]);
        nvrhi::BufferHandle previousBuffer;
        if(allocate){
            if(baselineValid)previousBuffer=m_instances;
            nvrhi::BufferDesc desc;
            desc.byteSize=nvrhi::align<size_t>(instances.size(),1024)*sizeof(m_rows[0]);
            desc.structStride=sizeof(m_rows[0]);desc.debugName="API retained direct TLAS inputs";
            desc.isAccelStructBuildInput=true;desc.initialState=nvrhi::ResourceStates::AccelStructBuildInput;
            desc.keepInitialState=true;m_instances=device->createBuffer(desc);
            if(!m_instances)throw std::runtime_error("Direct TLAS input allocation failed");
        }
        // Native reindexing, policy changes and complete AS recreation retain
        // full reconciliation. Local BLAS-address and pose edits use the exact
        // instance users recorded by Resources, without inspecting other rows.
        const bool full=!baselineValid||m_policy!=forceOpaque||m_blasRevision!=blasRevision||changes.snapshot;
        m_marks.resize(instances.size());if(++m_epoch==0){std::fill(m_marks.begin(),m_marks.end(),0);++m_epoch;}
        size_t copyBytes=0;
        bool fullUpload=false;
        {RtrDiagnostics::Scope pack(RtrDiagnostics::PayloadPack,full?instances.size():changes.tlasInstances.size()+changedMasks.size(),0,1,0,
            RtrDiagnostics::Identity("Direct TLAS input rows"));
        size_t examined=0;
        const bool republish=!baselineValid;
        // DEEP records why all rows needed reconciliation and whether GPU storage grew.
        if(allocate)pack.event[11]|=InputGrew;
        if(!baselineValid)pack.event[11]|=NoBaseline;
        if(m_policy!=forceOpaque)pack.event[11]|=PolicyChanged;
        if(m_blasRevision!=blasRevision)pack.event[11]|=BlasRevisionChanged;
        if(changes.snapshot)pack.event[11]|=GraphSnapshot;
        const auto packRow=[&](size_t i,const auto& instance,std::vector<uint32_t>& dirty){
            const auto& mesh=instance->GetMesh();
            if(!mesh->accelStruct)throw std::logic_error("Direct TLAS input is not prepared");
            nvrhi::rt::InstanceDesc row;
            row.blasDeviceAddress=mesh->accelStruct->getDeviceAddress();row.instanceMask=instanceMask(instance);
            row.instanceID=instance->GetGeometryInstanceIndex();
            row.instanceContributionToHitGroupIndex=instance->GetGeometryInstanceIndex();
            row.flags=forceOpaque?nvrhi::rt::InstanceFlags::ForceOpaque:nvrhi::rt::InstanceFlags::None;
            copyCurrentPose(instance,row.transform);
            if(republish||i>=previousCount||std::memcmp(&m_rows[i],&row,sizeof(row))!=0){
                m_rows[i]=row;dirty.push_back(uint32_t(i));
            }
        };
        if(full){
            examined=instances.size();
            const size_t lanes=std::clamp(examined/MinRowsPerLane,size_t(1),MaxLanes);
            if(lanes==1){
                for(size_t i=0;i<examined;++i)packRow(i,instances[i],m_dirty);
            }else{
                std::array<std::exception_ptr,MaxLanes> errors{};
                auto packRange=[&](size_t lane){
                    auto& dirty=m_denseChanges[lane];dirty.clear();
                    try{
                        for(size_t i=examined*lane/lanes,end=examined*(lane+1)/lanes;i<end;++i)
                            packRow(i,instances[i],dirty);
                    }catch(...){errors[lane]=std::current_exception();}
                };
                // This is the sample's dedicated frame pool. Join already queued
                // work even if allocating a later task fails.
                try{
                    for(size_t lane=1;lane<lanes;++lane)workers.AddTask([&,lane]{packRange(lane);});
                    packRange(0);
                }catch(...){workers.WaitForTasks();throw;}
                workers.WaitForTasks();
                for(size_t lane=0;lane<lanes;++lane){
                    if(errors[lane])std::rethrow_exception(errors[lane]);
                    const auto& dirty=m_denseChanges[lane];m_dirty.insert(m_dirty.end(),dirty.begin(),dirty.end());
                }
            }
        }
        else{
            const auto reconcile=[&](size_t i,const auto& instance){
                if(i>=instances.size()||instances[i]!=instance)throw std::logic_error("Stale direct TLAS row journal");
                if(m_marks[i]==m_epoch)return;
                m_marks[i]=m_epoch;++examined;packRow(i,instance,m_dirty);
            };
            // A row that changed owner may keep the same pose. Repack its ID,
            // BLAS and mask from the live owner, including dense swap/removal.
            for(const auto& instance:changes.instances)reconcile(size_t(instance->GetInstanceIndex()),instance);
            for(const auto& instance:changes.tlasInstances)reconcile(size_t(instance->GetInstanceIndex()),instance);
            for(size_t i=previousCount;i<instances.size();++i)reconcile(i,instances[i]);
            for(const auto& name:changedMasks)if(auto instance=findInstance(name))reconcile(size_t(instance->GetInstanceIndex()),instance);
            std::sort(m_dirty.begin(),m_dirty.end());
        }
        // Like the 5.0 upload planner, combine adjacent dirty rows. A fragmented
        // change uses one full upload rather than hundreds of tiny writes.
        size_t runs=0;
        for(size_t i=0;i<m_dirty.size();++i)if(i==0||m_dirty[i]!=m_dirty[i-1]+1)++runs;
        fullUpload=runs>64||m_dirty.size()==m_rows.size();
        if(fullUpload)pack.event[11]|=WholeBufferUpload;
        else if(previousBuffer)copyBytes=previousCount*sizeof(m_rows[0]);
        pack.event[8]=m_dirty.size();pack.event[9]=examined;pack.event[21]=copyBytes;}
        if(fullUpload)
            commands->writeBuffer(m_instances,m_rows.data(),m_rows.size()*sizeof(m_rows[0]));
        else {
            // The command list retains both buffers through the copy. Dirty rows overwrite
            // the copied prefix, including dense swaps, changed masks and BLAS addresses.
            if(copyBytes)commands->copyBuffer(m_instances,0,previousBuffer,0,copyBytes);
            for(size_t first=0;first<m_dirty.size();){
                size_t end=first+1;while(end<m_dirty.size()&&m_dirty[end]==m_dirty[end-1]+1)++end;
                commands->writeBuffer(m_instances,m_rows.data()+m_dirty[first],(end-first)*sizeof(m_rows[0]),size_t(m_dirty[first])*sizeof(m_rows[0]));
                first=end;
            }
        }
        commands->setBufferState(m_instances,nvrhi::ResourceStates::AccelStructBuildInput);
        commands->setAccelStructState(tlas,nvrhi::ResourceStates::AccelStructWrite);commands->commitBarriers();
        commands->buildTopLevelAccelStructFromBuffer(tlas,m_instances,0,instances.size(),nvrhi::rt::AccelStructBuildFlags::AllowEmptyInstances);
        m_policy=forceOpaque;m_blasRevision=blasRevision;m_valid=true;
    }
};
}
