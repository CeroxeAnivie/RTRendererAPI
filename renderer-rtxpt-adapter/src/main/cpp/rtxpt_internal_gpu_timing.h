#pragma once
#include <nvrhi/nvrhi.h>
#include "rtxpt_async_output.h"
#include <array>
#include <memory>
#include <cstdlib>
#include <fstream>
#include <string>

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
    static constexpr unsigned NeighborhoodBytes=2048*(1024+256)+65536;
    static constexpr unsigned FocusBytes=16384,FocusOffset=AuditBytes+NeighborhoodBytes-FocusBytes;
    static constexpr unsigned PressureBytes=2*1024*8;
    unsigned pressureOffset=0;
    std::ofstream patches,focus,pressure;
    uint32_t width=0,height=0;
    unsigned bufferBytes=Bytes;
    struct Frame {nvrhi::BufferHandle staging;nvrhi::TimerQueryHandle done;uint64_t sequence=0,revision=0;bool pending=false;unsigned extra=0;};
    std::array<Frame,8> frames;
    nvrhi::BufferHandle counters;
    nvrhi::DeviceHandle device;
    std::unique_ptr<RtrAsyncOutput> output;
    std::unique_ptr<RtrAsyncOutput> audit;
    void ExportAudit(const Frame& f,const uint64_t* data){
        // Fixed-sized, numbered chunks. Reconstruction fails closed on a lost
        // chunk, incomplete frame, counter mismatch or missing producer bank.
        const auto* raw=reinterpret_cast<const unsigned char*>(data);
        // Versioned fixed-length extension: unlike the rotating neighborhoods,
        // both per-pass banks are present on *every* instrumented audit frame.
        if(focus.is_open()){
            const uint64_t header[]={0x31444f4d53554346ull,f.sequence,f.revision,width,height,FocusBytes};
            focus.write(reinterpret_cast<const char*>(header),sizeof(header));
            focus.write(reinterpret_cast<const char*>(raw+FocusOffset),FocusBytes);
            if(!focus)throw std::runtime_error("World focus export failed");
            const unsigned size=PressureBytes+(f.extra>NeighborhoodBytes?4*width*height:0);
            const uint64_t record[]={0x3152535345525057ull,f.sequence,f.revision,width,height,size};
            pressure.write(reinterpret_cast<const char*>(record),sizeof(record));
            pressure.write(reinterpret_cast<const char*>(raw+pressureOffset),size);
            if(!pressure)throw std::runtime_error("World pressure export failed");
        }
        if(f.extra){
            const uint64_t header[]={0x3352545241554449ull,f.sequence,f.revision,width,height,f.extra};
            patches.write(reinterpret_cast<const char*>(header),sizeof(header));
            patches.write(reinterpret_cast<const char*>(raw+AuditBytes),f.extra);
            patches.flush();
            if(!patches)throw std::runtime_error("World neighborhood export failed");
        }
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
    nvrhi::IBuffer* AuditBuffer()const{return audit?counters.Get():nullptr;}
    void CheckExtent(uint32_t w,uint32_t h)const{
        if(audit&&(w!=width||h!=height))throw std::runtime_error("Audit view changed; start a separate capture");
    }
    void Init(nvrhi::IDevice* d,const char* path=nullptr,const char* auditPath=nullptr,uint32_t w=0,uint32_t h=0){
        if(output)return;
        if(auditPath&&*auditPath){
            if(!w||!h||uint64_t(w)*h>16777216)throw std::runtime_error("Unsupported diagnostic image size");
            width=w;height=h;pressureOffset=AuditBytes+NeighborhoodBytes+((w*h*4+7u)&~7u);
            bufferBytes=pressureOffset+PressureBytes+w*h*4;
            patches.open(std::string(auditPath)+".tiles",std::ios::binary|std::ios::trunc);
            if(!patches)throw std::runtime_error("Cannot open world neighborhood export");
            if(std::getenv("RTR_WORLD_CLOCK_PROFILE")){
                focus.open(std::string(auditPath)+".focus",std::ios::binary|std::ios::trunc);
                pressure.open(std::string(auditPath)+".pressure",std::ios::binary|std::ios::trunc);
                if(!focus||!pressure)throw std::runtime_error("Cannot open world diagnostic exports");
            }
            audit=std::make_unique<RtrAsyncOutput>(auditPath);
            audit->Write("# world_audit_v3 little_endian bank=4096 rows=96 stride=1024 sidecarExtra=256\nsequence,revision,offset,raw\n");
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
        for(auto& f:frames)if(!f.pending){current=&f;f.sequence=sequence;f.revision=revision;
            // All sampled frames carry the original counters and witnesses.
            // Every eighth adds neighborhoods; every 64th a dense route map.
            f.extra=!audit?0:(seen-1)%256==0?NeighborhoodBytes+width*height*4:(seen-1)%32==0?NeighborhoodBytes:0;
            list->clearBufferUInt(counters,0);return true;}
        ++skipped;return false;
    }
    nvrhi::BindingSetDesc Bindings(nvrhi::BindingSetDesc desc,nvrhi::IBuffer* shared=nullptr)const{
        for(auto& item:desc.bindings)if(item.slot==4&&item.type==nvrhi::ResourceType::RawBuffer_UAV)
            item=nvrhi::BindingSetItem::RawBuffer_UAV(4,shared?shared:counters.Get());
        desc.bindings.push_back(nvrhi::BindingSetItem::TypedBuffer_UAV(ExtensionSlot,nullptr));return desc;
    }
    void End(nvrhi::ICommandList* list,nvrhi::IBuffer* shared=nullptr){
        if(!current)return;
        auto& f=*current;list->beginTimerQuery(f.done);list->copyBuffer(f.staging,0,shared?shared:counters.Get(),0,audit?AuditBytes+f.extra:bufferBytes);
        if(focus.is_open()&&!f.extra)list->copyBuffer(f.staging,FocusOffset,counters.Get(),FocusOffset,FocusBytes);
        if(pressure.is_open())list->copyBuffer(f.staging,pressureOffset,counters.Get(),pressureOffset,
            PressureBytes+(f.extra>NeighborhoodBytes?4*width*height:0));
        list->endTimerQuery(f.done);
        f.pending=true;current=nullptr;
    }
};
