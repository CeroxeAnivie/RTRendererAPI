#pragma once
#include <nvrhi/d3d12.h>
#include <wrl/client.h>
#include <mutex>
#include "rtxpt_fence.h"
#include "rtxpt_gpu_profile.h"

// Lighting packets share one fence pair across all published signal planes.
// Signal indices and wire formats are append-only; see Java NativeLightingPlan and LightingFrameLease.
inline constexpr size_t RtrLightingSignalCount=10;
enum class RtrLightingWireFormat : int { Invalid=0,Float16=1,Uint32=2,Float32=3,Unorm8=4 };

inline RtrLightingWireFormat RtrLightingPlaneFormat(nvrhi::Format format){
    switch(format){
        case nvrhi::Format::RGBA16_FLOAT:return RtrLightingWireFormat::Float16;
        case nvrhi::Format::RGBA32_UINT:return RtrLightingWireFormat::Uint32;
        case nvrhi::Format::RGBA32_FLOAT:return RtrLightingWireFormat::Float32;
        case nvrhi::Format::RGBA8_UNORM:return RtrLightingWireFormat::Unorm8;
        default:return RtrLightingWireFormat::Invalid;
    }
}

inline RtrLightingWireFormat RtrExpectedLightingPlaneFormat(unsigned signal,uint32_t encoding){
    switch(signal){
        case 0: case 1:return encoding==0?RtrLightingWireFormat::Float16:RtrLightingWireFormat::Unorm8;
        case 2: case 6: case 7: case 9:return RtrLightingWireFormat::Float32;
        case 3:return RtrLightingWireFormat::Uint32;
        case 4: case 5: case 8:return RtrLightingWireFormat::Float16;
        default:return RtrLightingWireFormat::Invalid;
    }
}

