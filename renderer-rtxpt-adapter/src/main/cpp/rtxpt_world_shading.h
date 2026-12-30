#pragma once

#include <array>
#include <charconv>
#include <vector>
#include <string_view>
#include <functional>
#include <stdexcept>
#include <donut/engine/ShaderFactory.h>
#include "rtxpt_world_visibility.h"
#include "rtxpt_gpu_profile.h"
#include "rtxpt_internal_gpu_timing.h"
#include <filesystem>
#include <fstream>
#include "rtxpt_world_pages.h"
#include "rtxpt_d3d12_pipeline_cache.h"

struct RtrWorldShadingTarget {
    nvrhi::ITexture* color=nullptr;
    nvrhi::ITexture* depth=nullptr;
    std::array<float,4> fogColor={};
    std::array<float,16> viewProjection={};
    std::array<float,4> origin={};
};

// Both passes use the resident lighting scene and descriptor table. Scene input,
// evidence and targets remain on the producer's NVRHI graphics command list.
class RtrWorldShading {
    static constexpr uint32_t EvidenceStride=80;
    nvrhi::BindingLayoutHandle inputs,produce,consume;
    struct Programs { nvrhi::ComputePipelineHandle lighting,shading,timedLighting,timedShading,queue,clockLighting,clockShading; } programs[2][2][2];
    struct PagePrograms {
        nvrhi::ComputePipelineHandle grid,aligned;
        nvrhi::ComputePipelineHandle classify[3],ordinary[3],layered[3];
    } paged[2];
    std::unique_ptr<RtrInternalGpuTiming> timing,clocks;
    nvrhi::BindingLayoutHandle timedCore;
    std::filesystem::path trigger,clockTrigger,stopTrigger;
    bool traceActive=false,clockActive=false,stopped=false;
    static unsigned TrialMode(){
        const char* key=std::getenv("RTR_WORLD_COST_TRIAL");
        if(!key||!*key)return 0;
        const char* isolated=std::getenv("RTR_RTXPT_BACKGROUND_WINDOW");
        const char* confirm=std::getenv("RTR_WORLD_TRIAL_ISOLATED");
        if(!isolated||std::string_view(isolated)!="1"||!confirm||std::string_view(confirm)!="diagnostic-only"||
            key[1]||std::string_view("ABCDEFGHIJKLNOPQRSTUVWXYZ").find(key[0])==std::string_view::npos||
            std::getenv("RTR_WORLD_INTERNAL_GPU_PROFILE")||std::getenv("RTR_WORLD_AUDIT_PROFILE"))
            throw std::invalid_argument("World cost trials require isolated, untimed diagnostic process");
        return unsigned(*key-'A'+1);
    }
    const unsigned trial=TrialMode();
    // Process-local selection. No live PSO replacement, runtime compilation
    // or cross-frame work queue. A is the non-batched correctness control.
    struct Schedule { bool grid=false;unsigned tile=0,flags=0;bool ledger=false,pages=false; };
    static Schedule ReadSchedule(unsigned trial){
        const char* option=std::getenv("RTR_WORLD_BATCH");
        const std::string_view mode=option?option:"";
        const bool ledger=std::getenv("RTR_WORLD_BATCH_LEDGER")!=nullptr;
        if(mode.empty()||mode=="A"){
            if(ledger)throw std::invalid_argument("Batch ledger requires a packed schedule");
            return {};
        }
        if(trial||std::getenv("RTR_WORLD_INTERNAL_GPU_PROFILE")||std::getenv("RTR_WORLD_AUDIT_PROFILE"))
            throw std::invalid_argument("Do not mix batch schedules with legacy trial/clock shaders");
        if(ledger&&(!std::getenv("RTR_RTXPT_BACKGROUND_WINDOW")||std::string_view(std::getenv("RTR_RTXPT_BACKGROUND_WINDOW"))!="1"))
            throw std::invalid_argument("Batch ledger requires an isolated process");
        if(mode=="B")return {true,0,0,ledger};
        if(mode=="P")return {true,32,16|32,ledger,true};
        if(mode=="C16"||mode=="C32")return {true,mode=="C16"?16u:32u,0,ledger};
        if(mode=="D")return {true,32,16,ledger};
        if(mode=="E")return {true,32,16|32,ledger};
        if(mode=="F")return {true,32,16|32|64,ledger};
        if(mode=="G")return {true,32,16|32|64|128,ledger};
        if(mode=="G-beam")return {true,32,16|32|64|128|1024,ledger};
        constexpr unsigned full=16|32|64|128|512|1024;
        if(mode=="H-no-pair")return {true,32,full|256,ledger};
        if(mode=="H"||mode=="H16"){
            unsigned flags=full;
            if(const char* value=std::getenv("RTR_WORLD_PAIR_COSTS")){
                // Per-device calibrated packet overhead:saved direct query.
                const char* end=value+std::string_view(value).size();
                unsigned packet=0,query=0;
                auto a=std::from_chars(value,end,packet);
                if(a.ec!=std::errc{}||a.ptr==end||*a.ptr!=':')throw std::invalid_argument("Invalid pair costs");
                auto b=std::from_chars(a.ptr+1,end,query);
                if(b.ec!=std::errc{}||b.ptr!=end||!query||!packet||query>255||packet>255)
                    throw std::invalid_argument("Expected positive byte costs packet:query");
                flags|=2048u|(packet<<16)|(query<<24);
            }
            return {true,mode=="H16"?16u:32u,flags,ledger};
        }
        throw std::invalid_argument("Unknown RTR_WORLD_BATCH schedule");
    }
    const Schedule schedule=ReadSchedule(trial);
    RtrWorldPages pages=[](bool enabled){
        auto s=std::getenv("RTR_WORLD_PAGE_LAYOUT");
        return RtrWorldPages::Parse(enabled&&s?s:"");
    }(schedule.pages);
    const bool pageControl=schedule.pages&&std::getenv("RTR_WORLD_PAGE_CONTROL")&&
        std::string_view(std::getenv("RTR_WORLD_PAGE_CONTROL"))=="isolated"&&
        std::getenv("RTR_RTXPT_BACKGROUND_WINDOW")&&std::string_view(std::getenv("RTR_RTXPT_BACKGROUND_WINDOW"))=="1";
    uint32_t applied=0;
    // Only the isolated driver may submit a monotonic command via atomic
    // rename. Never read a file in the normal frame loop. Cache PSOs by
    // physical thread count; no runtime shader compilation or frame overlap.
    uint32_t ReadPageRequest(){
        if(!pageControl)return 0;
        std::ifstream in("world-pages.request");if(!in)return 0;
        uint32_t id=0;std::string layout,other;
        if(!(in>>id)||id<=applied)return 0;
        if(!(in>>layout)||in>>other||layout.empty())throw std::invalid_argument("Bad isolated page request");
        pages=RtrWorldPages::Parse(layout);return id;
    }
    const bool traceMarkers=std::getenv("RTR_WORLD_TRACE_MARKERS")&&std::getenv("RTR_RTXPT_BACKGROUND_WINDOW");
    const bool auditSolo=[](){
        if(!std::getenv("RTR_WORLD_AUDIT_SOLO"))return false;
        const auto isolated=std::getenv("RTR_RTXPT_BACKGROUND_WINDOW");
        if(!isolated||std::string_view(isolated)!="1"||!std::getenv("RTR_WORLD_AUDIT_PROFILE")||
           !std::getenv("RTR_WORLD_CLOCK_PROFILE")||!std::getenv("RTR_WORLD_INTERNAL_GPU_PROFILE"))
            throw std::invalid_argument("Independent-root audit requires isolated focus recording");
        return true;
    }();
    nvrhi::BufferHandle lists,queueArgs;
    struct Verification {nvrhi::BufferHandle data;nvrhi::TimerQueryHandle done;uint64_t seq=0;uint32_t pixels=0,cells=0,shape=0,flags=0,threads=0;};
    std::array<Verification,8> verification;
    void ReplayCheck(nvrhi::IDevice* device,nvrhi::ICommandList* command,uint64_t seq,uint32_t pixels=0,uint32_t cells=0){
        auto& v=verification[seq%verification.size()];
        if(!v.data){
            nvrhi::BufferDesc d;d.byteSize=schedule.pages?RtrWorldPages::Header:64;d.cpuAccess=nvrhi::CpuAccessMode::Read;
            d.initialState=nvrhi::ResourceStates::CopyDest;d.keepInitialState=true;
            v.data=device->createBuffer(d);v.done=device->createTimerQuery();
            if(!v.data||!v.done)throw std::runtime_error("Replay verification staging failed");
        }else{
            if(!device->pollTimerQuery(v.done))throw std::runtime_error("Replay check ring exhausted");
            const auto* words=static_cast<const uint32_t*>(device->mapBuffer(v.data,nvrhi::CpuAccessMode::Read));
            if(!words)throw std::runtime_error("Replay verification map failed");
            if(schedule.pages){
                std::fprintf(stderr,"WORLD_PAGES seq=%llu pixels=%u cells=%u shape=%u threads=%u flags=%u words=",
                    (unsigned long long)v.seq,v.pixels,v.cells,v.shape,v.threads,v.flags);
                for(unsigned i=0;i<48;i++)std::fprintf(stderr,"%u%s",words[i],i==47?"\n":",");
            }else if(schedule.ledger){
                std::fprintf(stderr,"WORLD_BATCH seq=%llu pixels=%u cells=%u tile=%u flags=%u words=",
                    (unsigned long long)v.seq,v.pixels,v.cells,schedule.tile,schedule.flags);
                for(unsigned i=0;i<16;i++)std::fprintf(stderr,"%u%s",words[i],i==15?"\n":",");
            }else if(trial==18)std::fprintf(stderr,"WORLD_QUEUE_CHECK seq=%llu queued=%u consumed=%u fast=%u invalid=%u dispatched=%u rows=%u generation=%u inputSum=%u outputSum=%u\n",
                (unsigned long long)v.seq,words[0],words[1],words[2],words[3],words[8],words[5],words[7],words[9],words[10]);
            else std::fprintf(stderr,"WORLD_LIST_CHECK seq=%llu mismatch=%u overflow=%u\n",(unsigned long long)v.seq,words[0],words[1]);
            device->unmapBuffer(v.data);device->resetTimerQuery(v.done);
        }
        v.seq=seq;v.pixels=pixels;v.cells=cells;
        v.shape=pages.Shape();v.flags=pages.Flags();v.threads=pages.classify;
        command->beginTimerQuery(v.done);command->copyBuffer(v.data,0,lists,0,schedule.pages?RtrWorldPages::Header:(trial==18||schedule.ledger?64:16));command->endTimerQuery(v.done);
    }
    nvrhi::BufferHandle constants,evidence;
    nvrhi::TextureHandle flux;
    uint64_t evidenceBytes=0;
    struct alignas(16) Parameters {
        std::array<float,4> fogColor;
        std::array<uint32_t,4> view; // width, height, sequence, revision
        std::array<float,16> viewProjection;
        std::array<float,4> origin;
        std::array<float,4> irradianceOrigin;
        RtrWorldFrame::SurfaceFrame surface;
        std::array<uint32_t,4> bounceReady;
    };

