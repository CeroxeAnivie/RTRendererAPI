#pragma once

#include <nvrhi/d3d12.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <vector>
#include "rtxpt_fence.h"
#include "rtxpt_world_frame.h"

// A frame is never leased speculatively: the graphics queue has already
// enqueued its ready signal, and a caller can request only its own frame.
class RtrWorldFrames {
    struct Slot {
        std::array<nvrhi::TextureHandle,2> planes;
        std::array<uint64_t,2> allocation{};
        std::array<HANDLE,2> handles{};
        Microsoft::WRL::ComPtr<ID3D12Fence> fence;
        HANDLE fenceHandle=nullptr;
        uint64_t generation=0,ready=0,sequence=0,revision=0,resources=0;
        uint32_t width=0,height=0;
        bool published=false,leased=false,returned=false,imported=false;
        ~Slot(){if(fenceHandle)CloseHandle(fenceHandle);}
    };
    std::array<Slot,3> slots;
    std::mutex mutex;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    uint64_t adapter=0;
    int recording=-1;
    inline static std::atomic<uint64_t> generations{1};

    static void Check(HRESULT hr,const char* operation) {
        if(FAILED(hr)){RtrLatchDeviceFailure(hr);throw std::runtime_error(operation);}
    }
    static bool Available(const Slot& slot) {
        if(!slot.published)return true;
        if(slot.leased&&!slot.returned)return false;
        return RtrCompletedFence(slot.fence.Get())>=slot.ready+(slot.imported?1:0);
    }
public:
    bool CanPublish(){
        std::lock_guard lock(mutex);
        RtrRequireHealthy();
        for(size_t i=0;i<slots.size();++i)if(int(i)!=recording&&Available(slots[i]))return true;
        return false;
    }
    void Record(nvrhi::IDevice* device,nvrhi::ICommandList* commands,const RtrWorldFrame& frame,
            nvrhi::ITexture* color,nvrhi::ITexture* depth){
        std::lock_guard lock(mutex);
        RtrRequireHealthy();
        if(recording>=0||commands->getDesc().queueType!=nvrhi::CommandQueue::Graphics)
            throw std::logic_error("Invalid world output recording state");
        int index=-1;
        for(size_t i=0;i<slots.size();++i)if(Available(slots[i])){
            if(index<0)index=int(i);
            if(slots[i].width==frame.width&&slots[i].height==frame.height){index=int(i);break;}
        }
        if(index<0)throw std::runtime_error("All shared world slots are pending retirement");
        auto& slot=slots[size_t(index)];
        auto* native=static_cast<ID3D12Device*>(device->getNativeObject(nvrhi::ObjectTypes::D3D12_Device).pointer);
        auto* producer=static_cast<ID3D12CommandQueue*>(device->getNativeQueue(nvrhi::ObjectTypes::D3D12_CommandQueue,nvrhi::CommandQueue::Graphics).pointer);
        if(!native||!producer||(queue&&queue.Get()!=producer))throw std::runtime_error("World output requires one D3D12 graphics queue");
        queue=producer;
        const auto luid=native->GetAdapterLuid();std::memcpy(&adapter,&luid,sizeof(adapter));
        const std::array<nvrhi::ITexture*,2> sources{color,depth};
        const std::array<nvrhi::Format,2> formats{nvrhi::Format::RGBA16_FLOAT,nvrhi::Format::R32_FLOAT};
        for(size_t i=0;i<sources.size();++i){
            if(!sources[i])throw std::logic_error("Missing final world output");
            const auto& desc=sources[i]->getDesc();
            if(desc.format!=formats[i]||desc.width!=frame.width||desc.height!=frame.height)
                throw std::logic_error("World color/depth format or extent mismatch");
        }
        if(!slot.fence){
            Microsoft::WRL::ComPtr<ID3D12Fence> fence;
            HANDLE handle=nullptr;
            Check(native->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&fence)),"Create world output fence failed");
            Check(native->CreateSharedHandle(fence.Get(),nullptr,GENERIC_ALL,nullptr,&handle),"Export world output fence failed");
            slot.fence=std::move(fence);slot.fenceHandle=handle;
        }
        if(slot.width!=frame.width||slot.height!=frame.height){
            std::array<nvrhi::TextureHandle,2> planes;
            std::array<uint64_t,2> allocation{};
            std::array<HANDLE,2> handles{};
            for(size_t i=0;i<planes.size();++i){
                auto desc=sources[i]->getDesc();desc.isUAV=false;desc.isShaderResource=true;
                desc.sharedResourceFlags=nvrhi::SharedResourceFlags::Shared;
                desc.initialState=nvrhi::ResourceStates::Common;desc.keepInitialState=true;
                desc.debugName=i==0?"Shared final world color":"Shared final world depth";
                planes[i]=device->createTexture(desc);
                if(!planes[i])throw std::runtime_error("Allocate shared world output failed");
                auto* resource=static_cast<ID3D12Resource*>(planes[i]->getNativeObject(nvrhi::ObjectTypes::D3D12_Resource).pointer);
                handles[i]=static_cast<HANDLE>(planes[i]->getNativeObject(nvrhi::ObjectTypes::SharedHandle).pointer);
                if(!resource||!handles[i])throw std::runtime_error("Export shared world output failed");
                auto nativeDesc=resource->GetDesc();
                allocation[i]=native->GetResourceAllocationInfo(0,1,&nativeDesc).SizeInBytes;
                if(!allocation[i]||allocation[i]==UINT64_MAX)throw std::runtime_error("Invalid shared world allocation");
            }
            slot.planes=std::move(planes);slot.allocation=allocation;slot.handles=handles;
            slot.width=frame.width;slot.height=frame.height;
            slot.generation=generations.fetch_add(1,std::memory_order_relaxed);
        }
        slot.published=slot.leased=slot.returned=slot.imported=false;
        for(size_t i=0;i<sources.size();++i){
            commands->copyTexture(slot.planes[i],nvrhi::TextureSlice(),sources[i],nvrhi::TextureSlice());
            commands->setTextureState(slot.planes[i],nvrhi::AllSubresources,nvrhi::ResourceStates::Common);
        }
        commands->commitBarriers();
        slot.sequence=frame.sequence;slot.revision=frame.revision;slot.resources=frame.resourceGeneration;
        recording=index;
    }
    void CancelRecording(){std::lock_guard lock(mutex);recording=-1;}
    void SignalSubmitted(){
        std::lock_guard lock(mutex);
        if(recording<0)throw std::logic_error("No final world frame to signal");
        auto& slot=slots[size_t(recording)];
        const auto ready=slot.ready?slot.ready+2:1;
        Check(queue->Signal(slot.fence.Get(),ready),"Signal shared world output failed");
        slot.ready=ready;slot.published=true;recording=-1;
    }
    std::vector<jlong> Acquire(uint64_t sequence,uint64_t revision,uint64_t resources){
        std::lock_guard lock(mutex);RtrRequireHealthy();
        for(size_t i=0;i<slots.size();++i){
            auto& s=slots[i];
            if(!s.published||s.leased||s.sequence!=sequence||s.revision!=revision||s.resources!=resources)continue;
            std::vector<jlong> packet{1,jlong(i),jlong(s.generation),jlong(sequence),jlong(revision),jlong(resources),
                jlong(adapter),s.width,s.height,jlong(reinterpret_cast<uintptr_t>(s.fenceHandle)),jlong(s.ready),jlong(s.ready+1),
                jlong(s.allocation[0]),jlong(reinterpret_cast<uintptr_t>(s.handles[0])),
                jlong(s.allocation[1]),jlong(reinterpret_cast<uintptr_t>(s.handles[1]))};
            s.leased=true;return packet;
        }
        return {};
    }
    void Release(int index,uint64_t generation,uint64_t sequence,bool imported){
        std::lock_guard lock(mutex);
        if(index<0||size_t(index)>=slots.size())throw std::invalid_argument("Invalid shared world slot");
        auto& s=slots[size_t(index)];
        if(!s.published||!s.leased||s.returned||s.generation!=generation||s.sequence!=sequence)
            throw std::invalid_argument("World retirement does not match its lease");
        s.imported=imported;s.returned=true;
    }
    void RequireRetired(){
        std::lock_guard lock(mutex);
        for(const auto& s:slots)if(s.leased&&(!s.returned||(s.imported&&RtrCompletedFence(s.fence.Get())<s.ready+1)))
            throw std::runtime_error("Return the final world lease and finish its consumer before native shutdown");
    }
};
