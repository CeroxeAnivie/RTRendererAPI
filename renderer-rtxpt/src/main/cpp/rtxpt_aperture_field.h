#pragma once
#include "RtrApertureGrid.h"
// Only committed local-light samples are readable. Never accumulate colour:
// a reuse copies the original world anchor, not the reprojected receiver.
struct RtrApertureField {
    static uint32_t Cells(uint32_t pixels){return (pixels+RTR_APERTURE_STEP-1)/RTR_APERTURE_STEP;}
    nvrhi::TextureHandle image,alternate,receiverLighting;
    nvrhi::BufferHandle parameters;
    struct alignas(16) View {donut::math::float4x4 clip{};float jitter[2]{};uint32_t valid=0,phase=0;
        std::array<std::array<float,4>,RtrVisibilityBoxes::Capacity> lo{},hi{};};
    static_assert(sizeof(View)==208);
    using Key=std::array<uint64_t,8>;
    View previous{}; Key previousKey{};unsigned read=0;bool pending=false,available=false;
    using Box=RtrVisibilityBox;
    struct CasterEdit {Box before;std::function<std::optional<Box>()> after;};
    std::vector<CasterEdit> edits;
    void Invalidate(){available=pending=false;edits.clear();}
    template<class T>void Track(const std::optional<Box>& before,std::weak_ptr<T> owner,Box local){
        if(!before||edits.size()>=256){Invalidate();return;}
        edits.push_back({*before,[owner,local]()->std::optional<Box>{auto p=owner.lock();
            return p&&p->publishedPoseValid?local.World(p->publishedPose.data()):std::nullopt;}});
    }
    void Finish(bool rendered){if(rendered&&pending){read^=1;available=true;}else Invalidate();pending=false;}
    std::array<nvrhi::BindingLayoutHandle,2> layouts;
    std::array<nvrhi::ComputePipelineHandle,2> pipelines;
    std::array<RtrCachedBindings,4> bindings;
    std::array<RtrCachedBindings,2> contourBindings;
    nvrhi::BindingLayoutHandle contourLayout;
    void Prepare(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,nvrhi::IBindingLayout* base,
                 nvrhi::IBindingLayout* bindless,uint32_t width,uint32_t height){
        for(unsigned i=0;i<2;i++)if(!pipelines[i]){
            nvrhi::BindingLayoutDesc ld;ld.visibility=nvrhi::ShaderType::Compute;ld.registerSpace=4;
            if(i)ld.bindings={nvrhi::BindingLayoutItem::Texture_SRV(0),nvrhi::BindingLayoutItem::Texture_UAV(1)};
            else ld.bindings={nvrhi::BindingLayoutItem::ConstantBuffer(0),nvrhi::BindingLayoutItem::Texture_SRV(0),nvrhi::BindingLayoutItem::Texture_UAV(0)};
            layouts[i]=device->createBindingLayout(ld);if(!layouts[i])throw std::runtime_error("Could not create local aperture field layout");
            nvrhi::ComputePipelineDesc p;p.bindingLayouts={base,bindless,layouts[i]};
            std::vector<donut::engine::ShaderMacro> macros{{"RTR_APERTURE_BUILD",i?"0":"1"}};
            p.CS=factory.CreateShader("app/ProcessingPasses/RtrApertureLighting.hlsl","main",&macros,nvrhi::ShaderType::Compute);
            if(!p.CS)throw std::runtime_error("Missing local aperture field shader");
            pipelines[i]=device->createComputePipeline(p);if(!pipelines[i])throw std::runtime_error("Could not create local aperture field pipeline");
        }
        if(!contourLayout){nvrhi::BindingLayoutDesc ld;ld.visibility=nvrhi::ShaderType::Compute;ld.registerSpace=4;
            ld.bindings={nvrhi::BindingLayoutItem::Texture_SRV(0),nvrhi::BindingLayoutItem::Texture_SRV(1)};
            contourLayout=device->createBindingLayout(ld);if(!contourLayout)throw std::runtime_error("Could not create receiver lighting read layout");}
        if(!width||!height)return; // Prewarm PSOs without allocating viewport resources.
        if(!image){auto desc=nvrhi::TextureDesc().setWidth(Cells(width)).setHeight(Cells(height)).setArraySize(RTR_APERTURE_METADATA_LAYERS+RTR_APERTURE_LIGHT_BUCKETS)
            .setDimension(nvrhi::TextureDimension::Texture2DArray).setFormat(nvrhi::Format::RGBA32_FLOAT).setIsUAV(true)
            .setInitialState(nvrhi::ResourceStates::ShaderResource).setKeepInitialState(true);desc.debugName="Local emitter aperture samples";
            auto a=device->createTexture(desc),b=device->createTexture(desc);if(!a||!b)throw std::runtime_error("Could not allocate local aperture field");
            if(!parameters){nvrhi::BufferDesc c;c.byteSize=sizeof(View);c.isConstantBuffer=true;c.initialState=nvrhi::ResourceStates::ConstantBuffer;c.keepInitialState=true;parameters=device->createBuffer(c);if(!parameters)throw std::runtime_error("Could not allocate aperture view");}
            nvrhi::TextureDesc grid;grid.setWidth(width).setHeight(height).setFormat(nvrhi::Format::RGBA16_FLOAT).setIsUAV(true)
                .setInitialState(nvrhi::ResourceStates::ShaderResource).setKeepInitialState(true);grid.debugName="Receiver local irradiance";
            auto receivers=device->createTexture(grid);if(!receivers)throw std::runtime_error("Could not allocate receiver lighting");
            image=a;alternate=b;receiverLighting=receivers;read=0;available=pending=false;}
        for(unsigned i=0;i<2;i++){auto input=i?alternate:image,output=i?image:alternate;nvrhi::BindingSetDesc d;
            d.bindings={nvrhi::BindingSetItem::ConstantBuffer(0,parameters),nvrhi::BindingSetItem::Texture_SRV(0,input),nvrhi::BindingSetItem::Texture_UAV(0,output)};
            bindings[2*i].Get(device,d,layouts[0]);d.bindings={nvrhi::BindingSetItem::Texture_SRV(0,output),nvrhi::BindingSetItem::Texture_UAV(1,receiverLighting)};
            bindings[2*i+1].Get(device,d,layouts[1]);d.bindings={nvrhi::BindingSetItem::Texture_SRV(0,output),nvrhi::BindingSetItem::Texture_SRV(1,receiverLighting)};
            contourBindings[i].Get(device,d,contourLayout);}
    }
    void Record(nvrhi::ICommandList* cmd,nvrhi::ComputeState state,uint32_t w,uint32_t h,const float* words,const Key& key){
        uint32_t changed=(!available?256u:0u)|(pending?512u:0u);
        for(unsigned i=0;i<key.size();++i)if(key[i]!=previousKey[i])changed|=1u<<i;
        auto cb=previous;RtrVisibilityBoxes dirty;
        if(!changed)for(const auto& e:edits){auto after=e.after();if(!after){changed|=1024;break;}dirty.Add(e.before.Union(*after));}
        edits.clear();cb.valid=changed==0;
        for(unsigned i=0;i<dirty.count;++i)for(unsigned a=0;a<3;++a){cb.lo[i][a]=dirty.boxes[i].lo[a];cb.hi[i][a]=dirty.boxes[i].hi[a];}
        cb.lo[0][3]=float(dirty.count);cmd->writeBuffer(parameters,&cb,sizeof(cb));
        donut::math::matrix<double,4,4> cam,inv;for(unsigned i=0;i<16;i++){cam.m_data[i]=words[16+i];inv.m_data[i]=words[i];}
        auto clip=donut::math::inverse(inv)*donut::math::inverse(cam);for(unsigned i=0;i<16;i++)previous.clip.m_data[i]=float(clip.m_data[i]);
        previous.jitter[0]=words[37];previous.jitter[1]=words[38];++previous.phase;previousKey=key;pending=true;
        state.pipeline=pipelines[0];state.bindings.push_back(bindings[2*read].value);
        auto scope=RtrGpuProfile::Begin(cmd,cb.valid?"LocalApertureReproject":"LocalApertureRefresh",-1,0,cb.phase,changed);cmd->setComputeState(state);cmd->dispatch(Cells(w),Cells(h));RtrGpuProfile::End(cmd,scope);
        state.pipeline=pipelines[1];state.bindings.back()=bindings[2*read+1].value;
        scope=RtrGpuProfile::Begin(cmd,"LocalApertureResolve",-1);cmd->setComputeState(state);cmd->dispatch((w+7)/8,(h+7)/8);RtrGpuProfile::End(cmd,scope);
    }
};
