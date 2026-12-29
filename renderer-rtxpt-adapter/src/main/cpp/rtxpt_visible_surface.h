#pragma once
#include <nvrhi/d3d12.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>
#include "rtxpt_fence.h"
#include "rtxpt_direct_regions.h"

// Adapter-only direct-pass input: top-left, actual RT grid, t0/space5 RGBA32F.
// R is positive distance along the unit primary ray; 0 rejects the hint.
// GBA is an optional raster plane normal. Shared owners may instead encode
// (-T, draw ordinal + 1, primitive, signed axis); t1 maps ordinals to current
// dense slots *after* scene publication. CPU hint streams have no owner rows.
class RtrVisibleSurface {
    struct Slot {
        nvrhi::TextureHandle texture;
        nvrhi::BindingSetHandle bindings;
        Microsoft::WRL::ComPtr<ID3D12Fence> fence;
        HANDLE handle=nullptr;
        uint64_t identity=0, value=0, sequence=0, viewport=0, bytes=0, adapter=0;
        bool reserved=false, published=false, quarantined=false;
        ~Slot(){if(handle)CloseHandle(handle);}
        void ReleaseAllocation() noexcept {
            if(handle)CloseHandle(handle);
            handle=nullptr;fence.Reset();bindings=nullptr;texture=nullptr;
            identity=0;value=0;viewport=0;
        }
    };
    std::array<Slot,3> slots;
    uint64_t viewportGeneration=0;
    inline static std::atomic<uint64_t> nextIdentity{1};
    nvrhi::BindingLayoutHandle surfaceLayout;
    nvrhi::BufferHandle ownerBuffer;
    std::vector<uint64_t> ownerIds;
    uint64_t ownerRevision=0;
    std::vector<std::array<uint32_t,2>> resolved;
    nvrhi::TextureHandle cpuTexture;
    nvrhi::BindingSetHandle cpuBindings;
    std::vector<float> cpuPixels;
    uint32_t cpuWidth=0,cpuHeight=0;
    uint64_t cpuFrame=0,cpuGeneration=0;
    bool cpuUploaded=false;
    Slot* active=nullptr;
    ID3D12CommandQueue* readQueue=nullptr;
    ID3D12CommandQueue* graphicsQueue=nullptr;
    const char* bindingStatus="not-attempted";
    unsigned traceAcquisition=0,tracePublication=0,traceRetirement=0;
    bool Trace(unsigned& budget,const char* phase,bool ok,const char* reason,uint64_t sequence,uint64_t viewport,
            uint64_t identity,uint64_t ready,uint32_t w=0,uint32_t h=0) noexcept {
        if(rtr::direct::TraceNext(budget,sequence))std::fprintf(stderr,
            "RTR_DIRECT_SURFACE frame=%llu phase=%s ok=%u reason=%s generation=%llu slot=%llu ready=%llu grid=%ux%u\n",
            (unsigned long long)sequence,phase,unsigned(ok),reason,(unsigned long long)viewport,
            (unsigned long long)identity,(unsigned long long)ready,w,h);
        return ok;
    }

