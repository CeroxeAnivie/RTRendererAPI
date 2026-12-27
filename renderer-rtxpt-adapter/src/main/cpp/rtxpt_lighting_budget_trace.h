#pragma once
#include "RtrLightingBudget.h"
#include "rtxpt_async_output.h"
#include <nvrhi/nvrhi.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>

// This reader is never allocated unless expressly requested. Copy only the
// dispatch decision, terminal histogram and three producer counts, never
// the atlas, job list, per-pixel owners or shared frame contents.
class RtrLightingBudgetTrace {
    static constexpr uint32_t Words=rtr::lightingBudget::ControlWords+rtr::lightingBudget::PriorityBins;
    struct Frame {
        nvrhi::BufferHandle staging;
        nvrhi::TimerQueryHandle fence;
        uint64_t sequence=0;
        uint32_t base=0,capacity=0,optional=0,sites=0,sun=0;
        bool pending=false,hasJobs=false,hasOwners=false;
    };
    std::array<Frame,4> frames;
    std::unique_ptr<RtrAsyncOutput> out;
    nvrhi::DeviceHandle device;
    uint32_t submitted=0,skipped=0;
    bool failed=false;
    static constexpr uint32_t MaxFrames=128;

    void Poll(){
        for(auto& f:frames)if(f.pending&&device->pollTimerQuery(f.fence)){
            const auto* raw=static_cast<const uint32_t*>(device->mapBuffer(f.staging,nvrhi::CpuAccessMode::Read));
            if(raw){
                const uint32_t empty[Words]={};const auto* p=f.hasJobs?raw:empty;
                uint32_t considered=0;
                for(uint32_t i=rtr::lightingBudget::ControlWords;i<Words;++i)considered+=p[i];
                const uint32_t mandatory=std::min(p[0],p[Words-1]+p[Words-2]);
                char row[448];
                auto n=std::snprintf(row,sizeof(row),"%llu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",
                        static_cast<unsigned long long>(f.sequence),f.base,f.capacity,f.optional,f.sites,considered,
                        p[0],p[1],p[2],p[3],(considered>p[0]?considered-p[0]:0),
                        p[0]*f.sites*rtr::lightingBudget::DirectSiteCost,mandatory,f.sun);
                for(uint32_t i=rtr::lightingBudget::ControlWords;i<Words&&n>0&&n<int(sizeof(row))-1;++i)
                    n+=std::snprintf(row+n,sizeof(row)-n,",%u",p[i]);
                if(n>0&&n<int(sizeof(row))-1){
                    if(f.hasOwners)std::snprintf(row+n,sizeof(row)-n,",%u,%u,%u\n",raw[Words],raw[Words+1],raw[Words+2]);
                    else std::snprintf(row+n,sizeof(row)-n,",,,\n");
                    out->Write(row);
                }
                device->unmapBuffer(f.staging);
            }else ++skipped;
            device->resetTimerQuery(f.fence);f.pending=false;
        }
    }
public:
    bool Enabled()const{
        static const char* path=std::getenv("RTR_RTXPT_LIGHTING_BUDGET_TRACE");
        return path&&*path&&!failed&&submitted<MaxFrames;
    }
    void DrainReady(){if(out)Poll();}
    ~RtrLightingBudgetTrace(){if(out){Poll();unsigned pending=0;for(const auto& f:frames)pending+=f.pending;
        char row[112];std::snprintf(row,sizeof(row),"# submitted=%u skipped=%u pending=%u\n",submitted,skipped,pending);out->Write(row);}}
    void Capture(nvrhi::IDevice* d,nvrhi::ICommandList* cmd,nvrhi::IBuffer* jobs,
            uint64_t sequence,uint32_t cells,uint32_t tiles,rtr::lightingBudget::DirectPlan plan,nvrhi::IBuffer* owners){
        static const char* path=std::getenv("RTR_RTXPT_LIGHTING_BUDGET_TRACE");
        if(!path||!*path||failed)return;
        if(!out){
            try{
                nvrhi::BufferDesc cpu;cpu.byteSize=(Words+3)*sizeof(uint32_t);cpu.cpuAccess=nvrhi::CpuAccessMode::Read;
                cpu.initialState=nvrhi::ResourceStates::CopyDest;cpu.debugName="Lighting budget diagnostic readback";
                for(auto& f:frames){f.staging=d->createBuffer(cpu);f.fence=d->createTimerQuery();
                    if(!f.staging||!f.fence)throw std::runtime_error("Cannot allocate lighting budget staging");}
                out=std::make_unique<RtrAsyncOutput>(path);device=d;
                out->Write("sequence,base_cells,capacity,optional_quota,sites_per_job,candidates,admitted,cutoff,cutoff_candidates,cutoff_admitted,base_only,weighted_site_upper_bound,coverage_admitted,optional_sun_probe_cap,bin1,bin2,bin3,bin4,bin5,bin6,bin7,bin8,bin9,bin10,bin11,bin12,bin13,bin14,bin15,bin16,raster_primary_skipped,primary_queried,rejected_owner\n");
            }catch(const std::exception& failure){failed=true;std::fprintf(stderr,"RTR_LIGHTING_BUDGET_TRACE: %s\n",failure.what());return;}
        }
        if(submitted>=MaxFrames)return;
        for(auto& f:frames)if(!f.pending){
            using namespace rtr::lightingBudget;
            f.sequence=sequence;f.base=cells;f.capacity=plan.capacity;f.optional=plan.optionalJobs;
            f.sites=plan.sitesPerJob;f.sun=plan.sunExtraProbes;
            cmd->beginTimerQuery(f.fence);
            f.hasJobs=jobs!=nullptr;f.hasOwners=owners!=nullptr;
            if(jobs){
                cmd->copyBuffer(f.staging,0,jobs,0,ControlWords*sizeof(uint32_t));
                cmd->copyBuffer(f.staging,ControlWords*sizeof(uint32_t),jobs,
                        (ControlWords+plan.capacity+PriorityBins*tiles)*sizeof(uint32_t),PriorityBins*sizeof(uint32_t));
            }
            if(owners)cmd->copyBuffer(f.staging,Words*sizeof(uint32_t),owners,0,3*sizeof(uint32_t));
            cmd->endTimerQuery(f.fence);f.pending=true;++submitted;return;
        }
        ++skipped;
    }
};