    __declspec(noinline) void Prepare(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,
            nvrhi::IBindingLayout* core,nvrhi::IBindingLayout* bindless,bool single,uint32_t width,uint32_t height,bool aligned,bool plain,bool usePages){
        Programs& ps=programs[single][aligned][plain];
        auto& lighting=ps.lighting;auto& shading=ps.shading;
        auto& timedLighting=ps.timedLighting;auto& timedShading=ps.timedShading;
        auto& pg=paged[single];unsigned ci=pages.Index(pages.classify),wi=pages.Index(pages.workers);
        if(usePages){
            if(aligned?bool(pg.aligned):bool(pg.grid&&pg.classify[ci]&&pg.ordinary[wi]&&pg.layered[wi]))return;
        }else if((aligned||lighting)&&shading&&(trial!=18||ps.queue)&&(!timing||(timedLighting&&timedShading)))return;
        std::vector<donut::engine::ShaderMacro> macros{{"RTR_OPTICAL_SINGLE_CHANNEL_GROUP",single?"1":"0"}};
        auto packedMacros=macros;
        packedMacros.push_back({"RTR_SCHEDULE_LEDGER",schedule.ledger?"1":"0"});
        RtrPipelineTiming prepare("world.prepare");
        using L=nvrhi::BindingLayoutItem;
        if(!constants){
        nvrhi::BindingLayoutDesc d;
        d.visibility=nvrhi::ShaderType::Compute;d.registerSpace=5;
        d.bindings={L::ConstantBuffer(0),L::Texture_SRV(0),L::Texture_SRV(1),
            L::Texture_SRV(2),L::StructuredBuffer_SRV(3),L::StructuredBuffer_SRV(4),L::Texture_SRV(5),L::Texture_SRV(6),L::StructuredBuffer_SRV(7)};
        {RtrPipelineTiming step("world.input_layout");inputs=device->createBindingLayout(d);}
        d.registerSpace=6;d.bindings={L::StructuredBuffer_UAV(0),L::Texture_SRV(1)};
        {RtrPipelineTiming step("world.producer_layout");produce=device->createBindingLayout(d);}
        d.bindings={L::StructuredBuffer_SRV(0),L::Texture_UAV(0),L::Texture_UAV(1),L::Texture_SRV(1)};
        {RtrPipelineTiming step("world.consumer_layout");consume=device->createBindingLayout(d);}
        nvrhi::BufferDesc b;
        b.byteSize=sizeof(Parameters);b.isConstantBuffer=true;
        b.initialState=nvrhi::ResourceStates::ConstantBuffer;b.keepInitialState=true;
        b.debugName="Native world shading parameters";
        {RtrPipelineTiming step("world.constants",b.byteSize);constants=device->createBuffer(b);}
        if(!inputs||!produce||!consume||!constants)throw std::runtime_error("Native world shading resources unavailable");
        }
        nvrhi::ComputePipelineDesc p;
        p.bindingLayouts={core,bindless,inputs,produce};
        if(usePages){
            auto load=[&](nvrhi::ComputePipelineHandle& out,const char* file,unsigned threads=0){
                if(out)return;
                auto defs=macros;
                if(threads)defs.push_back({"RTR_PAGE_THREADS",std::to_string(threads)});
                defs.push_back({"RTR_SCHEDULE_LEDGER",schedule.ledger?"1":"0"});
                p.CS=factory.CreateShader(file,"main",&defs,nvrhi::ShaderType::Compute);
                if(!p.CS)throw std::runtime_error(std::string("Missing precompiled world page shader: ")+file);
                out=device->createComputePipeline(p);
                if(!out)throw std::runtime_error(std::string("World page pipeline failed: ")+file);
            };
            if(!aligned)load(pg.grid,"app/ProcessingPasses/RtrWorldAdaptive.hlsl");
            p.bindingLayouts[3]=consume;
            if(aligned)load(pg.aligned,"app/ProcessingPasses/RtrWorldStream.hlsl");
            else{
                load(pg.classify[ci],"app/ProcessingPasses/RtrWorldClassify.hlsl",pages.classify);
                load(pg.ordinary[wi],"app/ProcessingPasses/RtrWorldOrdinary.hlsl",pages.workers);
                load(pg.layered[wi],"app/ProcessingPasses/RtrWorldLayered.hlsl",pages.workers);
            }
            rtr::upstream::D3D12PipelineCache::CheckpointOwnerCache();return;
        }
        if(!aligned){
        {RtrPipelineTiming step("lighting.dxil");
         p.CS=factory.CreateShader(schedule.grid?"app/ProcessingPasses/RtrWorldPackedLighting.hlsl":trial?"app/ProcessingPasses/RtrTrialWorldLighting.hlsl":"app/ProcessingPasses/RtrWorldLighting.hlsl","main",schedule.grid?&packedMacros:&macros,nvrhi::ShaderType::Compute);
         if(!p.CS)step.result("failed");}
        if(!p.CS)throw std::runtime_error("Missing precompiled world lighting shader");
        RtrWorldProgress("lighting-pso");
        {RtrPipelineTiming step("lighting.nvrhi");lighting=device->createComputePipeline(p);if(!lighting)step.result("failed");}
        RtrWorldProgress("lighting-ready");
        if(!lighting)throw std::runtime_error("Native world lighting pipeline creation failed");
        }
        p.bindingLayouts[3]=consume;
        packedMacros.push_back({"RTR_WORLD_PLAIN",plain?"1":"0"});
        {RtrPipelineTiming step("shading.dxil");
         const char* file=aligned?"app/ProcessingPasses/RtrWorldAligned.hlsl":
            schedule.tile==32?"app/ProcessingPasses/RtrWorldTile32.hlsl":
            schedule.tile==16?"app/ProcessingPasses/RtrWorldTile16.hlsl":
            trial==10?"app/ProcessingPasses/RtrTrialOpaqueShading.hlsl":trial?"app/ProcessingPasses/RtrTrialWorldShading.hlsl":"app/ProcessingPasses/RtrWorldShading.hlsl";
         p.CS=factory.CreateShader(file,"main",aligned||schedule.tile?&packedMacros:&macros,nvrhi::ShaderType::Compute);
         if(!p.CS)step.result("failed");}
        if(!p.CS)throw std::runtime_error("Missing precompiled world shading shader");
        RtrWorldProgress("shading-pso");
        {RtrPipelineTiming step("shading.nvrhi");shading=device->createComputePipeline(p);if(!shading)step.result("failed");}
        if(!shading)throw std::runtime_error("Native world shading pipeline creation failed");
        if(trial==18){
            p.CS=factory.CreateShader("app/ProcessingPasses/RtrTrialQueue.hlsl","main",&macros,nvrhi::ShaderType::Compute);
            if(!p.CS)throw std::runtime_error("Missing trial queue shader");
            ps.queue=device->createComputePipeline(p);
            if(!ps.queue)throw std::runtime_error("Trial queue PSO unavailable");
        }
        if(const char* path=std::getenv("RTR_WORLD_INTERNAL_GPU_PROFILE");path&&*path){
            const char* auditPath=std::getenv("RTR_WORLD_AUDIT_PROFILE");
            const bool audit=auditPath&&*auditPath;
            if(!timedCore){
            timing=std::make_unique<RtrInternalGpuTiming>();timing->Init(device,path,auditPath,width,height);
            trigger=std::filesystem::path(path).concat(".go");
            if(const char* first=std::getenv("RTR_WORLD_CLOCK_PROFILE");first&&*first){
                if(!audit||std::string_view(first)==path||std::string_view(first)==auditPath)
                    throw std::invalid_argument("Separate world clocks require distinct profile and audit paths");
                clocks=std::make_unique<RtrInternalGpuTiming>();clocks->Init(device,first);
                clockTrigger=std::filesystem::path(first).concat(".go");
                stopTrigger=std::filesystem::path(path).concat(".done");
            }
            auto layout=*core->getDesc();
            layout.bindings.push_back(L::TypedBuffer_UAV(RtrInternalGpuTiming::ExtensionSlot));
            timedCore=device->createBindingLayout(layout);
            if(!timedCore)throw std::runtime_error("World timing layout unavailable");
            }
            auto create=[&](const char* file,nvrhi::IBindingLayout* pass){
                nvrhi::ComputePipelineDesc timed;timed.bindingLayouts={timedCore,bindless,inputs,pass};
                timed.CS=factory.CreateShader(file,"main",&macros,nvrhi::ShaderDesc().setShaderType(nvrhi::ShaderType::Compute)
                    .setHlslExtensionsUAV(RtrInternalGpuTiming::ExtensionSlot));
                if(!timed.CS)throw std::runtime_error("World timing shader missing");
                auto result=device->createComputePipeline(timed);
                if(!result)throw std::runtime_error("World timing PSO failed");
                return result;
            };
            {RtrPipelineTiming step(audit?"audit.shading":"timed.shading");
             timedShading=create(audit?"app/ProcessingPasses/RtrAuditWorldShading.hlsl":"app/ProcessingPasses/RtrTimedWorldShading.hlsl",consume);}
            {RtrPipelineTiming step(audit?"audit.lighting":"timed.lighting");
             timedLighting=create(audit?"app/ProcessingPasses/RtrAuditWorldLighting.hlsl":"app/ProcessingPasses/RtrTimedWorldLighting.hlsl",produce);}
            if(clocks){
                {RtrPipelineTiming step("timed.shading");ps.clockShading=create("app/ProcessingPasses/RtrTimedWorldShading.hlsl",consume);}
                {RtrPipelineTiming step("timed.lighting");ps.clockLighting=create("app/ProcessingPasses/RtrTimedWorldLighting.hlsl",produce);}
            }
        }
        RtrWorldProgress("shading-ready");
        // World PSOs are created after the empty-scene startup checkpoint.
        {RtrPipelineTiming step("world.checkpoint");rtr::upstream::D3D12PipelineCache::CheckpointOwnerCache();}
    }
public:
    void Record(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,nvrhi::ICommandList* command,
            nvrhi::IBindingLayout* core,nvrhi::IBindingSet* coreBinding,nvrhi::IBindingLayout* bindless,
            nvrhi::IBindingSet* descriptors,const RtrWorldVisibility& visibility,
            const RtrWorldShadingTarget& target,uint32_t gridWidth,uint32_t gridHeight,uint64_t sequence,nvrhi::ITexture* sky,
            const std::function<void(nvrhi::IBindingLayout*,nvrhi::IBindingSet*,nvrhi::ITexture*,nvrhi::IBuffer*,bool)>& recordFlux,
            const nvrhi::BindingSetDesc& coreDesc,bool compact,bool single,bool dielectric){
        const auto extent=[&](nvrhi::ITexture* texture,nvrhi::Format format,bool uav){
            if(!texture)return false;
            const auto& d=texture->getDesc();
            return d.width==visibility.width&&d.height==visibility.height&&d.format==format&&
                d.dimension==nvrhi::TextureDimension::Texture2D&&d.mipLevels==1&&d.sampleCount==1&&
                (uav?d.isUAV:d.isShaderResource);
        };
        if(sequence!=visibility.sequence||!gridWidth||!gridHeight||gridWidth>visibility.width||gridHeight>visibility.height||
            !extent(visibility.ids,nvrhi::Format::RGBA32_UINT,false)||!extent(visibility.bary,nvrhi::Format::RG32_FLOAT,false)||
            !extent(visibility.heads,nvrhi::Format::R32_UINT,false)||!visibility.layers||!visibility.drawMask||!sky||
            !extent(target.color,nvrhi::Format::RGBA16_FLOAT,true)||!extent(target.depth,nvrhi::Format::R32_FLOAT,true))
            throw std::invalid_argument("Incompatible current-frame native world visibility or shading targets");
        const bool eligible=single;
        if(trial==12)single=false;
        const bool coarse=gridWidth!=visibility.width||gridHeight!=visibility.height;
        const bool aligned=!coarse&&schedule.grid;
        const bool plain=!dielectric&&(aligned||schedule.tile)&&(schedule.flags&512u)!=0;
        const unsigned request=ReadPageRequest();
        const auto pageBytes=schedule.pages&&coarse?pages.Bytes(visibility.width,visibility.height):0ull;
        bool usePages=schedule.pages&&(aligned||pageBytes!=0);
        bool dispatchPages=usePages&&coarse;
        if(dispatchPages){
            if(!lists||lists->getDesc().byteSize!=pageBytes){
                nvrhi::BufferDesc b;b.byteSize=pageBytes;b.canHaveRawViews=b.canHaveUAVs=true;
                b.initialState=nvrhi::ResourceStates::UnorderedAccess;b.keepInitialState=true;b.debugName="World tile ranges";
                lists=device->createBuffer(b);
            }
            if(!queueArgs){
                nvrhi::BufferDesc b;b.byteSize=32;b.isDrawIndirectArgs=true;
                b.initialState=nvrhi::ResourceStates::IndirectArgument;b.keepInitialState=true;
                queueArgs=device->createBuffer(b);
            }
            usePages=dispatchPages=bool(lists&&queueArgs);
        }
        if(schedule.pages&&!usePages&&(schedule.ledger||pageControl))throw std::runtime_error("Page diagnostics cannot use fused fallback");
        Prepare(device,factory,core,bindless,single,visibility.width,visibility.height,aligned,plain,usePages);
        auto& pg=paged[single];
        if(timing)timing->CheckExtent(visibility.width,visibility.height);
        if(trial)std::fprintf(stderr,"WORLD_COST seq=%llu rev=%llu mode=%c eligible=%u single=%u grid=%ux%u view=%ux%u\n",
            (unsigned long long)sequence,(unsigned long long)visibility.revision,char('A'+trial-1),unsigned(eligible),unsigned(single),gridWidth,gridHeight,visibility.width,visibility.height);
        const Programs& ps=programs[single][aligned][plain];
        // Keep the ordinary timing window free of shader-clock probes. The
        // isolated supervisor arms only the following diagnostic window.
        if(clocks&&!clockActive&&std::filesystem::exists(clockTrigger)){
            clockActive=true;
            std::fprintf(stderr,"WORLD_CLOCK_BEGIN seq=%llu grid=%ux%u output=%ux%u\n",
                (unsigned long long)sequence,gridWidth,gridHeight,visibility.width,visibility.height);std::fflush(stderr);
        }
        if(timing&&!traceActive&&std::filesystem::exists(trigger)){
            if(clocks&&!clockActive)throw std::runtime_error("Skipped isolated shader-clock window");
            traceActive=true;
            std::fprintf(stderr,"WORLD_INTERNAL_BEGIN seq=%llu grid=%ux%u output=%ux%u\n",
                (unsigned long long)sequence,gridWidth,gridHeight,visibility.width,visibility.height);std::fflush(stderr);
        }
        if(clocks&&traceActive){
            clocks->Poll();
            if(!stopped&&std::filesystem::exists(stopTrigger))stopped=true;
            if(stopped)timing->Poll();
        }
        const bool clockOnly=clockActive&&!traceActive;
        auto* recorder=clockOnly?clocks.get():timing.get();
        const bool sample=!stopped&&(traceActive||clockOnly)&&recorder->Begin(command,sequence,true,visibility.revision);
        nvrhi::BindingSetHandle timedSet;
        if(sample){
            timedSet=device->createBindingSet(recorder->Bindings(coreDesc),timedCore);
            if(!timedSet)throw std::runtime_error("World timing bindings unavailable");
            coreBinding=timedSet.Get();
        }
        // Two banks only when bounded, multi-pixel groups can actually fit.
        // Keep the full-resolution direct path independent of both banks.
        const uint64_t cells=uint64_t(gridWidth)*gridHeight;
        const bool secondary=coarse&&cells<=uint64_t(visibility.width)*visibility.height/2&&
            (visibility.width+gridWidth-1)/gridWidth<=4&&(visibility.height+gridHeight-1)/gridHeight<=4;
        const bool spare=dispatchPages&&secondary&&(pages.Flags()&4096u);
        const uint64_t extra=spare?uint64_t((gridWidth+1)/2)*((gridHeight+1)/2):0;
        const uint64_t bytes=(coarse?cells*(secondary?2:1)+extra:1ull)*(compact?64u:EvidenceStride);
        if(evidenceBytes!=bytes){
            nvrhi::BufferDesc b;
            b.byteSize=bytes;b.structStride=16;b.canHaveUAVs=true;
            b.initialState=nvrhi::ResourceStates::ShaderResource;b.keepInitialState=true;
            b.debugName="Current world light evidence";
            auto next=device->createBuffer(b);
            if(!next)throw std::runtime_error("Could not allocate native world light evidence");
            evidence=std::move(next);evidenceBytes=bytes;
        }
        const uint32_t fluxWidth=recordFlux?gridWidth:1,fluxHeight=recordFlux?gridHeight:1;
        if(!flux||flux->getDesc().width!=fluxWidth||flux->getDesc().height!=fluxHeight){
            auto d=nvrhi::TextureDesc().setWidth(fluxWidth).setHeight(fluxHeight).setFormat(nvrhi::Format::RGBA16_FLOAT)
                .setIsUAV(true).setInitialState(nvrhi::ResourceStates::ShaderResource).setKeepInitialState(true);
            d.debugName="Current world transmitted-light flux";
            auto next=device->createTexture(d);
            if(!next)throw std::runtime_error("Could not allocate native world optical flux");
            flux=std::move(next);
        }
        Parameters p{target.fogColor,{visibility.width,visibility.height,uint32_t(sequence),uint32_t(visibility.revision)},
            target.viewProjection,target.origin,visibility.irradianceOrigin,visibility.surface,visibility.bounceReady};
        const bool haveFlux=recordFlux&&trial!=9&&trial!=19;
        p.bounceReady[3]=(p.bounceReady[3]&1u)|(compact?2u:0u)|(haveFlux?4u:0u)|(usePages?pages.Flags():schedule.flags);
        if(usePages){p.origin[3]=float(pages.Shape());if(!spare)p.bounceReady[3]&=~4096u;}
        if(auditSolo&&sample&&!clockOnly)p.bounceReady[3]|=8u;
        if(trial)p.origin[3]=float(trial);
        const bool replay=trial==3||trial==14;
        const bool split=trial==18;
        nvrhi::BindingSetHandle replaySet;
        if(replay||split||schedule.ledger||dispatchPages){
            const uint64_t capacity=dispatchPages?pageBytes:schedule.ledger?(usePages?256ull:64ull):64+(split?4ull:64ull)*visibility.width*visibility.height;
            if(capacity>0x7fffffffull)throw std::runtime_error("Replay extent exceeds addressable scratch");
            if(!lists||lists->getDesc().byteSize!=capacity){
                nvrhi::BufferDesc b;b.byteSize=capacity;b.canHaveRawViews=b.canHaveUAVs=true;
                b.initialState=nvrhi::ResourceStates::UnorderedAccess;b.keepInitialState=true;
                lists=device->createBuffer(b);if(!lists)throw std::runtime_error("Trial candidate buffer unavailable");
            }
            auto desc=coreDesc;
            for(auto& item:desc.bindings)if(item.slot==4&&item.type==nvrhi::ResourceType::RawBuffer_UAV)item=nvrhi::BindingSetItem::RawBuffer_UAV(4,lists);
            replaySet=device->createBindingSet(desc,core);if(!replaySet)throw std::runtime_error("Trial candidate binding failed");
            coreBinding=replaySet.Get();
            if(split&&!queueArgs){
                nvrhi::BufferDesc a;a.byteSize=sizeof(nvrhi::DispatchIndirectArguments);a.isDrawIndirectArgs=true;
                a.initialState=nvrhi::ResourceStates::IndirectArgument;a.keepInitialState=true;
                queueArgs=device->createBuffer(a);if(!queueArgs)throw std::runtime_error("Missing queue dispatch buffer");
            }
            if(replay){uint32_t zero[4]={};command->writeBuffer(lists,zero,sizeof(zero));}
            if(usePages){
                uint32_t seed[64]={};seed[15]=uint32_t(sequence);
                seed[17]=seed[18]=seed[21]=seed[22]=1;
                command->writeBuffer(lists,seed,sizeof(seed));
                command->setBufferState(lists,nvrhi::ResourceStates::UnorderedAccess);command->commitBarriers();
            }else if(schedule.ledger){
                uint32_t seed[16]={};seed[15]=uint32_t(sequence);
                command->writeBuffer(lists,seed,sizeof(seed));
                command->setBufferState(lists,nvrhi::ResourceStates::UnorderedAccess);command->commitBarriers();
            }
        }
        command->writeBuffer(constants,&p,sizeof(p));
        using I=nvrhi::BindingSetItem;
        nvrhi::BindingSetDesc d;
        d.bindings={I::ConstantBuffer(0,constants),I::Texture_SRV(0,visibility.ids),I::Texture_SRV(1,visibility.bary),
            I::Texture_SRV(2,visibility.heads),I::StructuredBuffer_SRV(3,visibility.layers),I::StructuredBuffer_SRV(4,visibility.drawMask),I::Texture_SRV(5,sky),
            I::Texture_SRV(6,visibility.irradiance),I::StructuredBuffer_SRV(7,visibility.bounceCells)};
        const auto world=device->createBindingSet(d,inputs);
        d.bindings={I::StructuredBuffer_UAV(0,evidence),I::Texture_SRV(1,flux)};
        const auto write=device->createBindingSet(d,produce);
        d.bindings={I::StructuredBuffer_SRV(0,evidence),I::Texture_UAV(0,target.color),I::Texture_UAV(1,target.depth),I::Texture_SRV(1,flux)};
        const auto read=device->createBindingSet(d,consume);
        if(!world||!write||!read)throw std::runtime_error("Could not bind current world shading frame");
        nvrhi::ComputeState state;
        const auto recordLists=[&](uint32_t w,uint32_t h,const char* label){
            auto first=p;first.origin[3]=13.f;
            command->writeBuffer(constants,&first,sizeof(first));
            const auto pre=RtrGpuProfile::Begin(command,label,-1);
            command->setComputeState(state);command->dispatch((w+7)/8,(h+7)/8);RtrGpuProfile::End(command,pre);
            command->setBufferState(lists,nvrhi::ResourceStates::UnorderedAccess);
            command->writeBuffer(constants,&p,sizeof(p));
        };
        // Flux uses raster visibility, not the lighting packets. Resolve both
        // sources first; the UAV -> SRV transition publishes their final sum
        // to the existing grid dispatch. No extra screen pass or readback.
        if(haveFlux){
            RtrWorldProgress("flux",sequence,visibility.revision);
            command->clearTextureFloat(flux,nvrhi::AllSubresources,nvrhi::Color(0.f));
            command->setTextureState(flux,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
            command->commitBarriers();
            recordFlux(inputs,world,flux,sample?recorder->AuditBuffer():nullptr,trial==7);
            command->setTextureState(flux,nvrhi::AllSubresources,nvrhi::ResourceStates::ShaderResource);
            command->commitBarriers();
        }
        state.pipeline=usePages?pg.grid:sample?(clockOnly?ps.clockLighting:ps.timedLighting):ps.lighting;state.bindings={coreBinding,descriptors,world,write};
        char marker[128];
        const auto mark=[&](const char* pass){
            std::snprintf(marker,sizeof(marker),"RTR/%s/%llu/%llu/%u/%u",pass,(unsigned long long)sequence,
                (unsigned long long)visibility.revision,unsigned(single),trial);
            command->beginMarker(marker);
        };
        if(coarse&&trial!=8&&trial!=9&&trial!=19){
            if(replay)recordLists(gridWidth,gridHeight,"WorldRecordGridLists");
            if(traceMarkers)mark("WorldLighting");
            const auto scope=RtrGpuProfile::Begin(command,"WorldLighting",-1);
            command->setComputeState(state);command->dispatch((gridWidth+7)/8,(gridHeight+7)/8);
            RtrGpuProfile::End(command,scope);
            if(traceMarkers)command->endMarker();
        }
        RtrWorldProgress("shade",sequence,visibility.revision);
        state.pipeline=usePages?pg.aligned:sample?(clockOnly?ps.clockShading:ps.timedShading):ps.shading;state.bindings[3]=read;
        if(replay)recordLists(visibility.width,visibility.height,"WorldRecordDisplayLists");
        if(traceMarkers)mark("WorldShading");
        const auto scope=RtrGpuProfile::Begin(command,"WorldShading",-1);
        if(dispatchPages){
            const auto classify=RtrGpuProfile::Begin(command,"WorldPageClassify",-1);
            state.pipeline=pg.classify[pages.Index(pages.classify)];command->setComputeState(state);
            command->dispatch((visibility.width+pages.x-1)/pages.x,(visibility.height+pages.y-1)/pages.y);
            RtrGpuProfile::End(command,classify);
            const auto publish=RtrGpuProfile::Begin(command,"WorldPagePublish",-1);
            // The transition to COPY_SOURCE publishes both descriptors and
            // payloads. Restore UAV state for the sparse consumers and keep
            // indirect argument memory distinct from their writable counters.
            command->copyBuffer(queueArgs,0,lists,64,32);
            command->setBufferState(lists,nvrhi::ResourceStates::UnorderedAccess);
            command->setBufferState(queueArgs,nvrhi::ResourceStates::IndirectArgument);command->commitBarriers();
            RtrGpuProfile::End(command,publish);state.indirectParams=queueArgs;
            const auto wi=pages.Index(pages.workers);
            for(unsigned i=0;i<2;i++){
                const auto consumePage=RtrGpuProfile::Begin(command,i?"WorldPageLayered":"WorldPageOrdinary",-1);
                state.pipeline=i?pg.layered[wi]:pg.ordinary[wi];
                command->setComputeState(state);command->dispatchIndirect(16*i);
                RtrGpuProfile::End(command,consumePage);
            }
        }else if(split){
            const auto fast=RtrGpuProfile::Begin(command,"WorldQueueClassifyAndShade",-1);
            const uint32_t init[16]={0,0,0,0,256,0,1,uint32_t(sequence)};command->writeBuffer(lists,init,sizeof(init));
            command->setBufferState(lists,nvrhi::ResourceStates::UnorderedAccess);command->commitBarriers();
            state.pipeline=ps.queue;command->setComputeState(state);
            command->dispatch((visibility.width+7)/8,(visibility.height+7)/8);
            RtrGpuProfile::End(command,fast);
            const auto slow=RtrGpuProfile::Begin(command,"WorldQueueTransferAndIntegrate",-1);
            command->copyBuffer(queueArgs,0,lists,16,sizeof(nvrhi::DispatchIndirectArguments));
            // copyBuffer temporarily binds the queue as a copy source. The
            // next dispatch reuses the same binding set, so restore it explicitly.
            command->setBufferState(lists,nvrhi::ResourceStates::UnorderedAccess);
            command->setBufferState(queueArgs,nvrhi::ResourceStates::IndirectArgument);command->commitBarriers();
            state.pipeline=ps.shading;state.indirectParams=queueArgs;
            command->setComputeState(state);command->dispatchIndirect(0);
            RtrGpuProfile::End(command,slow);
        }else{
            const unsigned side=coarse&&schedule.tile?schedule.tile:8u;
            command->setComputeState(state);
            command->dispatch((visibility.width+side-1)/side,(visibility.height+side-1)/side);
        }
        RtrGpuProfile::End(command,scope);
        if(traceMarkers)command->endMarker();
        if(sample)recorder->End(command);
        if(replay||split||schedule.ledger)ReplayCheck(device,command,sequence,visibility.width*visibility.height,coarse?uint32_t(cells):0u);
        if(request){
            applied=request;
            std::fprintf(stderr,"WORLD_PAGE_APPLIED id=%u seq=%llu tile=%ux%u classify=%u workers=%u flags=%u single=%u aligned=%u\n",
                applied,(unsigned long long)sequence,pages.x,pages.y,pages.classify,pages.workers,p.bounceReady[3],unsigned(single),unsigned(aligned));
            std::fflush(stderr);
        }
    }
};