class RtrSignalFrameRing {
    struct FrameMetadata {
        uint64_t sequence=0,revision=0,attributes=0;
        int64_t time=0,delta=0;
        uint32_t maximumGiBits=0x3f800000;
        bool materialIndependentDiffuse=false;
    };
    struct Slot : FrameMetadata {
        std::array<nvrhi::TextureHandle,RtrLightingSignalCount> textures;
        std::array<uint64_t,RtrLightingSignalCount> allocation{};
        std::array<jlong,RtrLightingSignalCount> handles{};
        std::array<int,RtrLightingSignalCount> formats{};
        Microsoft::WRL::ComPtr<ID3D12Fence> fence;
        HANDLE fenceHandle=nullptr;
        uint64_t generation=0,completion=0;
        uint32_t encoding=0;
        uint32_t width=0,height=0,mask=0;
        bool published=false,leased=false,returned=false,consumerImported=false;
        ~Slot(){if(fenceHandle)CloseHandle(fenceHandle);}
    };
    std::array<Slot,3> slots;
    mutable std::mutex mutex;
    nvrhi::CommandListHandle copy;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> producerQueue;
    nvrhi::CommandQueue recordingQueue=nvrhi::CommandQueue::Graphics;
    RtrReadyTiming::Token readyTiming;
    uint64_t adapter=0;
    inline static std::atomic<uint64_t> identities{1};
    int latest=-1,recording=-1,reserved=-1;
    static void Check(HRESULT hr,const char* operation){if(FAILED(hr)){RtrLatchDeviceFailure(hr);RtrProtocolTrace::Record(4,0,0,0,0,0,0,0,0,0,0,uint32_t(hr));throw std::runtime_error(std::string(operation)+" failed: "+std::to_string(uint32_t(hr)));}}
    bool Available(const Slot& slot){
        if(reserved>=0 && &slot==&slots[reserved])return false;
        if(!slot.published)return true;
        const auto completed=RtrCompletedFence(slot.fence.Get());
        RtrProtocolTrace::Record(1,adapter,0,uint64_t(&slot-slots.data()),slot.generation,slot.sequence,slot.revision,slot.completion-1,slot.completion,completed,
            1|(slot.leased?2:0)|(slot.returned?4:0)|(slot.consumerImported?8:0));
        if(!slot.leased&&completed>=slot.completion-1)return true;
        // An unimported returned lease has no external GPU reader. Release
        // already enqueued its completion on this producer graphics queue, so
        // the next copy is ordered after it without waiting for a CPU poll.
        return slot.returned&&(!slot.consumerImported||completed>=slot.completion);
    }
    void RequireRetiredLocked(){for(auto& slot:slots)if(!Available(slot))throw std::runtime_error("Return native signal leases and complete consumer GPU work before closing");}
public:
    // Reserve only an existing exact layout. The consumer may queue a GPU wait
    // for this frame; it must check submission success before presenting it.
    std::vector<jlong> Reserve(uint64_t sequence,uint64_t revision,uint64_t attributes,int64_t time,int64_t delta,
        uint32_t width,uint32_t height,uint32_t mask,uint32_t encoding,float maximumGi,bool separateDiffuse,bool orderedConsumer){
        std::lock_guard lock(mutex);RtrRequireHealthy();
        if(reserved>=0||recording>=0)throw std::logic_error("Another output reservation is active");
        if(!producerQueue)return {};
        for(int i=0;i<int(slots.size());++i){
            auto& s=slots[i];
            if(!s.fence||s.width!=width||s.height!=height||s.mask!=mask||s.encoding!=encoding||!Available(s))continue;
            FrameMetadata next{sequence,revision,attributes,time,delta};
            std::memcpy(&next.maximumGiBits,&maximumGi,sizeof(maximumGi));next.materialIndependentDiffuse=separateDiffuse;
            // Describe may allocate. Keep the previous packet acquirable until the new one exists.
            auto packet=Describe(i,s.completion+2,next);
            // Only wait on an actual imported read whose completion signal the host has already
            // submitted. Held/unimported leases must not introduce a cross-queue dependency.
            if(orderedConsumer&&latest>=0){
                const auto& previous=slots[latest];
                if(previous.returned&&previous.consumerImported&&RtrCompletedFence(previous.fence.Get())<previous.completion)
                    Check(producerQueue->Wait(previous.fence.Get(),previous.completion),"Schedule lighting after consumer read");
            }
            static_cast<FrameMetadata&>(s)=next;
            if(latest==i)latest=-1;
            s.completion+=2;s.published=s.leased=true;s.returned=s.consumerImported=false;reserved=i;
            return packet;
        }
        return {};
    }
    void AbortReservation(uint64_t sequence){
        std::lock_guard lock(mutex);
        if(reserved<0)return;
        auto& s=slots[reserved];
        if(s.sequence!=sequence)throw std::logic_error("Wrong frame for output reservation cancellation");
        // Never leave an external queue waiting on a failed producer. Contents
        // of a cancelled packet must be discarded; retain its storage until the
        // consumer's own completion is observed. Queue-order any partial writes.
        Check(producerQueue->Signal(s.fence.Get(),s.completion-1),"Cancel reserved lighting readiness");
        if(s.returned&&!s.consumerImported)Check(producerQueue->Signal(s.fence.Get(),s.completion),"Cancel abandoned lighting slot");
        if(recording==reserved)recording=-1;
        reserved=-1;
    }
    bool CanPublish(){std::lock_guard lock(mutex);RtrRequireHealthy();for(size_t i=0;i<slots.size();++i)if(int(i)!=recording&&Available(slots[i]))return true;return false;}
    bool Outstanding() const {std::lock_guard lock(mutex);for(auto& slot:slots)if(slot.published)return true;return false;}
    bool ConsumersRetired(){std::lock_guard lock(mutex);if(reserved>=0)return false;for(auto& slot:slots)if(slot.leased&&(!slot.returned||(slot.consumerImported&&RtrCompletedFence(slot.fence.Get())<slot.completion)))return false;return true;}
    void Record(nvrhi::IDevice* device,nvrhi::ICommandList* commands,
        const std::array<nvrhi::TextureHandle,RtrLightingSignalCount>& sources,uint64_t sequence,uint64_t revision,uint64_t attributes,int64_t time,int64_t delta,uint32_t encoding,float maximumGi,bool materialIndependentDiffuse){
        std::lock_guard lock(mutex);
        RtrRequireHealthy();
        if(recording>=0)throw std::logic_error("A shared signal recording is already pending");
        int index=reserved;if(index<0)for(int i=0;i<3;i++)if(Available(slots[i])){index=i;break;}
        if(index<0)throw std::runtime_error("All native signal slots are awaiting consumer completion");
        auto& slot=slots[index];uint32_t mask=0,width=0,height=0;
        for(unsigned i=0;i<RtrLightingSignalCount;i++)if(sources[i]){mask|=1u<<i;width=sources[i]->getDesc().width;height=sources[i]->getDesc().height;}
        if(mask==0)throw std::logic_error("Cannot publish an empty signal packet");
        auto* native=static_cast<ID3D12Device*>(device->getNativeObject(nvrhi::ObjectTypes::D3D12_Device).pointer);
        bool formatsChanged=false;
        for(unsigned i=0;i<RtrLightingSignalCount;i++)if(sources[i]){
            if(sources[i]->getDesc().width!=width||sources[i]->getDesc().height!=height)throw std::invalid_argument("All output planes must have one atomic packet extent");
            if(encoding>2||RtrLightingPlaneFormat(sources[i]->getDesc().format)!=RtrExpectedLightingPlaneFormat(i,encoding))
                throw std::invalid_argument("Source texture does not match its lighting signal ABI");
            if(slot.textures[i]&&slot.textures[i]->getDesc().format!=sources[i]->getDesc().format)formatsChanged=true;
        }
        const bool differentLayout=slot.width!=width||slot.height!=height||slot.mask!=mask||formatsChanged;
        if(reserved>=0&&(differentLayout||sequence!=slot.sequence||revision!=slot.revision||attributes!=slot.attributes||
            time!=slot.time||delta!=slot.delta||encoding!=slot.encoding||materialIndependentDiffuse!=slot.materialIndependentDiffuse||
            std::memcmp(&maximumGi,&slot.maximumGiBits,sizeof(maximumGi))!=0))throw std::logic_error("Reserved lighting output differs from submitted frame");
        if(differentLayout){
            std::array<nvrhi::TextureHandle,RtrLightingSignalCount> prepared{};std::array<uint64_t,RtrLightingSignalCount> sizes{};
            std::array<jlong,RtrLightingSignalCount> handles{};std::array<int,RtrLightingSignalCount> formats{};
            for(unsigned i=0;i<RtrLightingSignalCount;i++)if(sources[i]){
                auto desc=sources[i]->getDesc();desc.isUAV=false;desc.isShaderResource=true;
                // Toggling a signal in an available slot must not reallocate unrelated planes.
                if(slot.width==width&&slot.height==height&&slot.textures[i]&&slot.textures[i]->getDesc().format==desc.format){
                    prepared[i]=slot.textures[i];sizes[i]=slot.allocation[i];handles[i]=slot.handles[i];formats[i]=slot.formats[i];
                    continue;
                }
                desc.sharedResourceFlags=nvrhi::SharedResourceFlags::Shared;desc.initialState=nvrhi::ResourceStates::Common;desc.keepInitialState=true;
                desc.debugName="Shared HDR lighting signal";prepared[i]=device->createTexture(desc);
                if(!prepared[i])throw std::runtime_error("Could not allocate shared HDR signal");
                auto* resource=static_cast<ID3D12Resource*>(prepared[i]->getNativeObject(nvrhi::ObjectTypes::D3D12_Resource).pointer);
                auto allocation=resource->GetDesc();sizes[i]=native->GetResourceAllocationInfo(0,1,&allocation).SizeInBytes;
                // Export immutable descriptors on the native owner. Acquiring a
                // packet later only copies bridge state, never queries NVRHI.
                auto handle=prepared[i]->getNativeObject(nvrhi::ObjectTypes::SharedHandle).pointer;
                if(!handle)throw std::runtime_error("Shared signal resource has no Win32 handle");
                handles[i]=jlong(reinterpret_cast<uintptr_t>(handle));
                formats[i]=int(RtrLightingPlaneFormat(desc.format));
            }
            // This slot has no in-flight consumer; the previous producer copy is
            // ordered before its completion fence. Other slots remain untouched.
            slot.textures=std::move(prepared);slot.allocation=sizes;slot.width=width;slot.height=height;slot.mask=mask;
            slot.handles=handles;slot.formats=formats;
            slot.generation=identities.fetch_add(1);auto luid=native->GetAdapterLuid();std::memcpy(&adapter,&luid,8);
        }
        if(!slot.fence){
            Check(native->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&slot.fence)),"Create signal packet fence");
            Check(native->CreateSharedHandle(slot.fence.Get(),nullptr,GENERIC_ALL,nullptr,&slot.fenceHandle),"Export signal packet fence");
        }
        const auto copyScope=RtrGpuProfile::Begin(commands,"SharedSignalCopy",-1);
        static constexpr const char* planeNames[]={"ShareDirectGain","ShareIndirectDiffuse","ShareNormalDistance",
            "ShareReceiverIdentity","ShareDirectionalSpecular","ShareSunPenumbra","ShareDielectricRadiance",
            "ShareDielectricRefinement","ShareDirectContours","ShareDirectRefinement"};
        static_assert(sizeof(planeNames)/sizeof(*planeNames)==RtrLightingSignalCount);
        for(unsigned i=0;i<RtrLightingSignalCount;i++)if(sources[i]){
            RtrGpuProfile::Stage timing(commands,copyScope,planeNames[i],slot.allocation[i],slot.generation);
            commands->copyTexture(slot.textures[i],nvrhi::TextureSlice(),sources[i],nvrhi::TextureSlice());
            commands->setTextureState(slot.textures[i],nvrhi::AllSubresources,nvrhi::ResourceStates::Common);
        }
        {
            RtrGpuProfile::Stage timing(commands,copyScope,"SharedSignalExportBarriers");
            commands->commitBarriers();
        }
        RtrGpuProfile::End(commands,copyScope);
        slot.sequence=sequence;slot.revision=revision;slot.attributes=attributes;slot.time=time;slot.delta=delta;
        slot.encoding=encoding;std::memcpy(&slot.maximumGiBits,&maximumGi,sizeof(maximumGi));
        slot.materialIndependentDiffuse=materialIndependentDiffuse;
        // Until SignalSubmitted, Acquire must not return this generation. The
        // old slot was unleased or its consumer already signalled completion.
        if(reserved<0)slot.published=slot.returned=slot.leased=slot.consumerImported=false;
        if(latest==index)latest=-1;
        recording=index;
        recordingQueue=commands->getDesc().queueType;
        readyTiming=RtrGpuProfile::RecordReady(device,commands,
            {1ull,adapter,uint64_t(index),slot.generation,sequence,revision,
                reserved<0?slot.completion+1:slot.completion-1},slot.fence.Get());
    }
    void SignalSubmitted(nvrhi::IDevice* device){
        std::lock_guard lock(mutex);
        if(recording<0)throw std::logic_error("No shared signal recording to publish");
        auto& slot=slots[recording];
        auto* queue=static_cast<ID3D12CommandQueue*>(device->getNativeQueue(nvrhi::ObjectTypes::D3D12_CommandQueue,recordingQueue).pointer);
        if(!queue)throw std::logic_error("Shared signal producer queue is unavailable");
        if(producerQueue&&producerQueue.Get()!=queue)throw std::logic_error("Shared signal producer queue changed");
        if(!producerQueue)producerQueue=queue;
        const auto completion=reserved<0?slot.completion+2:slot.completion;
        Check(RtrGpuProfile::SignalReady(readyTiming,queue,slot.fence.Get(),completion-1),"Publish signal packet readiness");
        if(reserved>=0&&slot.returned&&!slot.consumerImported)Check(queue->Signal(slot.fence.Get(),completion),"Return abandoned lighting reservation");
        slot.completion=completion;slot.published=true;latest=recording;recording=reserved=-1;
        RtrProtocolTrace::Record(2,adapter,0,latest,slot.generation,slot.sequence,slot.revision,completion-1,completion,0,1);
    }
    void Publish(nvrhi::IDevice* device,const std::array<nvrhi::TextureHandle,RtrLightingSignalCount>& sources,uint64_t sequence,uint64_t revision,
        uint64_t attributes,int64_t time,int64_t delta,uint32_t encoding,float maximumGi,bool materialIndependentDiffuse){
        if(!copy)copy=device->createCommandList();
        if(!copy)throw std::runtime_error("Could not allocate shared signal command list");
        copy->open();Record(device,copy,sources,sequence,revision,attributes,time,delta,encoding,maximumGi,materialIndependentDiffuse);
        copy->close();const auto submitted=device->executeCommandList(copy);
        // The complete renderer can launch its next compute prefix against
        // these source planes. Its graphics submit did not include this copy.
        device->queueWaitForCommandList(nvrhi::CommandQueue::Compute,nvrhi::CommandQueue::Graphics,submitted);
        SignalSubmitted(device);
    }
    // [abi,slot,generation,sequence,revision,LUID,width,height,mask,fence,ready,done,
    //  attributes,time,delta,count,{signal,format(1=RGBA16F/2=RGBA32UI/3=RGBA32F/4=RGBA8),allocation,resource}...]
