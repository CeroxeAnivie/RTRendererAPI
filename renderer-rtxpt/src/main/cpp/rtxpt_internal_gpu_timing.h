#pragma once
#include <nvrhi/nvrhi.h>
#include "rtxpt_async_output.h"
#include "RtrReplayLayout.h"
#include <array>
#include <memory>
#include <cstdlib>

// The two diagnostic dispatches share one counter block. A timer query protects
// each small staging copy; a full ring skips a capture rather than stalling.
class RtrInternalGpuTiming {
    struct Stage {const char* name;const char* parent;};
    static constexpr Stage stages[]={{"Root",""},
#define RTR_STAGE(name,parent) {#name,#parent},
#include "RtrInternalGpuStages.h"
#undef RTR_STAGE
    };
    static constexpr unsigned Prefix=48, Bytes=Prefix+sizeof(stages)/sizeof(Stage)*16;
    struct Frame {nvrhi::BufferHandle staging;nvrhi::TimerQueryHandle done;uint64_t sequence=0;bool pending=false;};
    std::array<Frame,8> frames;
    nvrhi::BufferHandle counters;
    nvrhi::DeviceHandle device;
    std::unique_ptr<RtrAsyncOutput> output;
    uint64_t seen=0,skipped=0,complete=0;
    Frame* current=nullptr;
public:
    static constexpr uint32_t ExtensionSlot=127;
    static_assert(Bytes<=RTR_REPLAY_TOTALS);
    nvrhi::BindingLayoutHandle lightingLayout,edgeLayout;
    nvrhi::ComputePipelineHandle lighting,edge;
    static const char* Path(){return std::getenv("RTR_RTXPT_INTERNAL_GPU_PROFILE");}
    static bool Requested(){const char* path=Path();return path&&*path;}
    ~RtrInternalGpuTiming(){
        if(!output)return;
        Poll();unsigned pending=0;for(const auto& f:frames)pending+=f.pending;
        char line[200];std::snprintf(line,sizeof(line),"# complete=%llu skipped=%llu pending=%u outputDropped=%llu\n",
            (unsigned long long)complete,(unsigned long long)skipped,pending,(unsigned long long)output->dropped.load());output->Write(line);
    }
    void Init(nvrhi::IDevice* d){
        if(output)return;
        nvrhi::BufferDesc gpu;gpu.byteSize=Bytes;gpu.canHaveRawViews=gpu.canHaveUAVs=true;
        gpu.initialState=nvrhi::ResourceStates::UnorderedAccess;gpu.keepInitialState=true;gpu.debugName="Internal shader timing counters";
        counters=d->createBuffer(gpu);
        nvrhi::BufferDesc cpu;cpu.byteSize=Bytes;cpu.cpuAccess=nvrhi::CpuAccessMode::Read;
        cpu.initialState=nvrhi::ResourceStates::CopyDest;cpu.debugName="Internal shader timing readback";
        if(!counters)throw std::runtime_error("Cannot allocate internal timing counters");
        for(auto& f:frames){f.staging=d->createBuffer(cpu);f.done=d->createTimerQuery();
            if(!f.staging||!f.done)throw std::runtime_error("Cannot allocate internal timing staging");}
        device=d;output=std::make_unique<RtrAsyncOutput>(Path());
        output->Write("# tick_semantics=NVIDIA global timer low-word deltas; nested scopes overlap; sampled thread and tile latencies are not additive GPU wall time\n");
        output->Write("sequence,stage,parent,total_ticks,calls\n");
    }
    void Poll(){
        if(!output)return;
        for(auto& f:frames)if(f.pending&&device->pollTimerQuery(f.done)){
            const auto* data=static_cast<const uint64_t*>(device->mapBuffer(f.staging,nvrhi::CpuAccessMode::Read));
            if(!data)throw std::runtime_error("Cannot map internal timing staging");
            for(unsigned i=1;i<sizeof(stages)/sizeof(Stage);++i){
                unsigned word=Prefix/8+2*i;auto count=data[word+1];if(!count)continue;
                char line[256];std::snprintf(line,sizeof(line),"%llu,%s,%s,%llu,%llu\n",(unsigned long long)f.sequence,
                    stages[i].name,stages[i].parent,(unsigned long long)data[word],(unsigned long long)count);
                output->Write(line);
            }
            device->unmapBuffer(f.staging);device->resetTimerQuery(f.done);f.pending=false;++complete;
        }
    }
    bool Begin(nvrhi::ICommandList* list,uint64_t sequence){
        if(!output||!lighting||!edge)return false;
        Poll();
        // The existing pass timestamp recorder remains stride=1. Use ordinary
        // shaders on the other three frames to limit instrumentation overhead.
        if(seen++%4!=0)return false;
        for(auto& f:frames)if(!f.pending){current=&f;f.sequence=sequence;list->clearBufferUInt(counters,0);return true;}
        ++skipped;return false;
    }
    nvrhi::BindingSetDesc Bindings(nvrhi::BindingSetDesc desc,nvrhi::IBuffer* shared=nullptr)const{
        for(auto& item:desc.bindings)if(item.slot==4&&item.type==nvrhi::ResourceType::RawBuffer_UAV)
            item=nvrhi::BindingSetItem::RawBuffer_UAV(4,shared?shared:counters.Get());
        desc.bindings.push_back(nvrhi::BindingSetItem::TypedBuffer_UAV(ExtensionSlot,nullptr));return desc;
    }
    void End(nvrhi::ICommandList* list,nvrhi::IBuffer* shared=nullptr){
        if(!current)return;
        auto& f=*current;list->beginTimerQuery(f.done);list->copyBuffer(f.staging,0,shared?shared:counters.Get(),0,Bytes);list->endTimerQuery(f.done);
        f.pending=true;current=nullptr;
    }
};
