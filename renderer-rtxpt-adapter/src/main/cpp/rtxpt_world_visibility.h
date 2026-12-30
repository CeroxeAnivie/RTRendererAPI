#pragma once
#include "rtxpt_world_progress.h"
#include "rtxpt_world_fault_trace.h"
#include "rtxpt_gpu_profile.h"
#include "rtxpt_pipeline_timing.h"
#include <nvrhi/nvrhi.h>
#include "rtxpt_world_scene.h"
#include <array>
#include <utility>

// Single graphics-list producer. Handles stay alive through NVRHI tracked
// framebuffers and binding sets, including an outstanding frame during resize.
struct RtrWorldVisibility {
    uint32_t width=0,height=0,layerCapacity=0;
    uint64_t sequence=0,revision=0;
    nvrhi::TextureHandle ids,bary,heads;
    nvrhi::TextureHandle irradiance;
    uint64_t irradianceVersion=0;
    std::array<float,4> irradianceOrigin{};
    RtrWorldFrame::SurfaceFrame surface{};
    nvrhi::BufferHandle bounceCells;
    std::array<uint64_t,75> bounceVersions{};
    std::array<uint32_t,4> bounceReady{};
    nvrhi::BufferHandle layers,drawMask;

    void Ensure(nvrhi::IDevice* device,const RtrWorldFrame& frame){
        RTR_WORLD_LOG("visibility.ensure","inputSeq=%llu inputRev=%llu output=%ux%u grid=%ux%u previous=%ux%u capacity=%u target=%d owners=%zu",
            RtrWorldFault::U64(frame.sequence),RtrWorldFault::U64(frame.revision),frame.width,frame.height,frame.lightingWidth,frame.lightingHeight,
            width,height,layerCapacity,int(bool(opaqueTarget)),frame.drawIds.size());
        if(!device||!frame.width||!frame.height||frame.width>16384||frame.height>16384||!frame.sequence
                ||!frame.lightingWidth||!frame.lightingHeight)
            throw std::invalid_argument("Invalid native world target");
        for(float f:frame.viewProjection)if(!std::isfinite(f))throw std::invalid_argument("Non-finite world projection");
        for(float f:frame.origin)if(!std::isfinite(f))throw std::invalid_argument("Non-finite world origin");
        if(width!=frame.width||height!=frame.height||!opaqueTarget){
            const uint64_t pixels=uint64_t(frame.width)*frame.height;
            // Global pool, not a per-pixel K-buffer. An individual pixel may
            // consume the entire pool. The compositor retraces marked pixels.
            const uint32_t capacity=uint32_t(std::min<uint64_t>(pixels,8ull*1024*1024));
            auto texture=[&](nvrhi::Format format,bool rt,bool uav,const char* name){
                nvrhi::TextureDesc d;d.width=frame.width;d.height=frame.height;d.format=format;
                d.isRenderTarget=rt;d.isUAV=uav;d.debugName=name;d.keepInitialState=true;
                d.initialState=format==nvrhi::Format::D32?nvrhi::ResourceStates::DepthWrite:nvrhi::ResourceStates::ShaderResource;
                auto t=device->createTexture(d);
                if(!t)throw std::runtime_error(name);
                return t;
            };
            auto owners=texture(nvrhi::Format::RGBA32_UINT,true,true,"World visible primitives");
            auto weights=texture(nvrhi::Format::RG32_FLOAT,true,false,"World triangle weights");
            auto depth=texture(nvrhi::Format::D32,true,false,"World solid depth");
            auto lists=texture(nvrhi::Format::R32_UINT,false,true,"World partial heads");
            nvrhi::BufferDesc pool;pool.byteSize=uint64_t(capacity)*32;pool.structStride=32;pool.canHaveUAVs=true;
            pool.debugName="World partial surfaces";pool.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
            auto entries=device->createBuffer(pool);
            auto solid=device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(owners).addColorAttachment(weights).setDepthAttachment(depth));
            RTR_WORLD_LOG("visibility.allocate","inputSeq=%llu capacity=%u poolBytes=%llu poolValid=%d framebufferValid=%d",RtrWorldFault::U64(frame.sequence),capacity,
                RtrWorldFault::U64(pool.byteSize),int(bool(entries)),int(bool(solid)));
            if(!solid||!entries)throw std::runtime_error("World visibility attachment allocation failed");
            ids=std::move(owners);bary=std::move(weights);heads=std::move(lists);solidDepth=std::move(depth);
            layers=std::move(entries);opaqueTarget=std::move(solid);
            width=frame.width;height=frame.height;layerCapacity=capacity;
        }
        if(!allocator){
            nvrhi::BufferDesc d;d.byteSize=RtrWorldFault::Level()==2?TraceBytes:4;d.canHaveRawViews=true;d.canHaveUAVs=true;d.debugName="World fragment allocator";
            d.enableAutomaticStateTracking(nvrhi::ResourceStates::UnorderedAccess);allocator=device->createBuffer(d);
        }
        if(!camera){
            nvrhi::BufferDesc d;d.byteSize=256;d.isConstantBuffer=true;d.debugName="World display projection";
            d.enableAutomaticStateTracking(nvrhi::ResourceStates::ConstantBuffer);camera=device->createBuffer(d);
        }
        if(!allocator||!camera)throw std::runtime_error("World camera/allocator creation failed");
        sequence=frame.sequence;revision=frame.revision;
    }

    template<class Factory,class Scene,class Lighting>
    void Record(nvrhi::IDevice* device,Factory& factory,nvrhi::IBindingLayout* bindless,nvrhi::ICommandList* commands,
                const Scene& scene,const RtrWorldFrame& frame,const Lighting& lighting,nvrhi::ISampler* materialSampler){
        RtrWorldFault::Scope recording("visibility.record");
        const int detail=RtrWorldFault::Level();
        RTR_WORLD_LOG("visibility.input","inputSeq=%llu inputRev=%llu targetSeq=%llu targetRev=%llu output=%ux%u grid=%ux%u capacity=%u origin=%.9g,%.9g,%.9g queue=%d bindless=%p sampler=%p",
            RtrWorldFault::U64(frame.sequence),RtrWorldFault::U64(frame.revision),RtrWorldFault::U64(sequence),RtrWorldFault::U64(revision),
            width,height,frame.lightingWidth,frame.lightingHeight,layerCapacity,frame.origin[0],frame.origin[1],frame.origin[2],
            commands?int(commands->getDesc().queueType):-1,static_cast<void*>(bindless),static_cast<void*>(materialSampler));
        if(detail==2)for(unsigned i=0;i<16;i+=4)RtrWorldFault::Log("visibility.matrix","offset=%u values=%.9g,%.9g,%.9g,%.9g",
            i,frame.viewProjection[i],frame.viewProjection[i+1],frame.viewProjection[i+2],frame.viewProjection[i+3]);
        if(!commands||commands->getDesc().queueType!=nvrhi::CommandQueue::Graphics||!bindless
                ||frame.sequence!=sequence||frame.revision!=revision||width!=frame.width||height!=frame.height)
            throw std::logic_error("Invalid visibility production boundary");
        RtrWorldProgress("resolve-draws",sequence,revision);
        view.Resolve(scene,frame,lighting);
        RTR_WORLD_LOG("visibility.resolved","publication=%llu inputOwners=%zu slots=%zu draws=%zu layout=%d opaquePso=%d layersPso=%d",
            RtrWorldFault::U64(view.publication),frame.drawIds.size(),view.membership.size(),view.draws.size(),int(bool(layout)),int(bool(opaquePipeline)),int(bool(layerPipeline)));
        Prepare(device,factory,bindless);
        RTR_WORLD_LOG("visibility.prepared","layout=%d opaquePso=%d layersPso=%d",int(bool(layout)),int(bool(opaquePipeline)),int(bool(layerPipeline)));
        // Segment markers reuse the existing opt-in timestamp ring. Only level 2
        // enables the separate counter shader and non-blocking staging ring.
        RtrGpuProfile::Token segment{};
        auto mark=[&](const char* label,size_t index){
            if(segment.queue>=0)RtrGpuProfile::End(commands,segment);
            segment=label?RtrGpuProfile::Begin(commands,label,-1,index,view.publication):RtrGpuProfile::Token{};
            RtrWorldFault::Log("visibility.segment","name=%s index=%zu gpuSession=%llu gpuEvent=%llu armed=%d",label?label:"done",index,
                RtrWorldFault::U64(segment.session),RtrWorldFault::U64(segment.serial),int(segment.queue>=0));
        };
        if(detail)mark("VisibilityUpload",0);
        const size_t bytes=view.membership.size()*sizeof(uint32_t);
        if(!drawMask||drawMask->getDesc().byteSize<bytes){
            nvrhi::BufferDesc d;d.byteSize=(bytes+4095)&~size_t(4095);d.structStride=4;d.debugName="World camera membership";
            d.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);drawMask=device->createBuffer(d);
            if(!drawMask)throw std::runtime_error("World draw membership allocation failed");
        }
        commands->writeBuffer(drawMask,view.membership.data(),bytes);
        // The volume is a retained world resource, not a screen-space history.
        // A disabled field always publishes zero support, even after a world switch.
        constexpr auto side=RtrWorldFrame::Irradiance::Side;
        if(!irradiance){
            nvrhi::TextureDesc d;d.width=d.height=d.depth=side;d.dimension=nvrhi::TextureDimension::Texture3D;
            d.format=nvrhi::Format::RGBA8_UNORM;d.debugName="World diffuse irradiance";
            d.keepInitialState=true;d.initialState=nvrhi::ResourceStates::ShaderResource;
            irradiance=device->createTexture(d);
            if(!irradiance)throw std::runtime_error("Cannot allocate world irradiance volume");
            irradianceVersion=0;
        }
        irradianceOrigin={};
        surface=frame.surface;
        if(!bounceCells){
            nvrhi::BufferDesc d;d.structStride=4;d.byteSize=frame.nearby.size()*4100*4;d.debugName="Near diffuse properties";
            d.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);bounceCells=device->createBuffer(d);
            if(!bounceCells)throw std::runtime_error("Cannot allocate near diffuse properties");
            bounceVersions={};
        }
        bounceReady={};
        for(size_t i=0;i<frame.nearby.size();++i){
            const auto& brick=frame.nearby[i];if(!brick)continue;
            if(brick->version!=bounceVersions[i]){
                commands->writeBuffer(bounceCells,brick->words.data(),sizeof(brick->words),i*sizeof(brick->words));
                bounceVersions[i]=brick->version;
            }
            bounceReady[i>>5]|=1u<<(i&31);bounceReady[3]=1;
        }
        if(frame.field){
            if(irradianceVersion!=frame.field->version){
                commands->writeTexture(irradiance,0,0,frame.field->cells.data(),side*4,side*side*4);
                irradianceVersion=frame.field->version;
            }
            irradianceOrigin=frame.field->origin;
        }
        struct Projection {std::array<float,16> matrix;std::array<float,3> origin;uint32_t capacity;};
        static_assert(sizeof(Projection)==80);
        const Projection projection{frame.viewProjection,frame.origin,layerCapacity};
        commands->writeBuffer(camera,&projection,sizeof(projection));
        RTR_WORLD_LOG("visibility.clear","maskBytes=%zu projectionBytes=%zu depth=0 id=0xffffffff head=0xffffffff allocator=0",bytes,sizeof(projection));
        if(detail)mark("VisibilityClear",0);
        commands->clearDepthStencilTexture(solidDepth,nvrhi::AllSubresources,true,0,false,0);
        commands->clearTextureUInt(ids,nvrhi::AllSubresources,UINT32_MAX);
        commands->clearTextureFloat(bary,nvrhi::AllSubresources,nvrhi::Color(0));
        commands->clearTextureUInt(heads,nvrhi::AllSubresources,UINT32_MAX);
        commands->clearBufferUInt(allocator,0);
        if(detail)mark("VisibilityBindings",0);
        using B=nvrhi::BindingSetItem;
        nvrhi::BindingSetDesc set;
        set.bindings={B::ConstantBuffer(1,camera),B::PushConstants(2,16),B::StructuredBuffer_SRV(1,scene->GetInstanceBuffer()),
            B::StructuredBuffer_SRV(2,scene->GetGeometryBuffer()),B::StructuredBuffer_SRV(3,scene->GetMaterialBuffer()),
            B::StructuredBuffer_SRV(6,lighting.instances),B::StructuredBuffer_SRV(7,lighting.baselineCoordinates),
            B::StructuredBuffer_SRV(8,lighting.geometryBaselines),B::StructuredBuffer_SRV(12,lighting.surfaceMaterials),
            B::StructuredBuffer_SRV(13,lighting.surfaceIndices),B::Sampler(0,materialSampler)};
        for(uint32_t i=0;i<8;++i)set.bindings.push_back(B::Sampler(i+1,lighting.textureSamplers[i]));
        set.bindings.push_back(B::Texture_UAV(28,heads));set.bindings.push_back(B::StructuredBuffer_UAV(29,layers));
        set.bindings.push_back(B::RawBuffer_UAV(30,allocator));
        RTR_WORLD_LOG("visibility.bind","edge=begin layout=%d heads=%d layers=%d allocator=%d instances=%d materials=%d surfaceIndices=%d",
            int(bool(layout)),int(bool(heads)),int(bool(layers)),int(bool(allocator)),int(bool(lighting.instances)),int(bool(lighting.surfaceMaterials)),int(bool(lighting.surfaceIndices)));
        auto bindings=device->createBindingSet(set,layout);
        RTR_WORLD_LOG("visibility.bind","edge=end valid=%d",int(bool(bindings)));
        if(!bindings)throw std::runtime_error("World visibility inputs unavailable");
        nvrhi::GraphicsState state;
        state.viewport.addViewportAndScissorRect(nvrhi::Viewport(float(width),float(height)));
        state.bindings={bindings,scene->GetDescriptorTable()};
        state.framebuffer=opaqueTarget;
        size_t drawIndex=0,mixed=0,switches=0,groupMixed=0;
        RtrWorldFault::U64 groupVertices[2]{};
        RtrWorldFault::U64 vertices[2]{};
        const size_t groupSize=detail?std::max<size_t>(1,(view.draws.size()+7)/8):1;
        for(const auto& draw:view.draws){
            const auto& pipeline=draw.partial?layerPipeline:opaquePipeline;
            if(detail){
                if(drawIndex%groupSize==0)mark("VisibilityDrawGroup",drawIndex);
                groupMixed+=draw.partial;groupVertices[draw.partial]+=draw.vertices;
                mixed+=draw.partial;vertices[draw.partial]+=draw.vertices;
                switches+=state.pipeline!=pipeline.Get();
                if(detail==2)RtrWorldFault::Log("visibility.draw","index=%zu instance=%u geometry=%u flags=0x%x firstTri=%u vertices=%u partial=%d switch=%d",
                    drawIndex,draw.instance,draw.geometry,draw.flags,draw.firstTriangle,draw.vertices,int(draw.partial),int(state.pipeline!=pipeline.Get()));
                ++drawIndex;
            }
            if(state.pipeline!=pipeline.Get()){
                state.pipeline=pipeline;
                commands->setGraphicsState(state);
            }
            const uint32_t row[]={draw.instance,draw.geometry,draw.flags,draw.firstTriangle};
            commands->setPushConstants(row,sizeof(row));
            commands->draw(nvrhi::DrawArguments().setVertexCount(draw.vertices));
            if(detail&&(drawIndex%groupSize==0||drawIndex==view.draws.size())){
                RtrWorldFault::Log("visibility.group","event=%llu first=%zu endExclusive=%zu mixed=%zu opaqueVertices=%llu partialVertices=%llu",
                    RtrWorldFault::U64(segment.serial),((drawIndex-1)/groupSize)*groupSize,drawIndex,groupMixed,groupVertices[0],groupVertices[1]);
                groupMixed=0;groupVertices[0]=groupVertices[1]=0;
            }
        }
        if(detail)mark("VisibilityBarriers",drawIndex);
        RTR_WORLD_LOG("visibility.recorded","draws=%zu opaque=%zu partial=%zu opaqueVertices=%llu partialVertices=%llu switches=%zu groupSize=%zu layerCapacity=%u",
            drawIndex,drawIndex-mixed,mixed,vertices[0],vertices[1],switches,groupSize,layerCapacity);
        // All consumers share these same objects, never an imported GL copy.
        for(auto* texture:{ids.Get(),bary.Get(),heads.Get()})
            commands->setTextureState(texture,nvrhi::AllSubresources,nvrhi::ResourceStates::ShaderResource);
        commands->setBufferState(layers,nvrhi::ResourceStates::ShaderResource);
        commands->setBufferState(drawMask,nvrhi::ResourceStates::ShaderResource);
        commands->commitBarriers();
        if(detail)mark(nullptr,drawIndex);
        if(detail==2)TraceLayers(device,commands);
        RtrWorldProgress("visibility-recorded",sequence,revision);
    }
