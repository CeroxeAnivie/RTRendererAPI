#pragma once
#include <bit>
#include <cstring>
#include <vector>
#include "rtxpt_cached_bindings.h"
#include "RtrLightingBudget.h"
#include <cstdlib>
#include <cstring>
#include "rtxpt_directional_emission_tiles.h"
#include "rtxpt_directional_medium_bounds.h"
#include "rtxpt_directional_flux_grid.h"
#include "rtxpt_optical_triangle_emitters.h"

// Bridge-only transport. Receivers and the acceleration structure are borrowed
// from the lighting frame; none of the upstream path-tracer resources are used.
class RtrDirectionalFlux {
    static constexpr unsigned MaxJobs=2*rtr::optical::MaxDirectionalTiles;
    struct alignas(16) Job {
        dm::float4 originReach,stepXArea,stepY,direction,fluxPerArea;
        std::array<uint32_t,4> extentSeed{};
        std::array<int32_t,4> lattice{};
    };
    // One conservative 64x64 bitmap for each light projection and each
    // axis-aligned normal probe. A zero bit proves a miss, never a hit.
    struct alignas(16) Projection {
        dm::float4 u,v; // axis.xyz, minimum
        dm::float4 scale=dm::float4(0.f); // reciprocal cell size, enabled, padding
        std::array<uint32_t,128> bits{};
    };
    static_assert(sizeof(Projection)==560);
    using FineMask=std::array<uint32_t,256*256/32>;
    struct alignas(16) Parameters {
        dm::float4x4 worldToClip;
        dm::float4 scale,inverseScale;
        std::array<Job,MaxJobs> jobs{};
        std::array<uint32_t,4> finite{}; // finite emitter count, finite grid width, directional job count, resolve flags and first source's job count
        std::array<uint32_t,4> grid{}; // finest bin extent, resolve phase, column packing
        std::array<Projection,5> coverage{};
        std::array<FineMask,2> fine{};
    };
    static_assert(sizeof(Job)==112&&sizeof(Parameters)==128+MaxJobs*sizeof(Job)+5*sizeof(Projection)+2*sizeof(FineMask));
    static_assert(sizeof(Parameters)<=65536);
    static constexpr uint32_t BinSlot=16,ExactBinSlot=17,GuideSlot=18,EmitterSlot=16,ConstantSlot=1,IndirectSlot=1;
    // The light-space lattice controls launched paths. The receiver grid has
    // a separate screen-space budget so changing path density preserves edges.
    static constexpr uint32_t DirectionalPathBudget=65536,ReceiverGuideBudget=65536;
    static constexpr uint32_t FluxSlices=3,BinSlices=4,GuideSlices=6;
    enum Pass : size_t { Directional,Finite,ReceiverGuide,MergeLevels,PassCount };
    nvrhi::BindingLayoutHandle layout;
    nvrhi::ComputePipelineHandle deposit,resolve;
    nvrhi::ComputePipelineHandle worldDeposit,worldResolve;
    nvrhi::ComputePipelineHandle auditDeposit,auditResolve;
    std::array<nvrhi::BufferHandle,PassCount> constants;
    nvrhi::BufferHandle emptyEmitterBuffer,emitterBuffer;
    std::array<RtrCachedBindings,PassCount> bindings;
    std::vector<rtr::optical::DirectionalEmissionBounds> projectedVolumes,snappedVolumes;
    struct Aperture {
        std::array<rtr::optical::DirectionalEmissionBounds,rtr::optical::MaxDirectionalTiles> tiles{};
        rtr::optical::DirectionalEmissionGrid lattice;
        Projection coverage{};
        FineMask fine{};
        std::array<float,3> direction{};
        uint64_t mediumRevision=0;
        uint32_t epsilonBits=0,pathBudget=0;
        bool ready=false;
    };
    std::array<Aperture,2> apertures;
    std::array<Projection,3> normalCoverage{};
    uint64_t normalRevision=~uint64_t(0);

