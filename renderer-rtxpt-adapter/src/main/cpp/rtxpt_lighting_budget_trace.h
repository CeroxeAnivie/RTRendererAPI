#pragma once
#include "RtrLightingBudget.h"
#include "rtxpt_async_output.h"
#include <nvrhi/nvrhi.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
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
        bool pending=false,hasJobs=false,hasOwners=false,hasFlux=false;
    };
    std::array<Frame,4> frames;
    std::unique_ptr<RtrAsyncOutput> out;
    nvrhi::DeviceHandle device;
    uint32_t submitted=0,skipped=0;
    bool failed=false,armed=false;
    uint64_t checkedSequence=~uint64_t(0);
    static constexpr uint32_t MaxFrames=128;

    void Poll(){
        for(auto& f:frames)if(f.pending&&device->pollTimerQuery(f.fence)){
            const auto* raw=static_cast<const uint32_t*>(device->mapBuffer(f.staging,nvrhi::CpuAccessMode::Read));
            if(raw){
                const uint32_t empty[Words]={};const auto* p=f.hasJobs?raw:empty;
                uint32_t considered=0;
                for(uint32_t i=rtr::lightingBudget::ControlWords;i<Words;++i)considered+=p[i];
                const uint32_t mandatory=std::min(p[0],p[Words-1]+p[Words-2]);
                char row[640];
                auto n=std::snprintf(row,sizeof(row),"%llu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",
                        static_cast<unsigned long long>(f.sequence),f.base,f.capacity,f.optional,f.sites,considered,
                        p[0],p[1],p[2],p[3],(considered>p[0]?considered-p[0]:0),
                        p[0]*f.sites*rtr::lightingBudget::DirectSiteCost,mandatory,f.sun);
                for(uint32_t i=rtr::lightingBudget::ControlWords;i<Words&&n>0&&n<int(sizeof(row))-1;++i)
                    n+=std::snprintf(row+n,sizeof(row)-n,",%u",p[i]);
                if(n>0&&n<int(sizeof(row))-1){
                    for(unsigned i=0;i<12&&n>0&&n<int(sizeof(row))-1;i++){
                        if(i<3?f.hasOwners:f.hasFlux)n+=std::snprintf(row+n,sizeof(row)-n,",%u",raw[Words+i]);
                        else row[n++]=',';
                    }
                    if(n>0&&n<int(sizeof(row))-1){row[n++]='\n';row[n]=0;out->Write(row);}else ++skipped;
                }
                device->unmapBuffer(f.staging);
            }else ++skipped;
            device->resetTimerQuery(f.fence);f.pending=false;
        }
    }
public:
    static bool FluxWork(){
        static const bool enabled=[] {const char* v=std::getenv("RTR_RTXPT_FLUX_WORK");return v&&std::strcmp(v,"1")==0;}();
        return enabled;
    }
    bool Enabled(uint64_t sequence){
        static const char* path=std::getenv("RTR_RTXPT_LIGHTING_BUDGET_TRACE");
        static const uint64_t first=[] {const char* v=std::getenv("RTR_RTXPT_BUDGET_FIRST_SEQUENCE");return v?std::strtoull(v,nullptr,10):0ull;}();
        if(!path||!*path||failed||submitted>=MaxFrames||sequence<first)return false;
        static const char* trigger=std::getenv("RTR_RTXPT_BUDGET_TRIGGER");
        if(!trigger||!*trigger)return true;
        // Check once per sequence, never change ownership counter admission
        // between BindOwners and Capture, even if the file appears mid-frame.
        if(!armed&&checkedSequence!=sequence){
            checkedSequence=sequence;
            std::error_code error;armed=std::filesystem::is_regular_file(trigger,error)&&!error;
        }
        return armed;
    }
    void DrainReady(){if(out)Poll();}
    ~RtrLightingBudgetTrace(){if(out){Poll();unsigned pending=0;for(const auto& f:frames)pending+=f.pending;
        char row[112];std::snprintf(row,sizeof(row),"# submitted=%u skipped=%u pending=%u\n",submitted,skipped,pending);out->Write(row);}}
    void Capture(nvrhi::IDevice* d,nvrhi::ICommandList* cmd,nvrhi::IBuffer* jobs,
            uint64_t sequence,uint32_t cells,uint32_t tiles,rtr::lightingBudget::DirectPlan plan,nvrhi::IBuffer* counters,bool owners,bool flux){
        static const char* path=std::getenv("RTR_RTXPT_LIGHTING_BUDGET_TRACE");
        if(!path||!*path||failed)return;
        if(!out){
            try{
                nvrhi::BufferDesc cpu;cpu.byteSize=(Words+12)*sizeof(uint32_t);cpu.cpuAccess=nvrhi::CpuAccessMode::Read;
                cpu.initialState=nvrhi::ResourceStates::CopyDest;cpu.debugName="Lighting budget diagnostic readback";
                for(auto& f:frames){f.staging=d->createBuffer(cpu);f.fence=d->createTimerQuery();
                    if(!f.staging||!f.fence)throw std::runtime_error("Cannot allocate lighting budget staging");}
                out=std::make_unique<RtrAsyncOutput>(path);device=d;
                out->Write("sequence,base_cells,capacity,optional_quota,sites_per_job,candidates,admitted,cutoff,cutoff_candidates,cutoff_admitted,base_only,weighted_site_upper_bound,coverage_admitted,optional_sun_probe_cap,bin1,bin2,bin3,bin4,bin5,bin6,bin7,bin8,bin9,bin10,bin11,bin12,bin13,bin14,bin15,bin16,raster_primary_skipped,primary_queried,rejected_owner,flux_launched,flux_projected,flux_guide_deposits,flux_same_bin_followers,flux_exact_checks,flux_exact_deposits,flux_miss_skipped,flux_primary_queries,flux_positive\n");
            }catch(const std::exception& failure){failed=true;std::fprintf(stderr,"RTR_LIGHTING_BUDGET_TRACE: %s\n",failure.what());return;}
        }
        if(submitted>=MaxFrames)return;
        for(auto& f:frames)if(!f.pending){
            using namespace rtr::lightingBudget;
            f.sequence=sequence;f.base=cells;f.capacity=plan.capacity;f.optional=plan.optionalJobs;
            f.sites=plan.sitesPerJob;f.sun=plan.sunExtraProbes;
            cmd->beginTimerQuery(f.fence);
            f.hasJobs=jobs!=nullptr;f.hasOwners=owners;f.hasFlux=flux;
            if(jobs){
                cmd->copyBuffer(f.staging,0,jobs,0,ControlWords*sizeof(uint32_t));
                cmd->copyBuffer(f.staging,ControlWords*sizeof(uint32_t),jobs,
                        (ControlWords+plan.capacity+PriorityBins*tiles)*sizeof(uint32_t),PriorityBins*sizeof(uint32_t));
            }
            if(owners||flux)cmd->copyBuffer(f.staging,Words*sizeof(uint32_t),counters,0,(flux?12:3)*sizeof(uint32_t));
            cmd->endTimerQuery(f.fence);f.pending=true;++submitted;return;
        }
        ++skipped;
    }
};
