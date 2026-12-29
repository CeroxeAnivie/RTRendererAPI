#pragma once
#include "rtxpt_visibility_bounds.h"
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <functional>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Only the managed graphics producer owns these persistent UAVs. Shared frame
// slots are immutable snapshots, never the source of a subsequent update.
namespace rtr::direct {
inline bool Enabled(){
    static const bool on=[] {const char* v=std::getenv("RTR_RTXPT_REGIONAL_DIRECT");return v&&std::strcmp(v,"1")==0;}();
    return on;
}
inline bool EndpointRegions(){
    static const bool on=[] {const char* v=std::getenv("RTR_RTXPT_ENDPOINT_REGIONS");return v&&std::strcmp(v,"1")==0;}();
    return on;
}
inline bool TraceEnabled(){
    static const bool on=[] {const char* v=std::getenv("RTR_RTXPT_DIRECT_TRACE");return v&&std::strcmp(v,"1")==0;}();
    return on;
}
// Independent budgets keep early input failures from starving frame or publication evidence.
inline bool TraceNext(unsigned& count,uint64_t frame){
    if(!TraceEnabled()||count>=256)return false;
    static const char* trigger=std::getenv("RTR_RTXPT_BUDGET_TRIGGER");
    static const uint64_t first=[] {const char* v=std::getenv("RTR_RTXPT_BUDGET_FIRST_SEQUENCE");return v?std::strtoull(v,nullptr,10):0ull;}();
    if(frame<first)return false;
    if(!count&&trigger&&*trigger){std::error_code error;if(!std::filesystem::is_regular_file(trigger,error)||error)return false;}
    ++count;return true;
}
using Box=RtrVisibilityBox;
inline Box Expand(Box b,double radius){
    for(unsigned k=0;k<3;++k){
        const double guard=radius+32*std::numeric_limits<float>::epsilon()*(1+radius+std::max(std::abs(b.lo[k]),std::abs(b.hi[k])));
        b.lo[k]=float(double(b.lo[k])-guard);b.hi[k]=float(double(b.hi[k])+guard);
    }
    return b;
}
inline bool Overlaps(const Box& a,const Box& b){
    for(unsigned k=0;k<3;++k)if(a.hi[k]<b.lo[k]||b.hi[k]<a.lo[k])return false;
    return true;
}
template<class Record> Box FiniteSupport(const Record& r){
    Box b;for(unsigned k=0;k<3;++k){b.lo[k]=r.position[k]-r.extent[k];b.hi[k]=r.position[k]+r.extent[k];}
    return Expand(b,r.direction[3]);
}
template<class Record> Box AnalyticSupport(const Record& r){
    Box b;for(unsigned k=0;k<3;++k)b.lo[k]=b.hi[k]=r.positionType[k];
    return Expand(b,r.directionRange[3]);
}
// A journal spans *all* patches between recordings, including removals and
// packed slot moves. Dropping any endpoint would leave stale local edge IDs.
struct LightChanges {
    RtrVisibilityBoxes support;
    bool unknown=true;
    unsigned endpoints=0;
    void Reset(){support={};unknown=false;endpoints=0;}
    bool Admit(){if(!unknown&&endpoints<128){++endpoints;return true;}unknown=true;return false;}
    template<class Record> void Analytic(const Record& r){
        if(!Admit())return;
        if(r.positionType[3]==0){unknown=true;return;}
        const Box b=AnalyticSupport(r);
        if(!b.Valid())unknown=true;else support.Add(b);
    }
    template<class Record> void Include(const Record& r){
        if(!Admit())return;
        const Box b=FiniteSupport(r);
        if(!b.Valid())unknown=true;else support.Add(b);
    }
};

struct Rect {uint32_t x,y,right,bottom,writes;}; // half-open, in 8x8 work groups
struct Plan {
    bool full=true;
    // Stronger than zero rectangles. A pose can miss all direct receivers
    // while still changing a contour probe, refinement or optical path.
    bool unchanged=false;
    uint32_t writes=0;
    unsigned count=0;
    std::array<Rect,8> regions{};
    const char* reason="cold-or-ineligible";
    static Plan Full(const char* why){Plan p;p.reason=why;return p;}
    bool Add(Rect b){
        if(b.right<=b.x||b.bottom<=b.y)return true;
        for(unsigned i=0;i<count;){
            auto a=regions[i];
            if(b.right<a.x||b.x>a.right||b.bottom<a.y||b.y>a.bottom){++i;continue;}
            b={std::min(b.x,a.x),std::min(b.y,a.y),std::max(b.right,a.right),std::max(b.bottom,a.bottom),a.writes|b.writes};
            regions[i]=regions[--count];i=0;
        }
        if(count==regions.size())return false;
        regions[count++]=b;writes|=b.writes;return true;
    }
};

// Private post-direct planes have a stronger dependency set than base direct:
// camera-medium membership, emitter ownership, sky texture and sampling layout.
// A zero-rectangle edit is NOT a proof of unchanged derived channels.
template<class Constants> struct Derivatives {
    Constants prior{};
    uint64_t optical=0,medium=0;
    uint32_t variant=0;
    bool initialized=false;
    // accepted means the PRIOR recording completed. Save this candidate even
    // after a cold start; FinishDirect gates its use on actual publication.
    bool Begin(const Plan& direct,Constants current,uint64_t opticalRevision,uint64_t mediumRevision,
               uint32_t currentVariant,bool animated,bool accepted){
        // Normalize only bookkeeping lanes. Keep actual medium, viewport,
        // dielectric sky, source structure, output mask and receiver policy.
        current.words[73]=current.words[74]=0;
        uint32_t flags;std::memcpy(&flags,&current.words[75],4);flags&=~16u;
        std::memcpy(&current.words[75],&flags,4);
        if(!animated)std::fill_n(current.words.begin()+76,4,0.f);
        const bool keep=initialized&&accepted&&direct.unchanged&&!direct.full&&direct.count==0&&
            variant==currentVariant&&optical==opticalRevision&&medium==mediumRevision&&
            std::memcmp(&prior,&current,sizeof(Constants))==0;
        prior=current;optical=opticalRevision;medium=mediumRevision;variant=currentVariant;initialized=true;
        return keep;
    }
};

// Invert the exact ray pencil used by the direct shader. Camera translation
// comes from cameraNear, NOT the rounded translation in the view transform.
struct Projection {
    double inv[3][3]{};
    const float* w;
    uint32_t width,height;
    bool Init(){
        // A perspective ray is proportional to near.w*far.xyz - far.w*near.xyz.
        // Reject oblique homogeneous denominators and degenerate projections.
        if(w[12]!=0||w[13]!=0)return false;
        const double n=w[35],f=w[36],nw=w[14]*n+w[15],fw=w[14]*f+w[15];
        if(nw*fw<=0||std::abs(fw)<1e-12||std::abs(nw)<1e-12)return false;
        double m[3][3]{},scale=0;
        for(int i=0;i<3;++i)for(int j=0;j<3;++j){
            for(int k=0;k<3;++k){
                auto* row=w+4*k;
                double c=j<2?row[j]*(nw-fw):(row[2]*f+row[3])*nw-(row[2]*n+row[3])*fw;
                m[i][j]+=double(w[16+4*i+k])*c;
            }
            scale=std::max(scale,std::abs(m[i][j]));
        }
        for(int i=0;i<3;++i)for(int j=0;j<3;++j){
            const int a=(j+1)%3,b=(j+2)%3,c=(i+1)%3,d=(i+2)%3;
            inv[i][j]=m[a][c]*m[b][d]-m[a][d]*m[b][c];
        }
        double det=0;for(int i=0;i<3;++i)det+=m[0][i]*inv[i][0];
        if(!std::isfinite(det)||std::abs(det)<=1e-7*scale*scale*scale)return false;
        for(auto& row:inv)for(auto& v:row){v/=det;if(!std::isfinite(v)||std::abs(v)*scale>256)return false;}
        return true;
    }
    bool Include(Plan& p,const Box& box,uint32_t writes,const float* shadow=nullptr)const{
        if(!writes)return true;
        if(!box.Valid())return false;
        double x0=std::numeric_limits<double>::infinity(),y0=x0,x1=-x0,y1=-x0;
        // Intersect the outside-plane masks of every homogeneous generator.
        // Only reject an entire support if ONE separating plane excludes the
        // whole extrusion, including its direction at infinity. A caster behind
        // the camera can still cast a shadow onto an on-screen receiver.
        unsigned excluded=31u;
        bool crossesEye=false;
        for(unsigned i=0;i<(shadow?9u:8u);++i){
            double q[3]{};
            for(int k=0;k<3;++k){
                const double delta=i==8?-double(shadow[k]):double((i&(1u<<k))?box.hi[k]:box.lo[k])-w[32+k];
                for(int j=0;j<3;++j)q[j]+=inv[j][k]*delta;
            }
            const double z=q[2],u=q[0]-w[37]*z,v=q[1]-w[38]*z;
            if(!std::isfinite(z)||!std::isfinite(u)||!std::isfinite(v))return false;
            const double guard=1.e-5*(1.+std::abs(u)+std::abs(v)+std::abs(z));
            const double xLimit=z+std::abs(z)*4./width+guard,yLimit=z+std::abs(z)*4./height+guard;
            excluded&=(z< -guard?1u:0u)|(u>xLimit?2u:0u)|(-u>xLimit?4u:0u)|
                      (v>yLimit?8u:0u)|(-v>yLimit?16u:0u);
            if(!(z>1e-8)){crossesEye=true;continue;}
            double x=(1+q[0]/q[2]-w[37])*.5*width,y=(1-q[1]/q[2]+w[38])*.5*height;
            if(!std::isfinite(x)||!std::isfinite(y))return false;
            x0=std::min(x0,x);y0=std::min(y0,y);x1=std::max(x1,x);y1=std::max(y1,y);
        }
        if(excluded)return true;
        if(crossesEye)return false;
        if(x1< -2||y1< -2||x0>width+2||y0>height+2)return true;
        auto begin=[](double v){return uint32_t(std::max(0.,v-2))/8;};
        auto end=[](double v,uint32_t size){return uint32_t(std::ceil(std::min(double(size),v+2)/8));};
        return p.Add({begin(x0),begin(y0),end(x1,width),end(y1,height),writes});
    }
};

template<class Constants> struct Regions {
    struct Key {
        Constants parameters;
        uint64_t geometry,materials,metadata,analytic,sources,viewport;
        uint32_t policy;
        unsigned sparseCount=0,analyticCount=0;
        uint64_t rasterGeneration=0,settingsGeneration=0;
        bool SameInputs(const Key& b)const{
            return materials==b.materials&&metadata==b.metadata&&viewport==b.viewport&&policy==b.policy
                &&rasterGeneration==b.rasterGeneration&&settingsGeneration==b.settingsGeneration
                &&std::memcmp(&parameters,&b.parameters,sizeof(Constants))==0;
        }
    };
    struct Pose {Box before;std::function<std::optional<Box>()> after;uint32_t roles;};
    std::vector<Pose> poses;
    uint64_t poseGeneration=0,accepted=0,recorded=0;
    Key key{};
    const char* invalidation="cold-or-ineligible";
    bool Tracking()const{return accepted!=0&&!recorded;}
    void Invalidate(const char* why){accepted=recorded=0;poses.clear();invalidation=why;}
    void Finish(uint64_t frame,bool ok,const char* why="frame-sequence"){
        if(!ok||!recorded||recorded!=frame){
            if(accepted||recorded)Invalidate(ok?"record-sequence":why);
            return;
        }
        accepted=recorded;recorded=0;
    }
    bool AddGeometry(const std::optional<Box>& before,std::function<std::optional<Box>()> after,uint32_t roles){
        if(!before||!before->Valid()){Invalidate("scene-missing-prior-bounds");return false;}
        if(poses.size()>=16){Invalidate("scene-edit-limit");return false;}
        poses.push_back({*before,std::move(after),roles});return true;
    }
    template<class Changes,class Roles,class Visit> void SceneChanges(const Changes& changes,uint64_t generation,Roles roles,Visit visit){
        if(!Tracking())return;
        // The adapter can prove every retained user of a position-only BLAS
        // edit; topology/rebinding/layout changes still get an ordinary frame.
        const bool deformed=!changes.deformedMeshes.empty();
        const char* reason=changes.topology||!changes.buildMeshes.empty()?"scene-topology":
            changes.unscopedRegionalAttributes||(changes.attributes&&!deformed)?"scene-attributes":
            changes.materials?"scene-materials":changes.textures?"scene-textures":
            changes.coverageChanged?"scene-coverage":changes.materialDomainsChanged?"scene-material-domains":
            changes.requiresCoverageRebuild?"scene-coverage-rebuild":changes.visibilityGeometry&&!deformed?"scene-visibility-geometry":
            changes.visibilityMaterial?"scene-visibility-material":changes.visibilityTexture?"scene-visibility-texture":
            !changes.materialPolicyChanges.empty()?"scene-material-policy":!changes.materialOpacityChanges.empty()?"scene-material-opacity":
            !changes.retiredGeometries.empty()?"scene-retired-geometries":
            !changes.reshapedMeshes.empty()?"scene-reshaped-meshes":!changes.surfaceGeometries.empty()?"scene-surface-geometries":
            !changes.renamedGeometries.empty()?"scene-renamed-geometries":!changes.reboundMeshes.empty()?"scene-rebound-meshes":
            !changes.retiredInstances.empty()?"scene-retired-instances":nullptr;
        if(reason){Invalidate(reason);return;}
        if(!changes.transforms&&!deformed)return;
        if(changes.transforms&&changes.poseEdits.empty()){Invalidate("scene-missing-pose-edits");return;}
        if(deformed){
            if(changes.visibilityEdits.size()!=changes.deformedMeshes.size()){
                Invalidate("scene-mixed-vertex-edits");return;
            }
            for(const auto& edit:changes.visibilityEdits){
                if(!edit.retainedRows||std::strcmp(edit.kind,"deform")!=0||edit.channels!=1u){
                    Invalidate("scene-unbounded-deformation");return;
                }
                visit(edit,[&](const std::string& name,bool was,std::optional<Box> before,bool live,const auto& owner){
                    if(!Tracking())return;
                    if(!was||!live||!owner){Invalidate("scene-deformation-users");return;}
                    AddGeometry(before,[weak=std::weak_ptr(owner),local=edit.nextLocal]()->std::optional<Box>{
                        auto instance=weak.lock();if(!instance||!instance->publishedPoseValid)return {};
                        return local.World(instance->publishedPose.data());
                    },uint32_t(roles(name)));
                });
                if(!Tracking())return;
            }
        }
        for(auto& edit:changes.poseEdits){
            if(edit.owner.expired()){Invalidate("scene-expired-pose-owner");return;}
            if(!AddGeometry(edit.before,[weak=edit.owner,local=edit.local]()->std::optional<Box>{
                auto instance=weak.lock();if(!instance||!instance->publishedPoseValid)return {};
                return local.World(instance->publishedPose.data());
            },uint32_t(roles(edit.name))))return;
        }
        poseGeneration=generation;
    }
    template<class BlockerLights> Plan Work(const Key& next,uint32_t width,uint32_t height,uint32_t mask,const LightChanges& lights,
              unsigned sparseCount,unsigned analyticCount,BlockerLights&& blockerLights,bool splitEndpoints=false)const{
        // Check eligibility before the no-work shortcut too. Two equal GI
        // packets still have dependencies outside this direct-only journal.
        auto* w=next.parameters.words.data();
        uint32_t giSamples;std::memcpy(&giSamples,&w[43],4);
        if(giSamples)return Plan::Full("indirect-ray-dependencies");
        if(key.rasterGeneration!=next.rasterGeneration)return Plan::Full("raster-ownership");
        if(key.settingsGeneration!=next.settingsGeneration)return Plan::Full("sampling-settings");
        if(!key.SameInputs(next))return Plan::Full(key.metadata!=next.metadata?"receiver-metadata":key.policy!=next.policy?"pipeline":
            key.materials!=next.materials?"materials":key.viewport!=next.viewport?"surface-generation":"frame-input");
        if(lights.unknown)return Plan::Full("unbounded-light-change");
        if(key.geometry!=next.geometry&&(poses.empty()||poseGeneration!=next.geometry))return Plan::Full("unbounded-geometry");
        if((next.sources!=key.sources||next.analytic!=key.analytic)&&!lights.support.count)return Plan::Full("source-generation");
        if(!lights.support.count&&(sparseCount!=key.sparseCount||analyticCount!=key.analyticCount))
            return Plan::Full("untracked-light-count");
        Plan p;p.full=false;p.reason="unchanged";
        if(poses.empty()&&!lights.support.count){
            p.unchanged=true;
            return p;
        }
        p.reason=poses.empty()?"local-light":"pose";
        Projection projection{{},w,width,height};if(!projection.Init())return Plan::Full("projection");
        // Resolved wet reflections sample local lighting up to 16 units away.
        const double reflection=(mask&16u)&&w[86]>0?16.+2.*w[58]:0.;
        const bool filtered=w[71]>=2;
        // Refitting a light tree can reorder *other* overlapping sources and
        // alter coverage/evidence from losing visits. There is no affected-leaf
        // proof for a multi-source rearrangement; use the ordinary full pass.
        const unsigned oldSparseCount=key.sparseCount,oldAnalyticCount=key.analyticCount;
        if((key.sources!=next.sources&&std::max(sparseCount,oldSparseCount)>2)||
           (key.analytic!=next.analytic&&std::max(analyticCount,oldAnalyticCount)>3))
            return Plan::Full("light-traversal-order");
        // Local sources affect gain/coverage, local shadow evidence and
        // potentially reflected light. They cannot move the primary receiver,
        // its identity, opacity, normal or the relief intersection. Preserve
        // the specular bit even on dry sites: it also controls material loads.
        const uint32_t transportWrites=mask&(1u|16u|32u|256u);
        for(unsigned i=0;i<lights.support.count;++i)
            if(!projection.Include(p,Expand(lights.support.boxes[i],reflection),transportWrites))return Plan::Full("light-support");
        for(auto& pose:poses){
            auto after=pose.after();if(!after||!after->Valid()||!pose.before.Valid())return Plan::Full("missing-pose");
            // Two instantaneous TLAS snapshots, no shutter integration. A translated
            // object's swept empty space is not a third caster. Always project BOTH
            // endpoints (including their shadow extrusions and reflection reach).
            const bool split=splitEndpoints&&!Overlaps(pose.before,*after);
            for(unsigned endpoint=0;endpoint<(split?2u:1u);++endpoint){
            const auto box=split?(endpoint?*after:pose.before):pose.before.Union(*after);
            if(pose.roles&1u){
                if(!projection.Include(p,Expand(box,2.*w[58]),mask))return Plan::Full("receiver-reach");
            }
            // Terrain role 1 is also queried by secondary rays; explicit
            // feature role 8 contributes without stealing primary ownership.
            if((pose.roles&(1u|8u))&&(mask&16u)){
                // The ordinary core computes specular inside the direct-gain
                // evaluation; keep that bit, without touching receiver planes.
                if(!projection.Include(p,Expand(box,24.+2.*w[58]),mask&(1u|16u)))return Plan::Full("secondary-reach");
            }
            if(pose.roles&2u){
                // Coverage probes can move a grazing receiver's ray origin
                // arbitrarily far from its center. Resolved wet reflections
                // also shade a secondary receiver in directional shadow.
                const bool celestial=w[47]>0||w[55]>0;
                if(filtered||(reflection>0&&celestial))return Plan::Full("shadow-dependencies");
                auto bounds=Expand(box,2.*w[58]);
                if(w[47]>0&&!projection.Include(p,bounds,transportWrites,w+44))return Plan::Full("sun-reach");
                if(w[55]>0&&!projection.Include(p,bounds,transportWrites,w+52))return Plan::Full("moon-reach");
                if(w[88]>0&&!projection.Include(p,Expand(bounds,std::max(w[89],w[58])),mask&1u))return Plan::Full("sky-reach");
                if(!blockerLights(box,[&](const Box& support){return projection.Include(p,Expand(support,reflection),transportWrites);}))
                    return Plan::Full("local-shadow-dependencies");
            }
            }
        }
        uint64_t groups=0;
        for(unsigned i=0;i<p.count;++i){auto r=p.regions[i];groups+=(r.right-r.x)*(r.bottom-r.y);}
        // A rectangle adds a constant-buffer upload, barriers and a dispatch;
        // reject even small-looking updates on grids where that fixed work is
        // comparable to the dense pass. This is a conservative work bound,
        // not a claim about measured GPU time or overall net benefit.
        constexpr uint64_t setupGroups=4;
        if(p.count&&(groups+setupGroups*p.count)*4>=3ull*((width+7)/8)*((height+7)/8))return Plan::Full("area-limit");
        if(!p.writes)p.count=0;
        return p;
    }
    template<class BlockerLights> Plan Begin(uint64_t frame,Key next,uint32_t width,uint32_t height,uint32_t mask,LightChanges& lights,
               unsigned sparseCount,unsigned analyticCount,bool animated,BlockerLights&& blockerLights){
        // Tree count, root and record base are traversal metadata. The
        // source journals cover all changes including moved packed records.
        // Optical-only data is consumed later by independently refreshed passes.
        auto& params=next.parameters;
        params.words[39]=params.words[51]=params.words[59]=0;
        // Packet generation is acknowledgement metadata, not a shader input.
        // Effective lookup, application and receiver writes advance key.metadata.
        params.words[73]=params.words[74]=0;
        params.words[90]=params.words[91]=params.words[95]=0;
        params.cameraSlots={};params.exteriorMedium={};
        params.opticalViewport[2]=params.opticalViewport[3]=0;
        next.sparseCount=sparseCount;next.analyticCount=analyticCount;
        uint32_t flags;std::memcpy(&flags,&params.words[75],4);flags&=~(16u|128u);
        std::memcpy(&next.parameters.words[75],&flags,4);
        if(!animated)std::fill_n(next.parameters.words.begin()+76,4,0.f);
        Plan work=Plan::Full(recorded?"unacknowledged-record":invalidation);
        if(frame&&Tracking()&&accepted==frame-1)work=Work(next,width,height,mask,lights,sparseCount,analyticCount,blockerLights,
                !animated&&!next.viewport&&EndpointRegions());
        else if(Tracking())work.reason="sequence-gap";
        accepted=0;recorded=frame;key=next;poses.clear();lights.Reset();
        return work;
    }
};
}
