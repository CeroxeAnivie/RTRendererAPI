#pragma once
#include "rtxpt_cached_bindings.h"
#include "rtxpt_visibility_trace.h"
#include "rtxpt_visibility_bounds.h"
#include <donut/core/math/math.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iomanip>
#include <optional>
#include <vector>

// A recorded write is not history until the owner has submitted its graphics
// list and finished publishing the frame. No GPU wait: both uses are ordered
// on that same queue, with NVRHI tracking SRV/UAV transitions.
struct RtrVisibilityHistory {
    struct alignas(16) Parameters {
        donut::math::float4x4 previousWorldToClip=donut::math::float4x4::identity();
        std::array<float,2> previousJitterNdc{};
        uint32_t historyAvailable=0,historySequence=0;
        std::array<std::array<float,4>,4> sweptMin{},sweptMax{};
    };
    static_assert(sizeof(Parameters)==208 && offsetof(Parameters,previousJitterNdc)==64
        && offsetof(Parameters,historyAvailable)==72 && offsetof(Parameters,historySequence)==76
        && offsetof(Parameters,sweptMin)==80 && offsetof(Parameters,sweptMax)==144);

    struct Frame {
        donut::math::float4x4 worldToClip;
        std::array<float,2> jitter;
        std::array<float,3> origin,forward,up;
        std::array<float,2> projectionScale;
        // Sun and moon directions, ray origin bias, sky ray reach, sampling
        // policy, depth convention and query flags (not time or light color).
        RtrVisibilityTrace::Rays rayKey;
        bool sunActive,moonActive,skyActive;
        uint32_t queryFlags;
        uint64_t sequence;
    };
    uint64_t generation=0;
    unsigned readIndex=0;
    std::optional<Frame> previous,pending;
    using Why=RtrVisibilityTrace;
    RtrVisibilityTrace trace;
    // Only the opt-in sparse PSO can publish a previous frame. All sparse
    // permutations in this package share the same 208-byte b0 contract.
    bool TracksScopedEdits()const{return previous&&!pending&&(previous->queryFlags&64u);}
    // Scope a whole transaction or none of it. A remapped triangle is local
    // only if its own retained mesh already contributes both swept bounds.
    static constexpr uint32_t ScopedReasons=Why::Transform|Why::Geometry|Why::Mapping;
    template<class Changes> bool CanScope(uint32_t reasons,const Changes& changed)const{
        if(!TracksScopedEdits()||!reasons||(reasons&~ScopedReasons))return false;
        if((reasons&Why::Transform)&&changed.poseEdits.empty())return false;
        if(reasons&Why::Geometry){
            if(changed.visibilityEdits.empty())return false;
            for(const auto& edit:changed.visibilityEdits)if(!edit.retainedRows)return false;
        }
        if(reasons&Why::Mapping){
            if(!(reasons&Why::Geometry)||changed.surfaceGeometries.empty())return false;
            for(const auto& row:changed.surfaceGeometries){
                if(!row.ends_with(":0")||std::none_of(changed.visibilityEdits.begin(),changed.visibilityEdits.end(),
                    [&](const auto& edit){return row.size()==edit.mesh.size()+2&&row.starts_with(edit.mesh);}))return false;
            }
        }
        return true;
    }
    bool TextureIndependent()const{
        // Forced non-opaque queries enumerate every shadow candidate. The sparse
        // shader refuses to publish evidence once a non-declared caster is visited,
        // before any texture/coverage sampling. No assumption about hardware hits.
        return TracksScopedEdits()&&(previous->queryFlags&32u);
    }
    struct Edit {
        std::string mesh,oldMesh,instance;
        const char* kind;
        uint32_t channels,roles,tlasMask,packetReasons;
        bool scope,hadOld,hasNew;
        std::optional<RtrVisibilityBox> before;
        std::function<std::optional<RtrVisibilityBox>()> publishedAfter;
    };
    std::vector<Edit> edits;
    RtrVisibilitySweeps sweeps;
    void Invalidate(uint32_t reason){trace.Note(reason);++generation;previous.reset();pending.reset();sweeps={};}
    void VertexChanged(const std::string& row){
        // Only the exact retained mesh may keep history. Shared meshes are
        // represented by every user in edits; any missing prior bounds falls back.
        bool covered=false;
        if(TracksScopedEdits()&&row.ends_with(":0"))for(const auto& edit:edits){
            if(edit.mesh.empty()||row.size()!=edit.mesh.size()+2||!row.starts_with(edit.mesh))continue;
            if(!edit.scope||!edit.hadOld||!edit.hasNew||!edit.before||!edit.publishedAfter){
                Invalidate(Why::Vertex);return;
            }
            covered=true;
        }
        if(!covered)Invalidate(Why::Vertex);
    }
    static std::string FormatBox(const std::optional<RtrVisibilityBox>& box,bool exists){
        if(!box)return exists?"unknown":"absent";
        std::ostringstream s;s.precision(9);
        for(unsigned i=0;i<3;++i)s<<(i?",":"[")<<box->lo[i];
        for(unsigned i=0;i<3;++i)s<<(i?",":";")<<box->hi[i];
        return s.str()+']';
    }
    RtrVisibilityBoxes ResolveEdits(uint64_t sequence,bool published){
        RtrVisibilityBoxes changed;
        for(const auto& e:edits){
            const auto after=published&&e.hasNew?e.publishedAfter():std::nullopt;
            const bool relevant=(e.tlasMask&3u)!=0;
            const bool known=e.hadOld&&e.hasNew&&e.before&&after;
            const char* action="global";
            if(previous&&e.scope&&published){
                if(!relevant)action="excluded-by-tlas-mask";
                else if(known){action="swept";changed.Add(e.before->Union(*after));}
                else Invalidate(Why::Geometry|Why::BoundsUnknown);
            }
            if(trace.enabled){
                std::ostringstream line;
                line<<"RTR_VISIBILITY_MESH sequence="<<sequence<<" mesh="<<std::quoted(e.mesh)<<" oldMesh="<<std::quoted(e.oldMesh)
                    <<" instance="<<std::quoted(e.instance)<<" edit="<<e.kind<<" channels=0x"<<std::hex<<e.channels
                    <<" roles=0x"<<e.roles<<" tlasMask=0x"<<e.tlasMask<<" packetReasons=0x"<<e.packetReasons<<std::dec<<" before="<<FormatBox(e.before,e.hadOld)
                    <<" after="<<FormatBox(after,e.hasNew)<<" action="<<action;
                std::fprintf(stderr,"%s\n",line.str().c_str());
            }
        }
        edits.clear();return changed;
    }
    void BeginFrame(){if(trace.enabled)++trace.frame.begins;if(pending)Invalidate(Why::Abandoned);}
    void Finish(uint64_t sequence,uint64_t renderSequence,uint32_t failure=0){
        if(!edits.empty())ResolveEdits(sequence,false); // No sparse dispatch consumed these edits.
        const int64_t wrote=pending?int64_t(pending->sequence):-1;
        const bool promote=!failure&&pending&&pending->sequence==sequence&&renderSequence==sequence;
        if(promote){previous=std::move(pending);pending.reset();readIndex^=1;}
        else{const uint32_t reason=failure?failure:!pending?Why::NoWrite:Why::WrongCommit;
            if(previous||pending)Invalidate(reason);else trace.Note(reason);}
        trace.Finish(failure==Why::Failed?"failed":failure?"skipped":"complete",sequence,renderSequence,wrote,promote,generation,readIndex);
    }
    static bool CameraCut(const Frame& a,const Frame& b,float reach){
        float displacement=0,forwardDot=0,upDot=0;
        for(unsigned i=0;i<3;++i){const float d=a.origin[i]-b.origin[i];displacement+=d*d;
            forwardDot+=a.forward[i]*b.forward[i];upDot+=a.up[i]*b.up[i];}
        // Explicit camera cuts also call Invalidate. Catch a discontinuous
        // replacement camera from hosts without such a notification; ordinary
        // motion and projection jitter are handled by reprojection itself.
        if(displacement>reach*reach||forwardDot<.7071f||upDot<.7071f)return true;
        for(unsigned i=0;i<2;++i)if(std::abs(a.projectionScale[i]-b.projectionScale[i])>
            .125f*std::abs(a.projectionScale[i]))return true;
        return false;
    }
    Parameters Record(const float* w,uint32_t queryFlags,uint64_t sequence){
        Parameters cb;cb.historySequence=uint32_t(sequence);
        if(trace.enabled){++trace.frame.records;trace.frame.recordSequence=int64_t(sequence);trace.frame.available=0;}
        donut::math::matrix<double,4,4> camera,invClip;
        for(unsigned i=0;i<16;++i){camera.m_data[i]=w[16+i];invClip.m_data[i]=w[i];}
        // Invert the factors separately: world translations must not affect
        // pivot selection in the perspective inverse. Both are row-major.
        const auto clip=donut::math::inverse(invClip)*donut::math::inverse(camera);
        Frame next{};
        for(unsigned i=0;i<16;++i){next.worldToClip.m_data[i]=float(clip.m_data[i]);
            if(!std::isfinite(next.worldToClip.m_data[i])){Invalidate(Why::Matrix);return cb;}}
        next.jitter={w[37],w[38]};next.origin={w[32],w[33],w[34]};
        next.forward={w[18],w[22],w[26]};next.up={w[17],w[21],w[25]};next.projectionScale={w[0],w[5]};
        next.rayKey={w[44],w[45],w[46],w[52],w[53],w[54],w[58],w[89],w[71],w[35],w[36]};
        next.sunActive=w[47]>0;next.moonActive=w[55]>0;next.skyActive=w[88]>0;
        next.queryFlags=queryFlags&(2u|4u|32u|64u);next.sequence=sequence;
        if(trace.enabled){auto& f=trace.frame;f.rays=next.rayKey;f.flags=next.queryFlags;
            if(trace.committed>=0)for(unsigned i=0;i<f.rays.size();++i)if(f.rays[i]!=trace.committedRays[i])f.rawRayChanges|=1u<<i;}
        if(previous){
            uint32_t reasons=0,rayChanges=0;
            if(sequence==0||sequence-1!=previous->sequence)reasons|=Why::Sequence;
            // Each sparse write contains only directions actually used that
            // frame. A disabled light cannot supply a bit to the next frame.
            // Active->active direction changes still require exact equality.
            for(unsigned i=0;i<next.rayKey.size();++i){
                if(i<3&&!(next.sunActive&&previous->sunActive))continue;
                if(i>=3&&i<6&&!(next.moonActive&&previous->moonActive))continue;
                if(i==7&&!(next.skyActive&&previous->skyActive))continue;
                if(previous->rayKey[i]!=next.rayKey[i])rayChanges|=1u<<i;
            }
            if(trace.enabled)trace.frame.rejectedRayChanges=rayChanges;
            if(rayChanges)reasons|=Why::RayKey;
            if(previous->queryFlags!=next.queryFlags)reasons|=Why::QueryFlags;
            if(CameraCut(*previous,next,std::max(w[56],w[89])))reasons|=Why::Cut;
            if(reasons)Invalidate(reasons);
        }
        auto changed=ResolveEdits(sequence,true);
        if(previous){
            cb.previousWorldToClip=previous->worldToClip;cb.previousJitterNdc=previous->jitter;cb.historyAvailable=1;
            const auto boxes=sweeps.Publish(sequence,changed);
            for(unsigned i=0;i<boxes.count;++i)for(unsigned j=0;j<3;++j){cb.sweptMin[i][j]=boxes.boxes[i].lo[j];cb.sweptMax[i][j]=boxes.boxes[i].hi[j];}
            cb.sweptMin[0][3]=float(boxes.count);
            if(trace.enabled)trace.frame.dirtyCount=boxes.count;
        }
        if(trace.enabled)trace.frame.available=int(cb.historyAvailable);
        pending=next;return cb;
    }