private:
    std::vector<jlong> Describe(int index,uint64_t completion,const FrameMetadata& frame)const{
        const auto& slot=slots[index];
        std::vector<jlong> result={1,index,jlong(slot.generation),jlong(frame.sequence),jlong(frame.revision),jlong(adapter),slot.width,slot.height,slot.mask,
            jlong(reinterpret_cast<uintptr_t>(slot.fenceHandle)),jlong(completion-1),jlong(completion),jlong(frame.attributes),frame.time,frame.delta,0};
        for(unsigned i=0;i<RtrLightingSignalCount;i++)if(slot.textures[i]){
            result.insert(result.end(),{jlong(i),slot.formats[i],jlong(slot.allocation[i]),slot.handles[i]});++result[15];
        }
        result[0]=frame.materialIndependentDiffuse?3:2;
        result.push_back(slot.encoding);result.push_back(frame.maximumGiBits);
        if(frame.materialIndependentDiffuse)result.push_back(1);
        return result;
    }
public:
    std::vector<jlong> Acquire(){
        std::lock_guard lock(mutex);RtrRequireHealthy();
        if(latest<0||!slots[latest].published||slots[latest].leased)return {};
        auto& slot=slots[latest];auto result=Describe(latest,slot.completion,slot);
        slot.leased=true;RtrProtocolTrace::Record(5,adapter,0,latest,slot.generation,slot.sequence,slot.revision,slot.completion-1,slot.completion,0,3);return result;
    }
    void Release(nvrhi::IDevice*,int index,uint64_t generation,uint64_t sequence,bool imported){
        std::lock_guard lock(mutex);
        if(index<0||index>=3)throw std::invalid_argument("Invalid signal slot");auto& slot=slots[index];
        if(!slot.published||!slot.leased||slot.returned||slot.generation!=generation||slot.sequence!=sequence)
            throw std::invalid_argument("Signal lease identity does not match the active packet");
        if(!imported&&reserved!=index)Check(producerQueue->Signal(slot.fence.Get(),slot.completion),"Abandon unimported signal lease");
        slot.returned=true;slot.consumerImported=imported;
        RtrProtocolTrace::Record(3,adapter,0,index,slot.generation,sequence,slot.revision,slot.completion-1,slot.completion,0,1|2|4|(imported?8:0));
    }
    void RequireRetired(){std::lock_guard lock(mutex);RequireRetiredLocked();}
    void Clear(bool deviceRemoved=false){std::lock_guard lock(mutex);if(!deviceRemoved)RequireRetiredLocked();for(auto& slot:slots){slot.textures={};slot.published=slot.leased=slot.returned=false;slot.width=slot.height=slot.mask=0;slot.completion=0;slot.fence.Reset();if(slot.fenceHandle)CloseHandle(slot.fenceHandle);slot.fenceHandle=nullptr;}copy=nullptr;producerQueue.Reset();latest=recording=reserved=-1;}
};

using RtrSignalFrames=RtrSignalFrameRing;