    static Projection Project(const rtr::optical::DirectionalMediumBounds& media,dm::float3 u,dm::float3 v,FineMask* fine=nullptr){
        Projection out{};
        if(fine)fine->fill(0);
        auto bounds=dm::box3::empty();
        for(const auto& row:media.Rows())bounds|=row.bounds;
        if(!rtr::optical::ValidDirectionalMediumBounds(bounds))return out;
        const auto axisBounds=[](const dm::box3& b,dm::float3 axis){
            const float p=dm::dot(b.center(),axis);
            const float extent=dm::dot(b.diagonal()*.5f,dm::abs(axis));
            return dm::float2(p-extent,p+extent);
        };
        const auto x=axisBounds(bounds,u),y=axisBounds(bounds,v);
        const float pad=std::max(1.e-5f,3.1e-5f*(dm::length(bounds.center())+dm::length(bounds.diagonal())));
        const float sx=64.f/(x.y-x.x+4*pad),sy=64.f/(y.y-y.x+4*pad);
        if(!(sx>0&&sy>0&&std::isfinite(sx+sy+pad)))return out;
        out.u=dm::float4(u,x.x-2*pad);out.v=dm::float4(v,y.x-2*pad);
        out.scale=dm::float4(sx,sy,1.f,pad);
        const auto raster=[&](const dm::box3& box){
            const auto a=axisBounds(box,u),b=axisBounds(box,v);
            if(!dm::all(dm::isfinite(a))||!dm::all(dm::isfinite(b)))return false;
            const auto mark=[&](auto& bits,unsigned side){
                const auto cell=[&](float p){return unsigned(std::clamp(p*float(side/64),0.f,float(side-1)));};
                const unsigned x0=cell((a.x-out.u.w-pad)*sx),x1=cell((a.y-out.u.w+pad)*sx);
                const unsigned y0=cell((b.x-out.v.w-pad)*sy),y1=cell((b.y-out.v.w+pad)*sy);
                for(unsigned j=y0;j<=y1;++j)for(unsigned word=x0/32;word<=x1/32;++word){
                    const unsigned first=word==x0/32?x0%32:0,last=word==x1/32?x1%32:31;
                    bits[j*(side/32)+word]|=(~0u<<first)&(~0u>>(31-last));
                }
            };
            mark(out.bits,64);if(fine)mark(*fine,256);
            return true;
        };
        for(const auto& row:media.Rows()){
            if(row.parts.empty()){if(!raster(row.bounds))return Projection{};}
            else for(const auto& box:row.parts)if(!raster(box))return Projection{};
        }
        return out;
    }

    static nvrhi::BufferHandle MakeEmitterBuffer(nvrhi::IDevice* device,size_t rows){
        nvrhi::BufferDesc desc;
        desc.structStride=sizeof(RtrOpticalTriangleEmitters::Row);
        desc.byteSize=rows*desc.structStride;
        desc.initialState=nvrhi::ResourceStates::ShaderResource;desc.keepInitialState=true;
        desc.debugName="Optical triangle emitter samples";
        auto buffer=device->createBuffer(desc);
        if(!buffer)throw std::runtime_error("Could not allocate optical triangle emitter samples");
        return buffer;
    }