    nvrhi::BindingLayoutHandle layout;
    nvrhi::BufferHandle constants;
    std::array<nvrhi::TextureHandle,2> images;
    std::array<RtrCachedBindings,2> bindings;
    void PrepareLayout(nvrhi::IDevice* device){
        if(layout)return;
        nvrhi::BindingLayoutDesc desc;desc.visibility=nvrhi::ShaderType::Compute;desc.registerSpace=4;
        desc.bindings={nvrhi::BindingLayoutItem::ConstantBuffer(0),nvrhi::BindingLayoutItem::Texture_SRV(0),
            nvrhi::BindingLayoutItem::Texture_UAV(0)};
        layout=device->createBindingLayout(desc);if(!layout)throw std::runtime_error("Could not allocate visibility history layout");
    }
    void PrepareImages(nvrhi::IDevice* device,uint32_t width,uint32_t height){
        if(images[0])return; // Caller retires old bindings/images on resize.
        auto desc=nvrhi::TextureDesc().setWidth(width).setHeight(height).setFormat(nvrhi::Format::RGBA32_UINT)
            .setIsUAV(true).setInitialState(nvrhi::ResourceStates::ShaderResource).setKeepInitialState(true);
        desc.debugName="Direct static visibility evidence";
        std::array<nvrhi::TextureHandle,2> next;
        for(auto& texture:next){texture=device->createTexture(desc);if(!texture)throw std::runtime_error("Could not allocate visibility history textures");}
        nvrhi::BufferDesc buffer;buffer.byteSize=sizeof(Parameters);buffer.isConstantBuffer=true;
        buffer.initialState=nvrhi::ResourceStates::ConstantBuffer;buffer.keepInitialState=true;buffer.debugName="Direct visibility reprojection";
        auto cb=device->createBuffer(buffer);if(!cb)throw std::runtime_error("Could not allocate visibility history parameters");
        std::array<RtrCachedBindings,2> sets;
        for(unsigned i=0;i<2;++i){nvrhi::BindingSetDesc set;
            set.bindings={nvrhi::BindingSetItem::ConstantBuffer(0,cb),nvrhi::BindingSetItem::Texture_SRV(0,next[i]),
                nvrhi::BindingSetItem::Texture_UAV(0,next[1-i])};sets[i].Get(device,set,layout);}
        images=std::move(next);bindings=std::move(sets);constants=std::move(cb);readIndex=0;
    }
};
