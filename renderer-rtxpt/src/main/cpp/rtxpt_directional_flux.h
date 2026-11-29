#pragma once
#include <vector>
#include "rtxpt_cached_bindings.h"
#include "rtxpt_directional_emission_tiles.h"
#include "rtxpt_directional_flux_grid.h"
#include "rtxpt_optical_triangle_emitters.h"

// Bridge-only transport. Receivers and the acceleration structure are borrowed
// from the lighting frame; none of the upstream path-tracer resources are used.
class RtrDirectionalFlux {
    static constexpr unsigned MaxJobs=2*rtr::optical::MaxDirectionalTiles;
    struct alignas(16) Job {
        dm::float4 originReach,stepXArea,stepY,direction,fluxPerArea;
        std::array<uint32_t,4> extentSeed{};
    };
    struct alignas(16) Parameters {
        dm::float4x4 worldToClip;
        dm::float4 scale,inverseScale;
        std::array<Job,MaxJobs> jobs{};
        std::array<uint32_t,4> finite{}; // source count, sample grid width, directional job count
        std::array<uint32_t,4> grid{}; // finest bin extent, resolve phase, column packing
    };
    static_assert(sizeof(Job)==96&&sizeof(Parameters)==128+MaxJobs*sizeof(Job));
    static constexpr uint32_t BinSlot=16,ExactBinSlot=17,EmitterSlot=16,ConstantSlot=1,IndirectSlot=1,SampleBudget=65536,MaxAxis=512;
    static constexpr uint32_t FluxSlices=3,GuideSlices=9;
    enum Pass : size_t { Directional,Finite,ReceiverGuide,MergeLevels,PassCount };
    nvrhi::BindingLayoutHandle layout;
    nvrhi::ComputePipelineHandle deposit,resolve;
    std::array<nvrhi::BufferHandle,PassCount> constants;
    nvrhi::BufferHandle emptyEmitterBuffer,emitterBuffer;
    std::array<RtrCachedBindings,PassCount> bindings;
    std::vector<rtr::optical::DirectionalEmissionBounds> projectedVolumes;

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

    void AddJobs(const float* directional,const float* color,std::span<const dm::box3> volumes,
            float epsilon,unsigned seed,Parameters& params,uint32_t& count,uint32_t& groups,
            std::array<double,3>& totalFlux){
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
        projectedVolumes.clear();
        for(const auto& bounds:volumes){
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
        std::array<rtr::optical::DirectionalEmissionBounds,rtr::optical::MaxDirectionalTiles> tiles;
        const unsigned tileCount=rtr::optical::PartitionDirectionalEmission(projectedVolumes,tiles);
        if(!tileCount)return;
        // Reserve half the budget equally so a distant or large optic cannot
        // starve a small disconnected one. Distribute the rest by sqrt(area).
        double weightSum=0;
        for(unsigned i=0;i<tileCount;++i)weightSum+=std::sqrt(tiles[i].Area());
        uint32_t remaining=SampleBudget;
        for(unsigned i=0;i<tileCount;++i){
            const auto& tile=tiles[i];
            const uint32_t budget=i+1==tileCount?remaining:std::min(remaining,uint32_t(
                .5*SampleBudget*(1./tileCount+std::sqrt(tile.Area())/weightSum)));
            remaining-=budget;
            const float spanX=tile.upper[0]-tile.lower[0],spanY=tile.upper[1]-tile.lower[1];
            auto axisSamples=[](double estimate){return uint32_t(std::clamp(estimate,8.,double(MaxAxis)));};
            const uint32_t nx=axisSamples(std::sqrt(double(budget)*spanX/spanY));
            const uint32_t ny=std::min(axisSamples(std::sqrt(double(budget)*spanY/spanX)),budget/nx);
            const auto origin=tile.lower[0]*axisX+tile.lower[1]*axisY+tile.lower[2]*direction;
            const float stepArea=(spanX/float(nx))*(spanY/float(ny));
            if(!ny||!std::isfinite(stepArea)||!(stepArea>0)||!dm::all(dm::isfinite(origin)))continue;
            auto& job=params.jobs[count++];
            groups+=((nx+7)/8)*((ny+7)/8);
            job.originReach=dm::float4(origin,1e20f);
            job.stepXArea=dm::float4(axisX*(spanX/float(nx)),stepArea);
            job.stepY=dm::float4(axisY*(spanY/float(ny)),0);
            job.direction=dm::float4(direction,0);
            job.fluxPerArea=dm::float4(flux,0);
            job.extentSeed={nx,ny,seed,groups};
            for(unsigned c=0;c<3;++c)totalFlux[c]+=double(flux[c])*stepArea*nx*ny;
        }
    }

public:
    nvrhi::TextureHandle bins,directionalBins,exactBins;
    RtrOpticalTriangleEmitters triangles;
    bool Prepared()const{return bool(deposit)&&bool(resolve);}
    static bool ValidBounds(const dm::box3& bounds){
        return !bounds.isempty()&&dm::all(dm::isfinite(bounds.m_mins))&&dm::all(dm::isfinite(bounds.m_maxs));
    }

    void Prepare(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,
            nvrhi::IBindingLayout* sourceLayout,nvrhi::IBindingLayout* bindless){
        if(Prepared())return;
        auto desc=*sourceLayout->getDesc();
        desc.bindings.push_back(nvrhi::BindingLayoutItem::ConstantBuffer(ConstantSlot));
        desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(BinSlot));
        desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(ExactBinSlot));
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