    void AddJobs(Aperture& aperture,const float* directional,const float* color,
            const rtr::optical::DirectionalMediumBounds& media,
            float epsilon,unsigned seed,Parameters& params,uint32_t& count,uint32_t& groups,
            std::array<double,3>& totalFlux,uint32_t pathBudget){
        const auto toward=dm::float3(directional[0],directional[1],directional[2]);
        const float len=dm::length(toward);
        if(!(len>0&&std::isfinite(len)&&directional[3]>0))return;
        const dm::float3 flux(
            std::max(0.f,color[0])*directional[3],std::max(0.f,color[1])*directional[3],
            std::max(0.f,color[2])*directional[3]);
        if(!dm::any(flux>0.f))return;
        const auto direction=toward*(-1.f/len);
        const auto axisX=dm::normalize(dm::cross(direction,std::abs(direction.y)<.9f?dm::float3(0,1,0):dm::float3(1,0,0)));
        const auto axisY=dm::cross(direction,axisX);
        const std::array axes={axisX,axisY,direction};
        const auto epsilonBits=std::bit_cast<uint32_t>(epsilon);
        if(!aperture.ready||aperture.pathBudget!=pathBudget||aperture.mediumRevision!=media.Revision()||aperture.epsilonBits!=epsilonBits
            ||std::memcmp(directional,aperture.direction.data(),3*sizeof(float))!=0){
            aperture.coverage=Project(media,axisX,axisY,&aperture.fine);
            projectedVolumes.clear();
            {
                RtrDiagnostics::Scope projectionScope(RtrDiagnostics::LightingDirectionalProjection,media.Rows().size(),0,2);
                for(const auto& row:media.Rows()){
                    const auto& bounds=row.bounds;
                    const auto center=bounds.center(),half=bounds.diagonal()*.5f;
                    const float padding=std::max(4*epsilon,dm::length(center)*1.9073486e-6f);
                    rtr::optical::DirectionalEmissionBounds projected;
                    for(unsigned i=0;i<axes.size();++i){
                        const float p=dm::dot(center,axes[i]),radius=dm::dot(half,dm::abs(axes[i]))+padding;
                        projected.lower[i]=p-radius;projected.upper[i]=p+radius;
                    }
                    if(std::ranges::all_of(projected.lower,[](float x){return std::isfinite(x);})&&
                        std::ranges::all_of(projected.upper,[](float x){return std::isfinite(x);})&&projected.Area()>0)
                        projectedVolumes.push_back(projected);
                }
            }
            {
                RtrDiagnostics::Scope gridScope(RtrDiagnostics::LightingDirectionalGrid,projectedVolumes.size(),0,2);
                aperture.ready=false;
                aperture.lattice=rtr::optical::BuildDirectionalEmissionGrid(projectedVolumes,snappedVolumes,aperture.tiles,pathBudget);
                const float area=aperture.lattice.spacing*aperture.lattice.spacing;
                if(pathBudget!=DirectionalPathBudget&&!projectedVolumes.empty()&&
                        (!aperture.lattice.tileCount||!(std::isfinite(area)&&area>0)))
                    aperture.lattice=rtr::optical::BuildDirectionalEmissionGrid(projectedVolumes,snappedVolumes,aperture.tiles,DirectionalPathBudget);
                aperture.pathBudget=pathBudget;
            }
            std::memcpy(aperture.direction.data(),directional,3*sizeof(float));
            aperture.mediumRevision=media.Revision();
            aperture.epsilonBits=epsilonBits;
            aperture.ready=true;
        }
        const auto& lattice=aperture.lattice;
        const float stepArea=lattice.spacing*lattice.spacing;
        if(!(std::isfinite(stepArea)&&stepArea>0))return;
        {
            RtrDiagnostics::Scope jobsScope(RtrDiagnostics::LightingDirectionalJobs,lattice.tileCount,0,2);
            for(const auto& tile:std::span(aperture.tiles).first(lattice.tileCount)){
                const uint32_t nx=uint32_t(tile.upper[0]-tile.lower[0]);
                const uint32_t ny=uint32_t(tile.upper[1]-tile.lower[1]);
                const auto origin=tile.lower[2]*direction;
                auto& job=params.jobs[count++];
                groups+=((nx+7)/8)*((ny+7)/8);
                job.originReach=dm::float4(origin,1e20f);
                job.stepXArea=dm::float4(axisX*lattice.spacing,stepArea);
                job.stepY=dm::float4(axisY*lattice.spacing,0);
                job.direction=dm::float4(direction,0);
                job.fluxPerArea=dm::float4(flux,0);
                job.extentSeed={nx,ny,seed,groups};
                job.lattice={int32_t(tile.lower[0]),int32_t(tile.lower[1]),0,0};
                for(unsigned c=0;c<3;++c)totalFlux[c]+=double(flux[c])*stepArea*nx*ny;
            }
        }
    }

public:
    nvrhi::TextureHandle bins,directionalBins,exactBins,receiverGuide;
    RtrOpticalTriangleEmitters triangles;
    bool Prepared()const{return bool(deposit)&&bool(resolve);}

