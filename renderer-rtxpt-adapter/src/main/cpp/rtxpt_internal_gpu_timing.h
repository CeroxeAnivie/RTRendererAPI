#pragma once
#include <nvrhi/nvrhi.h>
#include "rtxpt_async_output.h"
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
    static constexpr unsigned Prefix=48, Count=sizeof(stages)/sizeof(Stage), Bytes=Prefix+Count*2*16;
    static constexpr unsigned AuditBytes=12288+2*96*1024;
    unsigned bufferBytes=Bytes;
    struct Frame {nvrhi::BufferHandle staging;nvrhi::TimerQueryHandle done;uint64_t sequence=0,revision=0;bool pending=false;};
    std::array<Frame,8> frames;
    nvrhi::BufferHandle counters;
    nvrhi::DeviceHandle device;
    std::unique_ptr<RtrAsyncOutput> output;
    std::unique_ptr<RtrAsyncOutput> audit;
    void ExportAudit(const Frame& f,const uint64_t* data){
        // Fixed-sized, numbered chunks. Reconstruction fails closed on a lost
        // chunk, incomplete frame, counter mismatch or missing producer bank.
        const auto* raw=reinterpret_cast<const unsigned char*>(data);
        const char hex[]="0123456789abcdef";
        char line[512];
        for(unsigned offset=4096;offset<AuditBytes;offset+=192){
            int pos=std::snprintf(line,sizeof(line),"%llu,%llu,%u,",(unsigned long long)f.sequence,(unsigned long long)f.revision,offset);
            for(unsigned j=offset;j<offset+192&&j<AuditBytes;++j){line[pos++]=hex[raw[j]>>4];line[pos++]=hex[raw[j]&15];}
            line[pos++]='\n';line[pos]=0;audit->Write(line);
        }
    }
    uint64_t seen=0,skipped=0,complete=0;
    Frame* current=nullptr;
public:
    static constexpr uint32_t ExtensionSlot=127;
    static_assert(Bytes<=4032u);
    nvrhi::BindingLayoutHandle lightingLayout,edgeLayout;
    nvrhi::ComputePipelineHandle lighting,edge;
    static const char* Path(){return std::getenv("RTR_RTXPT_INTERNAL_GPU_PROFILE");}
    static bool Requested(){const char* path=Path();return path&&*path;}
    ~RtrInternalGpuTiming(){
        if(!output)return;
        Poll();unsigned pending=0;for(const auto& f:frames)pending+=f.pending;
        char line[200];std::snprintf(line,sizeof(line),"# complete=%llu skipped=%llu pending=%u outputDropped=%llu\n",
             (unsigned long long)complete,(unsigned long long)skipped,pending,(unsigned long long)output->dropped.load());output->Write(line);
        if(audit){std::snprintf(line,sizeof(line),"# complete=%llu skipped=%llu pending=%u dropped=%llu\n",
            (unsigned long long)complete,(unsigned long long)skipped,pending,(unsigned long long)audit->dropped.load());audit->Write(line);}
    }
    void Init(nvrhi::IDevice* d,const char* path=nullptr,const char* auditPath=nullptr){
        if(output)return;
        if(auditPath&&*auditPath){
            audit=std::make_unique<RtrAsyncOutput>(auditPath);bufferBytes=AuditBytes;
            audit->Write("# world_audit_v1 little_endian bank=4096 rows=96 stride=1024\nsequence,revision,offset,raw\n");
        }
        nvrhi::BufferDesc gpu;gpu.byteSize=bufferBytes;gpu.canHaveRawViews=gpu.canHaveUAVs=true;
        gpu.initialState=nvrhi::ResourceStates::UnorderedAccess;gpu.keepInitialState=true;gpu.debugName="Internal shader timing counters";
        counters=d->createBuffer(gpu);
        nvrhi::BufferDesc cpu;cpu.byteSize=bufferBytes;cpu.cpuAccess=nvrhi::CpuAccessMode::Read;
        cpu.initialState=nvrhi::ResourceStates::CopyDest;cpu.debugName="Internal shader timing readback";
        if(!counters)throw std::runtime_error("Cannot allocate internal timing counters");
        for(auto& f:frames){f.staging=d->createBuffer(cpu);f.done=d->createTimerQuery();
            if(!f.staging||!f.done)throw std::runtime_error("Cannot allocate internal timing staging");}
        device=d;output=std::make_unique<RtrAsyncOutput>(path?path:Path());
        output->Write("# tick_semantics=NVIDIA global timer low-word deltas; nested scopes overlap; sampled thread and tile latencies are not additive GPU wall time\n");
        output->Write("sequence,stage,parent,total_ticks,calls\n");
    }
    void Poll(){
        if(!output)return;
        for(auto& f:frames)if(f.pending&&device->pollTimerQuery(f.done)){
            const auto* data=static_cast<const uint64_t*>(device->mapBuffer(f.staging,nvrhi::CpuAccessMode::Read));
            if(!data)throw std::runtime_error("Cannot map internal timing staging");
            if(audit)ExportAudit(f,data);
            for(unsigned i=1;i<2*Count;++i){
                unsigned word=Prefix/8+2*i;auto count=data[word+1];if(!count)continue;
                const char* prefix=i>=Count?"Grid.":"";
                char line[256];std::snprintf(line,sizeof(line),"%llu,%s%s,%s%s,%llu,%llu\n",(unsigned long long)f.sequence,
                    prefix,stages[i%Count].name,prefix,stages[i%Count].parent,(unsigned long long)data[word],(unsigned long long)count);
                output->Write(line);
            }
            device->unmapBuffer(f.staging);device->resetTimerQuery(f.done);f.pending=false;++complete;
        }
    }
    bool Begin(nvrhi::ICommandList* list,uint64_t sequence,bool world=false,uint64_t revision=0){
        if(!output||(!world&&(!lighting||!edge)))return false;
        Poll();
        // The existing pass timestamp recorder remains stride=1. Use ordinary
        // shaders on the other three frames to limit instrumentation overhead.
        if(seen++%4!=0)return false;
        for(auto& f:frames)if(!f.pending){current=&f;f.sequence=sequence;f.revision=revision;list->clearBufferUInt(counters,0);return true;}
        ++skipped;return false;
    }
    nvrhi::BindingSetDesc Bindings(nvrhi::BindingSetDesc desc,nvrhi::IBuffer* shared=nullptr)const{
        for(auto& item:desc.bindings)if(item.slot==4&&item.type==nvrhi::ResourceType::RawBuffer_UAV)
            item=nvrhi::BindingSetItem::RawBuffer_UAV(4,shared?shared:counters.Get());
        desc.bindings.push_back(nvrhi::BindingSetItem::TypedBuffer_UAV(ExtensionSlot,nullptr));return desc;
    }
    void End(nvrhi::ICommandList* list,nvrhi::IBuffer* shared=nullptr){
        if(!current)return;
        auto& f=*current;list->beginTimerQuery(f.done);list->copyBuffer(f.staging,0,shared?shared:counters.Get(),0,bufferBytes);list->endTimerQuery(f.done);
        f.pending=true;current=nullptr;
    }
};