private:
    static constexpr uint32_t TraceBins=256,TraceFields=16,TraceBytes=4*(1+TraceBins*TraceFields);
    struct TraceSlot {
        nvrhi::BufferHandle staging;
        nvrhi::TimerQueryHandle done;
        uint64_t seq=0,rev=0;
        uint32_t capacity=0;
        bool pending=false;
    };
    std::array<TraceSlot,4> traceSlots{};
    void TraceLayers(nvrhi::IDevice* device,nvrhi::ICommandList* commands){
        using namespace RtrWorldFault;
        TraceSlot* freeSlot=nullptr;
        for(auto& s:traceSlots){
            if(s.pending&&device->pollTimerQuery(s.done)){
                const Frame identity(s.seq,s.rev);
                const auto* w=static_cast<const uint32_t*>(device->mapBuffer(s.staging,nvrhi::CpuAccessMode::Read));
                if(w){
                    U64 sums[TraceFields]{};
                    for(uint32_t bin=0;bin<TraceBins;++bin)for(uint32_t field=0;field<TraceFields;++field){
                        U64 v=w[1+bin*TraceFields+field];
                        if(field==8||field==11)sums[field]=std::max(sums[field],v);
                        else sums[field]+=v;
                    }
                    const auto used=w[0];
                    device->unmapBuffer(s.staging);
                    Log("layers.complete","capacity=%u used=%u backCulled=%llu zeroCoverage=%llu solid=%llu overflowFragments=%llu linked=%llu blockedByOverflow=%llu allocContended=%llu allocRetries=%llu allocMax=%llu headContended=%llu headRetries=%llu headMax=%llu overflowPixels=%llu nonemptyHead=%llu waveReservations=%llu waveClamps=%llu countsValid=%d",
                        s.capacity,used,sums[0],sums[1],sums[2],sums[3],sums[4],sums[5],sums[6],sums[7],sums[8],sums[9],sums[10],sums[11],sums[12],sums[13],
                        sums[14],sums[15],int(used<=s.capacity&&used==sums[4]+sums[5]&&sums[12]<=sums[3]&&sums[13]<=sums[4]
                            &&sums[14]<=used+sums[3]&&used+sums[3]<=128*sums[14]&&sums[15]<=sums[14]&&sums[15]<=sums[3]));
                }else Log("layers.missing","reason=map_failed");
                device->resetTimerQuery(s.done);s.pending=false;
            }
            if(!s.pending&&!freeSlot)freeSlot=&s;
        }
        if(!freeSlot){Log("layers.missing","reason=ring_full");return;}
        auto& s=*freeSlot;
        if(!s.staging){
            nvrhi::BufferDesc d;d.byteSize=TraceBytes;d.cpuAccess=nvrhi::CpuAccessMode::Read;
            d.initialState=nvrhi::ResourceStates::CopyDest;d.debugName="World diagnostic layer counters";
            s.staging=device->createBuffer(d);
        }
        if(!s.done)s.done=device->createTimerQuery();
        if(!s.staging||!s.done){Log("layers.missing","reason=allocation_failed");return;}
        s.seq=sequence;s.rev=revision;s.capacity=layerCapacity;
        commands->beginTimerQuery(s.done);
        commands->copyBuffer(s.staging,0,allocator,0,TraceBytes);
        commands->endTimerQuery(s.done);s.pending=true;
        Log("layers.pending","bytes=%u capacity=%u",TraceBytes,s.capacity);
    }
    RtrWorldSceneView view;
    nvrhi::TextureHandle solidDepth;
    nvrhi::BufferHandle camera,allocator;
    nvrhi::FramebufferHandle opaqueTarget;
    nvrhi::BindingLayoutHandle layout;
    nvrhi::GraphicsPipelineHandle opaquePipeline,layerPipeline;
    template<class Factory>
    void Prepare(nvrhi::IDevice* device,Factory& factory,nvrhi::IBindingLayout* bindless){
        if(opaquePipeline&&layerPipeline)return;
        RtrPipelineTiming prepare("visibility.prepare");
        using L=nvrhi::BindingLayoutItem;
        nvrhi::BindingLayoutDesc desc;desc.visibility=nvrhi::ShaderType::AllGraphics;
        desc.bindings={L::ConstantBuffer(1),L::PushConstants(2,16),L::StructuredBuffer_SRV(1),L::StructuredBuffer_SRV(2),
            L::StructuredBuffer_SRV(3),L::StructuredBuffer_SRV(6),L::StructuredBuffer_SRV(7),L::StructuredBuffer_SRV(8),
            L::StructuredBuffer_SRV(12),L::StructuredBuffer_SRV(13),L::Sampler(0)};
        for(uint32_t i=1;i<=8;++i)desc.bindings.push_back(L::Sampler(i));
        desc.bindings.push_back(L::Texture_UAV(28));desc.bindings.push_back(L::StructuredBuffer_UAV(29));desc.bindings.push_back(L::RawBuffer_UAV(30));
        nvrhi::BindingLayoutHandle nextLayout;
        {RtrPipelineTiming step("visibility.layout");nextLayout=device->createBindingLayout(desc);}
        nvrhi::GraphicsPipelineDesc p;
        nvrhi::ShaderHandle partial;
        {RtrPipelineTiming step("visibility.vertex_dxil");p.VS=factory.CreateShader("app/ProcessingPasses/RtrWorldVisibilityVS.hlsl","main",nullptr,nvrhi::ShaderType::Vertex);}
        {RtrPipelineTiming step("visibility.opaque_dxil");p.PS=factory.CreateShader("app/ProcessingPasses/RtrWorldVisibilityPS.hlsl","main",nullptr,nvrhi::ShaderType::Pixel);}
        const char* layerShader=RtrWorldFault::Level()==2?"app/ProcessingPasses/RtrTraceLayersPS.hlsl":"app/ProcessingPasses/RtrWorldLayersPS.hlsl";
        {RtrPipelineTiming step("visibility.layers_dxil");partial=factory.CreateShader(layerShader,"main",nullptr,nvrhi::ShaderType::Pixel);}
        RTR_WORLD_LOG("visibility.shaders","vs=%d opaque=%d partial=%d layerShader=%s",int(bool(p.VS)),int(bool(p.PS)),int(bool(partial)),layerShader);
        if(!nextLayout||!p.VS||!p.PS||!partial)throw std::runtime_error("Missing precompiled world visibility shaders");
        p.bindingLayouts={nextLayout,bindless};
        p.renderState.rasterState.setCullMode(nvrhi::RasterCullMode::None).setFrontCounterClockwise(true);
        p.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(true).setDepthFunc(nvrhi::ComparisonFunc::GreaterOrEqual);
        RtrWorldProgress("opaque-pso");
        nvrhi::GraphicsPipelineHandle solid,alpha;
        {RtrPipelineTiming step("visibility.opaque_pso");solid=device->createGraphicsPipeline(p,opaqueTarget);if(!solid)step.result("failed");}
        p.PS=partial;
        RtrWorldProgress("layers-pso");
        {RtrPipelineTiming step("visibility.layers_pso");alpha=device->createGraphicsPipeline(p,opaqueTarget);if(!alpha)step.result("failed");}
        RtrWorldProgress("visibility-ready");
        if(!solid||!alpha)throw std::runtime_error("World visibility pipeline creation failed");
        layout=std::move(nextLayout);opaquePipeline=std::move(solid);layerPipeline=std::move(alpha);
    }
};