    void Prepare(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,
            nvrhi::IBindingLayout* sourceLayout,nvrhi::IBindingLayout* bindless){
        if(Prepared())return;
        auto desc=*sourceLayout->getDesc();
        desc.bindings.push_back(nvrhi::BindingLayoutItem::ConstantBuffer(ConstantSlot));
        desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(BinSlot));
        desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(ExactBinSlot));
        desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(GuideSlot));
        desc.bindings.push_back(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(EmitterSlot));
        auto nextLayout=device->createBindingLayout(desc);
        if(!nextLayout)throw std::runtime_error("Could not allocate directional flux binding layout");
        auto pipeline=[&](const char* path){
            nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={nextLayout,bindless};
            pso.CS=factory.CreateShader(path,"main",nullptr,nvrhi::ShaderType::Compute);
            if(!pso.CS)throw std::runtime_error(std::string("Missing precompiled directional flux shader: ")+path);
            auto result=device->createComputePipeline(pso);
            if(!result)throw std::runtime_error(std::string("Could not prepare directional flux pipeline: ")+path);
            return result;
        };
        auto nextDeposit=pipeline("app/ProcessingPasses/RtrNativeFluxDeposit.hlsl");
        auto nextResolve=pipeline("app/ProcessingPasses/RtrNativeFluxResolve.hlsl");
        nvrhi::BufferDesc cb;cb.byteSize=sizeof(Parameters);cb.isConstantBuffer=true;
        cb.initialState=nvrhi::ResourceStates::ConstantBuffer;cb.keepInitialState=true;cb.debugName="Directional flux parameters";
        std::array<nvrhi::BufferHandle,PassCount> nextConstants;
        for(auto& parameters:nextConstants){
            parameters=device->createBuffer(cb);
            if(!parameters)throw std::runtime_error("Could not allocate directional flux constants");
        }
        emptyEmitterBuffer=MakeEmitterBuffer(device,1);
        layout=std::move(nextLayout);deposit=std::move(nextDeposit);resolve=std::move(nextResolve);
        constants=std::move(nextConstants);
    }

    void RetireBindingFor(const nvrhi::IBuffer* buffer,const nvrhi::ITexture* texture,std::vector<nvrhi::BindingSetHandle>& retired){
        for(auto& cached:bindings)if(cached.value)for(const auto& item:cached.value->getDesc()->bindings)
            if((buffer&&item.resourceHandle==buffer)||(texture&&item.resourceHandle==texture)){
                retired.push_back(std::move(cached.value));break;
            }
    }

    void PrepareWorld(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,
            nvrhi::IBindingLayout* sourceLayout,nvrhi::IBindingLayout* bindless,nvrhi::IBindingLayout* world,bool audit=false){
        Prepare(device,factory,sourceLayout,bindless);
        if(audit?(auditDeposit&&auditResolve):(worldDeposit&&worldResolve))return;
        // Warm diagnostic pipelines before the supervisor attaches profilers.
        // No first-use driver work belongs in an instrumented frame.
        if(!audit){
            const char* path=std::getenv("RTR_WORLD_AUDIT_PROFILE");
            if(path&&*path)PrepareWorld(device,factory,sourceLayout,bindless,world,true);
        }
        const auto create=[&](const char* path){
            nvrhi::ComputePipelineDesc p;p.bindingLayouts={layout,bindless,world};
            p.CS=factory.CreateShader(path,"main",nullptr,nvrhi::ShaderType::Compute);
            if(!p.CS)throw std::runtime_error("Missing precompiled native world optical flux shader");
            if(audit){std::fprintf(stderr,"WORLD_AUDIT_PSO begin %s\n",path);std::fflush(stderr);}
            auto pipeline=device->createComputePipeline(p);
            if(audit){std::fprintf(stderr,"WORLD_AUDIT_PSO end %s\n",path);std::fflush(stderr);}
            if(!pipeline)throw std::runtime_error("Could not prepare native world optical flux pipeline");
            return pipeline;
        };
        if(audit){auditDeposit=create("app/ProcessingPasses/RtrAuditFluxDeposit.hlsl");auditResolve=create("app/ProcessingPasses/RtrAuditFluxResolve.hlsl");}
        else{worldDeposit=create("app/ProcessingPasses/RtrWorldFluxDeposit.hlsl");worldResolve=create("app/ProcessingPasses/RtrWorldFluxResolve.hlsl");}
    }

    // True when the current camera and TLAS have populated the finest receiver level.
    bool Dispatch(nvrhi::IDevice* device,nvrhi::ICommandList* command,nvrhi::IBindingSet* sceneTable,
            const nvrhi::BindingSetDesc& frameBindings,const float* words,const rtr::optical::DirectionalMediumBounds* media,uint32_t width,uint32_t height,
            bool materialIndependent,nvrhi::ITexture* finiteOutput=nullptr,bool finestGuideReady=false,
            uint32_t viewportWidth=0,uint32_t viewportHeight=0,uint32_t diagnosticFlags=0,nvrhi::IBindingSet* world=nullptr,bool audit=false,
            bool boundsComplete=false){
        const auto& activeResolve=world?(audit?auditResolve:worldResolve):resolve;
        const auto& activeDeposit=world?(audit?auditDeposit:worldDeposit):deposit;
        const bool finite=finiteOutput!=nullptr;
        if(!Prepared()||(finite?triangles.Empty():!media||media->Rows().empty()))return false;
        Parameters params{};
        std::array<double,3> totalFlux{};
        uint32_t count=0,groups=0;
        constexpr uint32_t finiteAxis=RtrOpticalTriangleEmitters::SampleAxis;
        static const bool adapt=[] {const char* v=std::getenv("RTR_RTXPT_FOOTPRINT_FLUX");return v&&std::strcmp(v,"1")==0;}();
        const auto pathBudget=adapt&&!finite?rtr::lightingBudget::EmissionBudget(width,height,viewportWidth,viewportHeight,
                DirectionalPathBudget,rtr::optical::MaxDirectionalTiles):DirectionalPathBudget;
        if(finite){
            params.finite={uint32_t(triangles.Rows().size()),finiteAxis,0,0};
            totalFlux=triangles.FluxBound();
        }else{
            params.finite[1]=diagnosticFlags; // only triangle emitters use the finite axis
            AddJobs(apertures[0],words+44,words+48,*media,words[58],0x45d9f3bu,params,count,groups,totalFlux,pathBudget);
            params.finite[3]=count<<1;
            AddJobs(apertures[1],words+52,words+64,*media,words[58],0x9e3779b9u,params,count,groups,totalFlux,pathBudget);
            if(!count)return false;
            params.finite[2]=count;
            // A missing transform or bound cannot serve as negative evidence.
            // Disabled maps leave all original queries enabled.
            if(world&&boundsComplete){
                if(normalRevision!=media->Revision()){
                    const dm::float3 x(1,0,0),y(0,1,0),z(0,0,1);
                    normalCoverage={Project(*media,y,z),Project(*media,z,x),Project(*media,x,y)};
                    normalRevision=media->Revision();
                }
                params.coverage={apertures[0].coverage,apertures[1].coverage,
                    normalCoverage[0],normalCoverage[1],normalCoverage[2]};
                params.fine={apertures[0].fine,apertures[1].fine};
            }
        }
        if(materialIndependent)params.finite[3]|=1u;
        rtr::optical::DirectionalFluxGrid grid,packed;
        {
            RtrDiagnostics::Scope setupScope(RtrDiagnostics::LightingDirectionalFrameSetup,2,0,2);
            grid=rtr::optical::DirectionalIrradianceGrid(width,height,ReceiverGuideBudget);
            packed=finite?grid:rtr::optical::DirectionalFluxPyramidExtent(grid);
            params.grid={grid.width,grid.height,0,!finite&&rtr::optical::DirectionalFluxPackColumns(grid)};
            dm::float4x4 inverseClip,cameraToWorld;
            std::memcpy(&inverseClip,words,64);std::memcpy(&cameraToWorld,words+16,64);
            params.worldToClip=dm::inverse(cameraToWorld*inverseClip);
            for(unsigned c=0;c<3;++c){
                // Budget an extra factor of two for floating point roundoff. This
                // bound assumes every sample for every source lands in one bin.
                int exponent=totalFlux[c]>0?std::ilogb(totalFlux[c])+1:0;
                const int shift=std::clamp(30-exponent,-126,126);
                if(totalFlux[c]*std::ldexp(1.,shift)>1073741824.)return false;
                params.scale[c]=std::ldexp(1.f,shift);params.inverseScale[c]=std::ldexp(1.f,-shift);
            }
        }
        // Local lights use the finest guide only. Directional emission cells
        // can project to a much wider footprint and need the coarser levels.
        auto& passBins=finite?bins:directionalBins;
        {
            RtrDiagnostics::Scope resourceScope(RtrDiagnostics::LightingDirectionalResources,2,0,2);
            if(!passBins||passBins->getDesc().width!=packed.width||passBins->getDesc().height!=packed.height){
                auto desc=nvrhi::TextureDesc().setDimension(nvrhi::TextureDimension::Texture2DArray).setArraySize(BinSlices)
                    .setWidth(packed.width).setHeight(packed.height).setFormat(nvrhi::Format::R32_UINT).setIsUAV(true)
                    .setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true);
                desc.debugName=finite?"Finite optical flux bins":"Directional optical flux bins";
                passBins=device->createTexture(desc);
                if(!passBins)throw std::runtime_error("Could not allocate optical flux bins");
            }
            if(!receiverGuide){
                const auto guideExtent=rtr::optical::DirectionalFluxPyramidExtent(grid);
                auto desc=nvrhi::TextureDesc().setDimension(nvrhi::TextureDimension::Texture2DArray).setArraySize(GuideSlices)
                    .setWidth(guideExtent.width).setHeight(guideExtent.height).setFormat(nvrhi::Format::R32_UINT).setIsUAV(true)
                    .setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true);
                desc.debugName="Optical flux receiver guide";
                receiverGuide=device->createTexture(desc);
                if(!receiverGuide)throw std::runtime_error("Could not allocate optical flux receiver guide");
            }
            if(!exactBins||exactBins->getDesc().width!=width||exactBins->getDesc().height!=height){
                auto desc=nvrhi::TextureDesc().setDimension(nvrhi::TextureDimension::Texture2DArray).setArraySize(FluxSlices)
                    .setWidth(width).setHeight(height).setFormat(nvrhi::Format::R32_UINT).setIsUAV(true)
                    .setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true);
                desc.debugName="Exact optical flux on receivers missed by the guide";
                exactBins=device->createTexture(desc);
                if(!exactBins)throw std::runtime_error("Could not allocate exact optical flux bins");
            }
        }
        auto desc=frameBindings;
        if(finite){
            const auto& rows=triangles.Rows();
            const size_t bytes=rows.size()*sizeof(rows[0]);
            const bool grow=!emitterBuffer||emitterBuffer->getDesc().byteSize<bytes;
            if(grow)emitterBuffer=MakeEmitterBuffer(device,rows.size());
            if(grow||triangles.NeedsUpload()){
                command->writeBuffer(emitterBuffer,rows.data(),bytes);
                triangles.Uploaded();
            }
            for(auto& item:desc.bindings)if(item.slot==IndirectSlot&&item.type==nvrhi::ResourceType::Texture_UAV){
                item=nvrhi::BindingSetItem::Texture_UAV(IndirectSlot,finiteOutput);break;
            }
        }
        const size_t constantIndex=desc.bindings.size();
        const auto pass=finite?Finite:Directional;
        nvrhi::BindingSetHandle set;
        {
            RtrDiagnostics::Scope bindingScope(RtrDiagnostics::LightingDirectionalBindings,desc.bindings.size(),0,2);
            desc.bindings.push_back(nvrhi::BindingSetItem::ConstantBuffer(ConstantSlot,constants[pass]));
            desc.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(BinSlot,passBins));
            desc.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(ExactBinSlot,exactBins));
            desc.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(GuideSlot,receiverGuide));
            desc.bindings.push_back(nvrhi::BindingSetItem::StructuredBuffer_SRV(EmitterSlot,finite?emitterBuffer:emptyEmitterBuffer));
            set=bindings[pass].Get(device,desc,layout);
        }
        const auto scope=RtrGpuProfile::Begin(command,finite?"FiniteOpticalFlux":"DirectionalOpticalFlux",-1,
                finite?finiteAxis*finiteAxis:groups,finite?0:pathBudget,diagnosticFlags);
        {
            RtrGpuProfile::Stage clear(command,scope,finite?"FiniteFluxClear":"DirectionalFluxClear",
                    4ull*(uint64_t(packed.width)*packed.height*BinSlices+uint64_t(width)*height*FluxSlices));
            command->writeBuffer(constants[pass],&params,sizeof(params));
            command->clearTextureUInt(passBins,nvrhi::AllSubresources,0);
            command->clearTextureUInt(exactBins,nvrhi::AllSubresources,0);
        }
        // The directional pyramid starts at (0,0), with the same finest rays as the finite pass.
        if(!finite||!finestGuideReady){
            RtrDiagnostics::Scope guideScope(RtrDiagnostics::LightingDirectionalGuideRecord,1,0,2);
            const auto guideScopeGpu=RtrGpuProfile::Begin(command,"OpticalFluxReceiverGuide",-1);
            params.grid[2]=1;
            command->writeBuffer(constants[ReceiverGuide],&params,sizeof(params));
            desc.bindings[constantIndex]=nvrhi::BindingSetItem::ConstantBuffer(ConstantSlot,constants[ReceiverGuide]);
            auto guide=bindings[ReceiverGuide].Get(device,desc,layout);
            nvrhi::ComputeState state;state.pipeline=activeResolve;state.bindings={guide,sceneTable};
            if(world)state.bindings.push_back(world);
            command->setTextureState(receiverGuide,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
            command->setComputeState(state);command->dispatch((packed.width+7)/8,(packed.height+7)/8);
            RtrGpuProfile::End(command,guideScopeGpu);
        }
        nvrhi::ComputeState state;
        {
            RtrDiagnostics::Scope depositScope(RtrDiagnostics::LightingDirectionalDepositRecord,groups,0,2);
            RtrGpuProfile::Stage depositGpu(command,scope,finite?"FiniteFluxDeposit":"DirectionalFluxDeposit",
                    finite?finiteAxis*finiteAxis:uint64_t(groups)*64,count);
            state.pipeline=activeDeposit;state.bindings={set,sceneTable};
            if(world)state.bindings.push_back(world);
            command->setTextureState(passBins,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
            command->setTextureState(exactBins,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
            command->setTextureState(receiverGuide,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
            command->setComputeState(state);
            if(finite)command->dispatch((finiteAxis+7)/8,(finiteAxis+7)/8);
            else command->dispatch(groups,1);
        }
        // The two passes share a binding set, but the resolve reads other
        // workgroups' atomic writes. Order the bins even when bindings are cached.
        command->setTextureState(passBins,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
        command->setTextureState(exactBins,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
        if(!finite){
            RtrDiagnostics::Scope mergeScope(RtrDiagnostics::LightingDirectionalMergeRecord,grid.width,0,2);
            RtrGpuProfile::Stage mergeGpu(command,scope,"DirectionalFluxMerge",uint64_t(grid.width)*grid.height);
            // Merge at bin resolution so the output pixels do not sample
            // the entire pyramid, and only illuminated receivers need a ray.
            params.grid[2]=2;
            command->writeBuffer(constants[MergeLevels],&params,sizeof(params));
            desc.bindings[constantIndex]=nvrhi::BindingSetItem::ConstantBuffer(ConstantSlot,constants[MergeLevels]);
            auto merge=bindings[MergeLevels].Get(device,desc,layout);
            nvrhi::ComputeState mergeState;mergeState.pipeline=activeResolve;mergeState.bindings={merge,sceneTable};
            if(world)mergeState.bindings.push_back(world);
            command->setComputeState(mergeState);command->dispatch((grid.width+7)/8,(grid.height+7)/8);
            command->setTextureState(passBins,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
        }
        if(finite)command->setTextureState(finiteOutput,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
        {
            RtrDiagnostics::Scope resolveScope(RtrDiagnostics::LightingDirectionalResolveRecord,width,0,2);
            RtrGpuProfile::Stage resolveGpu(command,scope,finite?"FiniteFluxResolve":"DirectionalFluxResolve",uint64_t(width)*height);
            state.pipeline=activeResolve;command->setComputeState(state);command->dispatch((width+7)/8,(height+7)/8);
        }
        RtrGpuProfile::End(command,scope);
        return true;
    }
};