    void Dispatch(nvrhi::IDevice* device,nvrhi::ICommandList* command,nvrhi::IBindingSet* sceneTable,
            const nvrhi::BindingSetDesc& frameBindings,const float* words,std::span<const dm::box3> volumes,uint32_t width,uint32_t height,
            nvrhi::ITexture* finiteOutput=nullptr){
        const bool finite=finiteOutput!=nullptr;
        if(!Prepared()||(finite?triangles.Empty():volumes.empty()))return;
        Parameters params{};
        std::array<double,3> totalFlux{};
        uint32_t count=0,groups=0;
        constexpr uint32_t finiteAxis=RtrOpticalTriangleEmitters::SampleAxis;
        if(finite){
            params.finite={uint32_t(triangles.Rows().size()),finiteAxis,0,0};
            totalFlux=triangles.FluxBound();
        }else{
            AddJobs(words+44,words+48,volumes,words[58],0x45d9f3bu,params,count,groups,totalFlux);
            AddJobs(words+52,words+64,volumes,words[58],0x9e3779b9u,params,count,groups,totalFlux);
            if(!count)return;
            params.finite[2]=count;
        }
        const auto grid=rtr::optical::DirectionalIrradianceGrid(width,height,
            finite?RtrOpticalTriangleEmitters::SampleAxis*RtrOpticalTriangleEmitters::SampleAxis:SampleBudget);
        const auto packed=finite?grid:rtr::optical::DirectionalFluxPyramidExtent(grid);
        params.grid={grid.width,grid.height,0,!finite&&rtr::optical::DirectionalFluxPackColumns(grid)};
        dm::float4x4 inverseClip,cameraToWorld;
        std::memcpy(&inverseClip,words,64);std::memcpy(&cameraToWorld,words+16,64);
        params.worldToClip=dm::inverse(cameraToWorld*inverseClip);
        for(unsigned c=0;c<3;++c){
            // Budget an extra factor of two for floating point roundoff. This
            // bound assumes every sample for every source lands in one bin.
            int exponent=totalFlux[c]>0?std::ilogb(totalFlux[c])+1:0;
            const int shift=std::clamp(30-exponent,-126,126);
            if(totalFlux[c]*std::ldexp(1.,shift)>1073741824.)return;
            params.scale[c]=std::ldexp(1.f,shift);params.inverseScale[c]=std::ldexp(1.f,-shift);
        }
        // Local lights use the finest guide only. Directional emission cells
        // can project to a much wider footprint and need the coarser levels.
        auto& passBins=finite?bins:directionalBins;
        const uint32_t slices=GuideSlices+1; // One marker slice for tiles with exact deposits.
        if(!passBins||passBins->getDesc().width!=packed.width||passBins->getDesc().height!=packed.height||passBins->getDesc().arraySize!=slices){
            auto desc=nvrhi::TextureDesc().setDimension(nvrhi::TextureDimension::Texture2DArray).setArraySize(slices)
                .setWidth(packed.width).setHeight(packed.height).setFormat(nvrhi::Format::R32_UINT).setIsUAV(true)
                .setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true);
            desc.debugName=finite?"Finite optical flux bins":"Directional optical flux bins";
            passBins=device->createTexture(desc);
            if(!passBins)throw std::runtime_error("Could not allocate optical flux bins");
        }
        if(!exactBins||exactBins->getDesc().width!=width||exactBins->getDesc().height!=height){
            auto desc=nvrhi::TextureDesc().setDimension(nvrhi::TextureDimension::Texture2DArray).setArraySize(FluxSlices)
                .setWidth(width).setHeight(height).setFormat(nvrhi::Format::R32_UINT).setIsUAV(true)
                .setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true);
            desc.debugName="Exact optical flux on receivers missed by the guide";
            exactBins=device->createTexture(desc);
            if(!exactBins)throw std::runtime_error("Could not allocate exact optical flux bins");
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
        desc.bindings.push_back(nvrhi::BindingSetItem::ConstantBuffer(ConstantSlot,constants[pass]));
        desc.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(BinSlot,passBins));
        desc.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(ExactBinSlot,exactBins));
        desc.bindings.push_back(nvrhi::BindingSetItem::StructuredBuffer_SRV(EmitterSlot,finite?emitterBuffer:emptyEmitterBuffer));
        auto set=bindings[pass].Get(device,desc,layout);
        const auto scope=RtrGpuProfile::Begin(command,finite?"FiniteOpticalFlux":"DirectionalOpticalFlux",-1);
        command->writeBuffer(constants[pass],&params,sizeof(params));
        command->clearTextureUInt(passBins,nvrhi::TextureSubresourceSet(0,1,0,FluxSlices),0);
        command->clearTextureUInt(exactBins,nvrhi::AllSubresources,0);
        {
            params.grid[2]=1;
            command->writeBuffer(constants[ReceiverGuide],&params,sizeof(params));
            desc.bindings[constantIndex]=nvrhi::BindingSetItem::ConstantBuffer(ConstantSlot,constants[ReceiverGuide]);
            auto guide=bindings[ReceiverGuide].Get(device,desc,layout);
            nvrhi::ComputeState state;state.pipeline=resolve;state.bindings={guide,sceneTable};
            command->setTextureState(passBins,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
            command->setComputeState(state);command->dispatch((packed.width+7)/8,(packed.height+7)/8);
        }
        nvrhi::ComputeState state;state.pipeline=deposit;state.bindings={set,sceneTable};
        command->setTextureState(passBins,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
        command->setTextureState(exactBins,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
        command->setComputeState(state);
        if(finite)command->dispatch((finiteAxis+7)/8,(finiteAxis+7)/8);
        else command->dispatch(groups,1);
        // The two passes share a binding set, but the resolve reads other
        // workgroups' atomic writes. Order the bins even when bindings are cached.
        command->setTextureState(passBins,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
        command->setTextureState(exactBins,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
        if(!finite){
            // Merge at bin resolution so the output pixels do not sample
            // the entire pyramid, and only illuminated receivers need a ray.
            params.grid[2]=2;
            command->writeBuffer(constants[MergeLevels],&params,sizeof(params));
            desc.bindings[constantIndex]=nvrhi::BindingSetItem::ConstantBuffer(ConstantSlot,constants[MergeLevels]);
            auto merge=bindings[MergeLevels].Get(device,desc,layout);
            nvrhi::ComputeState mergeState;mergeState.pipeline=resolve;mergeState.bindings={merge,sceneTable};
            command->setComputeState(mergeState);command->dispatch((grid.width+7)/8,(grid.height+7)/8);
            command->setTextureState(passBins,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
        }
        if(finite)command->setTextureState(finiteOutput,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
        state.pipeline=resolve;command->setComputeState(state);command->dispatch((width+7)/8,(height+7)/8);
        RtrGpuProfile::End(command,scope);
    }
};