    static ID3D12CommandQueue* Queue(nvrhi::IDevice* device,nvrhi::CommandQueue type){
        return static_cast<ID3D12CommandQueue*>(device->getNativeQueue(nvrhi::ObjectTypes::D3D12_CommandQueue,type).pointer);
    }
    static void Check(HRESULT result){if(FAILED(result)){RtrLatchDeviceFailure(result);throw std::runtime_error("Visible-surface shared fence operation failed");}}
    static bool Extent(nvrhi::ITexture* t,uint32_t w,uint32_t h){
        if(!t)return false;
        const auto& d=t->getDesc();
        return d.width==w&&d.height==h&&d.dimension==nvrhi::TextureDimension::Texture2D
            &&d.format==nvrhi::Format::RGBA32_FLOAT&&d.mipLevels==1&&d.sampleCount==1&&d.arraySize==1&&d.isShaderResource;
    }
    static nvrhi::TextureDesc Describe(uint32_t w,uint32_t h,bool shared){
        nvrhi::TextureDesc desc;
        desc.width=w;desc.height=h;desc.format=nvrhi::Format::RGBA32_FLOAT;
        desc.debugName="Visible raster receiver hint";desc.isShaderResource=true;
        desc.isUAV=shared;desc.initialState=nvrhi::ResourceStates::Common;desc.keepInitialState=true;
        if(shared)desc.sharedResourceFlags=nvrhi::SharedResourceFlags::Shared;
        return desc;
    }
    nvrhi::BindingSetHandle MakeBinding(nvrhi::IDevice* device,nvrhi::ITexture* texture){
        if(!ownerBuffer){
            nvrhi::BufferDesc b;b.byteSize=16384u*8;b.structStride=8;
            b.initialState=nvrhi::ResourceStates::ShaderResource;b.keepInitialState=true;
            b.debugName="Raster draw to native triangle owner";
            ownerBuffer=device->createBuffer(b);if(!ownerBuffer)return {};
        }
        nvrhi::BindingSetDesc s;s.bindings={nvrhi::BindingSetItem::Texture_SRV(0,texture),
                nvrhi::BindingSetItem::StructuredBuffer_SRV(1,ownerBuffer)};
        return device->createBindingSet(s,layout(device));
    }
public:
    nvrhi::IBindingLayout* layout(nvrhi::IDevice* device){
        if(!surfaceLayout){
            nvrhi::BindingLayoutDesc d;d.visibility=nvrhi::ShaderType::Compute;d.registerSpace=5;
            d.bindings={nvrhi::BindingLayoutItem::Texture_SRV(0),nvrhi::BindingLayoutItem::StructuredBuffer_SRV(1)};
            surfaceLayout=device->createBindingLayout(d);
            if(!surfaceLayout)throw std::runtime_error("Cannot allocate visible-surface binding layout");
        }
        return surfaceLayout;
    }
    // Called on the renderer owner. Never wait on the CPU for another slot.
    std::array<uint64_t,9> Acquire(nvrhi::IDevice* device,uint64_t sequence,uint64_t generation,uint32_t width,uint32_t height){
        const auto fail=[&](const char* why)->std::array<uint64_t,9>{
            Trace(traceAcquisition,"acquire",false,why,sequence,generation,0,0,width,height);return {};
        };
        // Bound optional exchange storage to three 64-MiB grids, even for a
        // caller using the maximum public framebuffer dimensions.
        if(uint64_t(width)*height*4*sizeof(float)>(64ull<<20))return fail("grid-budget");
        if(generation<viewportGeneration)return fail("stale-generation");
        viewportGeneration=generation;
        graphicsQueue=Queue(device,nvrhi::CommandQueue::Graphics);
        if(!graphicsQueue)return fail("no-graphics-queue");
        Slot* chosen=nullptr;
        for(auto& slot:slots){
            if(slot.reserved||slot.quarantined||(slot.fence&&RtrCompletedFence(slot.fence.Get())<slot.value))continue;
            if(slot.viewport!=generation)slot.ReleaseAllocation();
            if(!chosen)chosen=&slot;
            if(slot.viewport==generation&&Extent(slot.texture,width,height))chosen=&slot;
        }
        if(!chosen)return fail("no-idle-slot");
        auto& s=*chosen;
        if(s.viewport!=generation||!Extent(s.texture,width,height)){
            auto* native=static_cast<ID3D12Device*>(device->getNativeObject(nvrhi::ObjectTypes::D3D12_Device).pointer);
            if(!native)return fail("no-native-device");
            auto texture=device->createTexture(Describe(width,height,true));
            if(!Extent(texture,width,height))return fail("shared-texture-allocation");
            auto bindings=MakeBinding(device,texture);
            if(!bindings)return fail("shared-texture-binding");
            const auto luid=native->GetAdapterLuid();
            auto* resource=static_cast<ID3D12Resource*>(texture->getNativeObject(nvrhi::ObjectTypes::D3D12_Resource).pointer);
            if(!resource||!texture->getNativeObject(nvrhi::ObjectTypes::SharedHandle).pointer)return fail("shared-texture-export");
            auto descriptor=resource->GetDesc();auto bytes=native->GetResourceAllocationInfo(0,1,&descriptor).SizeInBytes;
            if(!bytes||bytes==UINT64_MAX)return fail("shared-texture-allocation-info");
            Microsoft::WRL::ComPtr<ID3D12Fence> fence;
            if(FAILED(native->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&fence))))return fail("shared-fence-allocation");
            HANDLE exported=nullptr;
            if(FAILED(native->CreateSharedHandle(fence.Get(),nullptr,GENERIC_ALL,nullptr,&exported)))return fail("shared-fence-export");
            if(s.handle)CloseHandle(s.handle);
            s.handle=exported;s.fence=std::move(fence);s.texture=std::move(texture);s.bindings=std::move(bindings);
            s.value=0;s.identity=nextIdentity.fetch_add(1,std::memory_order_relaxed);s.bytes=bytes;
            static_assert(sizeof(luid)==sizeof(s.adapter));std::memcpy(&s.adapter,&luid,sizeof(luid));
        }
        s.sequence=sequence;s.viewport=generation;s.reserved=true;s.published=false;s.value+=2;
        Trace(traceAcquisition,"acquire",true,"reserved",sequence,generation,s.identity,s.value-1,width,height);
        return {s.identity,s.adapter,reinterpret_cast<uintptr_t>(s.texture->getNativeObject(nvrhi::ObjectTypes::SharedHandle).pointer),
            s.bytes,reinterpret_cast<uintptr_t>(s.handle),s.value-1,width,height,generation};
    }
    bool Publish(uint64_t identity,uint64_t ready,uint64_t sequence,uint64_t generation,uint32_t width,uint32_t height,
            std::vector<uint64_t> owners={}){
        const auto trace=[&](bool ok,const char* why){return Trace(tracePublication,"publish",ok,why,sequence,generation,identity,ready,width,height);};
        if(active)return trace(false,"active-slot-exists");
        if(generation!=viewportGeneration)return trace(false,"stale-generation");
        for(auto& s:slots)if(s.identity==identity){
            if(!s.reserved||s.published)return trace(false,"slot-not-reserved");
            if(s.value-1!=ready)return trace(false,"ready-fence-mismatch");
            if(s.sequence!=sequence)return trace(false,"frame-mismatch");
            if(s.viewport!=generation)return trace(false,"generation-mismatch");
            if(!Extent(s.texture,width,height))return trace(false,"extent-mismatch");
            if(owners.size()>16383)return trace(false,"owner-count");
            if(ownerIds!=owners){ownerIds=std::move(owners);++ownerRevision;}
            s.published=true;active=&s;return trace(true,"attached");
        }
        return trace(false,"unknown-slot");
    }
    // Abandonment is safe only when the caller knows whether GL enqueued publication.
    void Abandon(uint64_t identity,uint64_t ready,bool signaled) noexcept {
        for(auto& s:slots)if(s.identity==identity&&s.reserved&&s.value-1==ready&&!s.published){
            const auto* error=signaled?RetireFailure(s,nullptr):nullptr;
            Trace(traceRetirement,"abandon",!error,error?error:signaled?"retired-signaled":"not-signaled",s.sequence,s.viewport,identity,ready);
            if(!signaled){s.value-=2;s.reserved=false;}
            return;
        }
        Trace(traceRetirement,"abandon",false,"reservation-not-found",0,0,identity,ready);
    }
    void Quarantine(uint64_t identity,uint64_t ready) noexcept {
        for(auto& s:slots)if(s.identity==identity&&s.reserved&&!s.published&&s.value-1==ready){
            // GL might have enqueued work, but may never signal. Do not recycle
            // the allocation or add a wait which can block the lighting queue.
            s.quarantined=true;s.reserved=false;
            Trace(traceRetirement,"abandon",true,"quarantined",s.sequence,s.viewport,identity,ready);
            return;
        }
    }
    void Upload(uint64_t sequence,uint64_t generation,uint32_t w,uint32_t h,std::vector<float> pixels){
        cpuPixels=std::move(pixels);cpuFrame=sequence;cpuGeneration=generation;
        cpuWidth=w;cpuHeight=h;cpuUploaded=false;
        Trace(tracePublication,"publish",true,"cpu-staged",sequence,generation,0,0,w,h);
    }
    bool available(uint64_t sequence,uint32_t w,uint32_t h) const {
        return (active&&active->sequence==sequence&&active->viewport==viewportGeneration&&Extent(active->texture,w,h))||
            (!cpuPixels.empty()&&cpuFrame==sequence&&w==cpuWidth&&h==cpuHeight);
    }
    uint64_t generation() const {return active?active->viewport:cpuPixels.empty()?0:cpuGeneration;}
    bool HasOwners()const{return active&&!ownerIds.empty();}
    uint64_t OwnerRevision()const{return HasOwners()?ownerRevision:0;}
    // Never treat an ordinal as a native row. A dense swap, mesh replacement or
    // missing draw can turn any row into a miss without affecting other rows.
    template<class Resolve> void BindOwners(nvrhi::ICommandList* command,bool trace,Resolve resolve){
        const auto count=HasOwners()?ownerIds.size():0u;
        resolved.resize(count+1);
        resolved[0]={uint32_t(count),uint32_t(trace)};
        for(size_t i=0;i<count;++i){
            auto& row=resolved[i+1];row={UINT32_MAX,0};
            if(ownerIds[i])resolve(ownerIds[i],row);
        }
        command->writeBuffer(ownerBuffer,resolved.data(),resolved.size()*sizeof(resolved[0]));
        command->setBufferState(ownerBuffer,nvrhi::ResourceStates::ShaderResource);
        command->commitBarriers();
    }
    const char* InputStatus(uint64_t sequence,uint32_t w,uint32_t h) const {
        if(active)return active->sequence!=sequence?"shared-frame-mismatch":active->viewport!=viewportGeneration?"shared-stale-generation":
            !Extent(active->texture,w,h)?"shared-extent-mismatch":"shared-ready";
        if(!cpuPixels.empty())return cpuFrame!=sequence?"cpu-frame-mismatch":cpuWidth!=w||cpuHeight!=h?"cpu-extent-mismatch":"cpu-staged";
        return "missing-input";
    }
    const char* BindingStatus() const {return bindingStatus;}
    nvrhi::IBindingSet* binding(nvrhi::IDevice* device,nvrhi::ICommandList* commands){
        if(active){
            auto* queue=Queue(device,commands->getDesc().queueType);
            if(!queue||(readQueue&&readQueue!=queue)){bindingStatus=!queue?"no-read-queue":"read-queue-mismatch";return nullptr;}
            if(!readQueue){
                const auto hr=queue->Wait(active->fence.Get(),active->value-1);
                if(FAILED(hr))Trace(tracePublication,"bind",false,"ready-wait-failed",active->sequence,active->viewport,active->identity,active->value-1);
                Check(hr);readQueue=queue;
            }
            bindingStatus=active->bindings?"bound-shared":"missing-shared-binding";
            return active->bindings;
        }
        if(cpuPixels.empty()){bindingStatus="missing-input";return nullptr;}
        if(!Extent(cpuTexture,cpuWidth,cpuHeight)){
            cpuTexture=device->createTexture(Describe(cpuWidth,cpuHeight,false));cpuBindings=nullptr;
        }
        if(!Extent(cpuTexture,cpuWidth,cpuHeight)){bindingStatus="cpu-texture-allocation";return nullptr;}
        if(!cpuBindings)cpuBindings=MakeBinding(device,cpuTexture);
        if(!cpuBindings){bindingStatus="cpu-texture-binding";return nullptr;}
        if(!cpuUploaded){commands->writeTexture(cpuTexture,0,0,cpuPixels.data(),size_t(cpuWidth)*4*sizeof(float));cpuUploaded=true;}
        bindingStatus="bound-cpu";return cpuBindings;
    }
    void Finish(uint64_t sequence,bool submitted) noexcept {
        if(active&&active->sequence==sequence){
            const auto* error=RetireFailure(*active,readQueue);
            Trace(traceRetirement,submitted?"finish":"revoke",!error,error?error:readQueue?"read-ordered":"unused-ordered",
                sequence,active->viewport,active->identity,active->value-1);
            // Only immutable API identities survive, never their dense GPU slots.
            active=nullptr;readQueue=nullptr;
        }
        if(cpuFrame==sequence){
            if(!cpuPixels.empty())Trace(traceRetirement,submitted?"finish":"revoke",true,cpuUploaded?"cpu-uploaded":"cpu-unused",sequence,cpuGeneration,0,0,cpuWidth,cpuHeight);
            cpuPixels.clear();cpuFrame=0;cpuUploaded=false;
        }
    }
    void invalidate() noexcept {
        if(active)Finish(active->sequence,false);
        if(!cpuPixels.empty())Finish(cpuFrame,false);
        cpuPixels.clear();cpuFrame=0;cpuUploaded=false;
    }
private:
    const char* RetireFailure(Slot& s,ID3D12CommandQueue* submittedQueue) noexcept {
        auto* queue=submittedQueue?submittedQueue:graphicsQueue;
        // When no direct dispatch used the import, still order retirement after GL.
        // A failed signal quarantines this slot; don't permit another write to it.
        if(!queue)return "no-retirement-queue";
        if(!submittedQueue){auto hr=queue->Wait(s.fence.Get(),s.value-1);if(FAILED(hr)){RtrLatchDeviceFailure(hr);return "retirement-wait-failed";}}
        auto hr=queue->Signal(s.fence.Get(),s.value);
        if(FAILED(hr)){RtrLatchDeviceFailure(hr);return "retirement-signal-failed";}
        s.reserved=false;s.published=false;
        return nullptr;
    }
};
