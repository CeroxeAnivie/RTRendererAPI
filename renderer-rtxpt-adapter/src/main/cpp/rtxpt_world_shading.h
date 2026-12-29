#pragma once

#include <array>
#include <vector>
#include <string_view>
#include <functional>
#include <stdexcept>
#include <donut/engine/ShaderFactory.h>
#include "rtxpt_world_visibility.h"
#include "rtxpt_gpu_profile.h"
#include "rtxpt_internal_gpu_timing.h"
#include <filesystem>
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
    struct Programs { nvrhi::ComputePipelineHandle lighting,shading,timedLighting,timedShading; } programs[2];
    std::unique_ptr<RtrInternalGpuTiming> timing;
    nvrhi::BindingLayoutHandle timedCore;
    std::filesystem::path trigger;
    bool traceActive=false;
    static unsigned TrialMode(){
        const char* key=std::getenv("RTR_WORLD_COST_TRIAL");
        if(!key||!*key)return 0;
        const char* isolated=std::getenv("RTR_RTXPT_BACKGROUND_WINDOW");
        const char* confirm=std::getenv("RTR_WORLD_TRIAL_ISOLATED");
        if(!isolated||std::string_view(isolated)!="1"||!confirm||std::string_view(confirm)!="diagnostic-only"||
            key[1]||std::string_view("ABCDEFGHIJKLNO").find(key[0])==std::string_view::npos||
            std::getenv("RTR_WORLD_INTERNAL_GPU_PROFILE")||std::getenv("RTR_WORLD_AUDIT_PROFILE"))
            throw std::invalid_argument("World cost trials require isolated, untimed diagnostic process");
        return unsigned(*key-'A'+1);
    }
    const unsigned trial=TrialMode();
    nvrhi::BufferHandle lists;
    struct Verification {nvrhi::BufferHandle data;nvrhi::TimerQueryHandle done;uint64_t seq=0;};
    std::array<Verification,8> verification;
    void ReplayCheck(nvrhi::IDevice* device,nvrhi::ICommandList* command,uint64_t seq){
        auto& v=verification[seq%verification.size()];
        if(!v.data){
            nvrhi::BufferDesc d;d.byteSize=16;d.cpuAccess=nvrhi::CpuAccessMode::Read;
            d.initialState=nvrhi::ResourceStates::CopyDest;d.keepInitialState=true;
            v.data=device->createBuffer(d);v.done=device->createTimerQuery();
            if(!v.data||!v.done)throw std::runtime_error("Replay verification staging failed");
        }else{
            if(!device->pollTimerQuery(v.done))throw std::runtime_error("Replay check ring exhausted");
            const auto* words=static_cast<const uint32_t*>(device->mapBuffer(v.data,nvrhi::CpuAccessMode::Read));
            if(!words)throw std::runtime_error("Replay verification map failed");
            std::fprintf(stderr,"WORLD_LIST_CHECK seq=%llu mismatch=%u overflow=%u\n",(unsigned long long)v.seq,words[0],words[1]);
            device->unmapBuffer(v.data);device->resetTimerQuery(v.done);
        }
        v.seq=seq;command->beginTimerQuery(v.done);command->copyBuffer(v.data,0,lists,0,16);command->endTimerQuery(v.done);
    }
    nvrhi::BufferHandle constants,evidence;
    nvrhi::TextureHandle flux;
    uint64_t evidenceBytes=0;
    struct alignas(16) Parameters {
        std::array<float,4> fogColor;
        std::array<uint32_t,4> view; // width, height, sequence, revision
        std::array<float,16> viewProjection;
        std::array<float,4> origin;
    };

    __declspec(noinline) void Prepare(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,
            nvrhi::IBindingLayout* core,nvrhi::IBindingLayout* bindless,bool single,uint32_t width,uint32_t height){
        Programs& ps=programs[single];
        auto& lighting=ps.lighting;auto& shading=ps.shading;
        auto& timedLighting=ps.timedLighting;auto& timedShading=ps.timedShading;
        if(lighting&&shading&&(!timing||(timedLighting&&timedShading)))return;
        std::vector<donut::engine::ShaderMacro> macros{{"RTR_OPTICAL_SINGLE_CHANNEL_GROUP",single?"1":"0"}};
        RtrPipelineTiming prepare("world.prepare");
        using L=nvrhi::BindingLayoutItem;
        if(!constants){
        nvrhi::BindingLayoutDesc d;
        d.visibility=nvrhi::ShaderType::Compute;d.registerSpace=5;
        d.bindings={L::ConstantBuffer(0),L::Texture_SRV(0),L::Texture_SRV(1),
            L::Texture_SRV(2),L::StructuredBuffer_SRV(3),L::StructuredBuffer_SRV(4),L::Texture_SRV(5)};
        {RtrPipelineTiming step("world.input_layout");inputs=device->createBindingLayout(d);}
        d.registerSpace=6;d.bindings={L::StructuredBuffer_UAV(0)};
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
        {RtrPipelineTiming step("lighting.dxil");
         p.CS=factory.CreateShader(trial?"app/ProcessingPasses/RtrTrialWorldLighting.hlsl":"app/ProcessingPasses/RtrWorldLighting.hlsl","main",&macros,nvrhi::ShaderType::Compute);
         if(!p.CS)step.result("failed");}
        if(!p.CS)throw std::runtime_error("Missing precompiled world lighting shader");
        RtrWorldProgress("lighting-pso");
        {RtrPipelineTiming step("lighting.nvrhi");lighting=device->createComputePipeline(p);if(!lighting)step.result("failed");}
        RtrWorldProgress("lighting-ready");
        if(!lighting)throw std::runtime_error("Native world lighting pipeline creation failed");
        p.bindingLayouts[3]=consume;
        {RtrPipelineTiming step("shading.dxil");
         p.CS=factory.CreateShader(trial==10?"app/ProcessingPasses/RtrTrialOpaqueShading.hlsl":trial?"app/ProcessingPasses/RtrTrialWorldShading.hlsl":"app/ProcessingPasses/RtrWorldShading.hlsl","main",&macros,nvrhi::ShaderType::Compute);
         if(!p.CS)step.result("failed");}
        if(!p.CS)throw std::runtime_error("Missing precompiled world shading shader");
        RtrWorldProgress("shading-pso");
        {RtrPipelineTiming step("shading.nvrhi");shading=device->createComputePipeline(p);if(!shading)step.result("failed");}
        if(!shading)throw std::runtime_error("Native world shading pipeline creation failed");
        if(const char* path=std::getenv("RTR_WORLD_INTERNAL_GPU_PROFILE");path&&*path){
            const char* auditPath=std::getenv("RTR_WORLD_AUDIT_PROFILE");
            const bool audit=auditPath&&*auditPath;
            if(!timedCore){
            timing=std::make_unique<RtrInternalGpuTiming>();timing->Init(device,path,auditPath,width,height);
            trigger=std::filesystem::path(path).concat(".go");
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
            timedShading=create(audit?"app/ProcessingPasses/RtrAuditWorldShading.hlsl":"app/ProcessingPasses/RtrTimedWorldShading.hlsl",consume);
            timedLighting=create(audit?"app/ProcessingPasses/RtrAuditWorldLighting.hlsl":"app/ProcessingPasses/RtrTimedWorldLighting.hlsl",produce);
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
            const nvrhi::BindingSetDesc& coreDesc,bool single){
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
        Prepare(device,factory,core,bindless,single,visibility.width,visibility.height);
        if(timing)timing->CheckExtent(visibility.width,visibility.height);
        if(trial)std::fprintf(stderr,"WORLD_COST seq=%llu rev=%llu mode=%c eligible=%u single=%u grid=%ux%u view=%ux%u\n",
            (unsigned long long)sequence,(unsigned long long)visibility.revision,char('A'+trial-1),unsigned(eligible),unsigned(single),gridWidth,gridHeight,visibility.width,visibility.height);
        const Programs& ps=programs[single];
        const bool coarse=gridWidth!=visibility.width||gridHeight!=visibility.height;
        // Keep the ordinary timing window free of shader-clock probes. The
        // isolated supervisor arms only the following diagnostic window.
        if(timing&&!traceActive&&std::filesystem::exists(trigger)){
            traceActive=true;
            std::fprintf(stderr,"WORLD_INTERNAL_BEGIN seq=%llu grid=%ux%u output=%ux%u\n",
                (unsigned long long)sequence,gridWidth,gridHeight,visibility.width,visibility.height);std::fflush(stderr);
        }
        const bool sample=traceActive&&timing->Begin(command,sequence,true,visibility.revision);
        nvrhi::BindingSetHandle timedSet;
        if(sample){
            timedSet=device->createBindingSet(timing->Bindings(coreDesc),timedCore);
            if(!timedSet)throw std::runtime_error("World timing bindings unavailable");
            coreBinding=timedSet.Get();
        }
        // Two banks only when bounded, multi-pixel groups can actually fit.
        // Keep the full-resolution direct path independent of both banks.
        const uint64_t cells=uint64_t(gridWidth)*gridHeight;
        const bool secondary=coarse&&cells<=uint64_t(visibility.width)*visibility.height/2&&
            (visibility.width+gridWidth-1)/gridWidth<=4&&(visibility.height+gridHeight-1)/gridHeight<=4;
        const uint64_t bytes=(coarse?cells*(secondary?2:1):1ull)*EvidenceStride;
        if(evidenceBytes!=bytes){
            nvrhi::BufferDesc b;
            b.byteSize=bytes;b.structStride=EvidenceStride;b.canHaveUAVs=true;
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
            target.viewProjection,target.origin};
        if(trial)p.origin[3]=float(trial);
        const bool replay=trial==3||trial==14;
        nvrhi::BindingSetHandle replaySet;
        if(replay){
            const uint64_t capacity=64+64ull*visibility.width*visibility.height;
            if(capacity>0x7fffffffull)throw std::runtime_error("Replay extent exceeds addressable scratch");
            if(!lists||lists->getDesc().byteSize!=capacity){
                nvrhi::BufferDesc b;b.byteSize=capacity;b.canHaveRawViews=b.canHaveUAVs=true;
                b.initialState=nvrhi::ResourceStates::UnorderedAccess;b.keepInitialState=true;
                lists=device->createBuffer(b);if(!lists)throw std::runtime_error("Trial candidate buffer unavailable");
            }
            auto desc=coreDesc;
            for(auto& item:desc.bindings)if(item.slot==4&&item.type==nvrhi::ResourceType::RawBuffer_UAV)item=nvrhi::BindingSetItem::RawBuffer_UAV(4,lists);
            replaySet=device->createBindingSet(desc,core);if(!replaySet)throw std::runtime_error("Trial candidate binding failed");
            coreBinding=replaySet.Get();uint32_t zero[4]={};command->writeBuffer(lists,zero,sizeof(zero));
        }
        command->writeBuffer(constants,&p,sizeof(p));
        using I=nvrhi::BindingSetItem;
        nvrhi::BindingSetDesc d;
        d.bindings={I::ConstantBuffer(0,constants),I::Texture_SRV(0,visibility.ids),I::Texture_SRV(1,visibility.bary),
            I::Texture_SRV(2,visibility.heads),I::StructuredBuffer_SRV(3,visibility.layers),I::StructuredBuffer_SRV(4,visibility.drawMask),I::Texture_SRV(5,sky)};
        const auto world=device->createBindingSet(d,inputs);
        d.bindings={I::StructuredBuffer_UAV(0,evidence)};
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
        state.pipeline=sample?ps.timedLighting:ps.lighting;state.bindings={coreBinding,descriptors,world,write};
        if(coarse&&trial!=8&&trial!=9){
            if(replay)recordLists(gridWidth,gridHeight,"WorldRecordGridLists");
            const auto scope=RtrGpuProfile::Begin(command,"WorldLighting",-1);
            command->setComputeState(state);command->dispatch((gridWidth+7)/8,(gridHeight+7)/8);
            RtrGpuProfile::End(command,scope);
        }
        command->clearTextureFloat(flux,nvrhi::AllSubresources,nvrhi::Color(0.f));
        if(recordFlux&&trial!=9){
            RtrWorldProgress("flux",sequence,visibility.revision);
            recordFlux(inputs,world,flux,sample?timing->AuditBuffer():nullptr,trial==7);
        }
        RtrWorldProgress("shade",sequence,visibility.revision);
        state.pipeline=sample?ps.timedShading:ps.shading;state.bindings[3]=read;
        if(replay)recordLists(visibility.width,visibility.height,"WorldRecordDisplayLists");
        const auto scope=RtrGpuProfile::Begin(command,"WorldShading",-1);
        command->setComputeState(state);command->dispatch((visibility.width+7)/8,(visibility.height+7)/8);
        RtrGpuProfile::End(command,scope);
        if(sample)timing->End(command);
        if(replay)ReplayCheck(device,command,sequence);
    }
};
