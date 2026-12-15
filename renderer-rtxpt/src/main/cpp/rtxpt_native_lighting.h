#pragma once
#include "rtxpt_receiver_geometry_row.h"
#include "rtxpt_scene_delta.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <cstdlib>
#include "rtxpt_native_application_ranges.h"
#include "rtxpt_attribute_ranges.h"
#include "rtxpt_attribute_capacity.h"
#include "rtxpt_receiver_arena.h"
#include "rtxpt_receiver_upload.h"
#include "rtxpt_allocation_failure.h"
#include "rtxpt_host_response_lookup.h"
#include "rtxpt_gpu_profile.h"
#include "rtxpt_internal_gpu_timing.h"
#include "rtxpt_replay_check.h"
#include "rtxpt_surface_cache.h"
#include "rtxpt_native_rr.h"
#include "rtxpt_visibility_history.h"
#include "rtxpt_resource_reclaimer.h"
#include "rtxpt_directional_flux.h"
#include "rtxpt_contour_caster_index.h"
#include "rtxpt_dielectric_probe.h"
#include "rtxpt_aperture_field.h"

// Independent execution resources. The caller supplies the existing scene/AS,
// descriptor table and command list; this object never owns a second RT scene.
class RtrNativeLightingPass {
public:
    static constexpr uint32_t AbiVersion=1;
    static constexpr unsigned DielectricSignal=6;
    static constexpr uint32_t DielectricMask=1u<<DielectricSignal,LegacySignalMask=DielectricMask-1;
    static constexpr uint32_t RefinementMask=DielectricMask<<1;
    static constexpr uint32_t ContourMask=1u<<8;
    static constexpr uint32_t DielectricUav=15,DielectricSkySrv=15,DielectricSkyFlag=1u<<7;
    static constexpr uint32_t RefinementUav=17,CoarseDielectricSrv=17,RefinementJobsUav=18,RefinementJobsSrv=16,RefinementDispatchUav=19;
    struct alignas(16) Constants {std::array<float,96> words{};std::array<uint32_t,4> cameraSlots{},opticalViewport{};std::array<float,4> exteriorMedium{};};
    std::optional<std::vector<std::string>> cameraVolumes;
    struct InstanceAttributes {float4 rolesVisibility={23,1,0,0};float4 baseline={1,1,0,0};std::array<float4,3> explicitPrevious{};float4 surfaceVisibility={1,0,0,0};};
    struct GeometryAttributes {uint32_t offset=0,triangles=0;std::array<uint32_t,4> texturePolicies{};float maskedOpacity=1.f;uint32_t surfaceSelector=0;};
    using VertexAttributes=rtr::upstream::ReceiverVertex;
    static_assert(sizeof(VertexAttributes)==16);
    static_assert(sizeof(Constants)==432&&sizeof(InstanceAttributes)==96&&sizeof(GeometryAttributes)==32);
    std::function<std::array<uint32_t,4>(const std::string&)> texturePolicies;
    std::function<rtr::upstream::MeshSurfaceSlots(const std::string&)> surfaceSlots;
    std::function<void(std::vector<rtr::upstream::SurfaceMaterialRow>&,std::vector<uint32_t>&)> surfaceUpdates;
    std::vector<rtr::upstream::SurfaceMaterialRow> surfaceRows;
    std::vector<uint32_t> surfaceDirty;
    std::vector<uint8_t> surfaceCoverage;
    size_t surfaceCandidateCount=0;
    nvrhi::BufferHandle surfaceMaterials;
    nvrhi::BufferHandle surfaceIndices;
    std::unordered_set<std::string> dirtySurfaces;
    std::vector<uint32_t> surfaceUploadScratch;
    struct SurfaceUploadRun {uint32_t offset;const std::vector<uint32_t>* slots;};
    std::vector<SurfaceUploadRun> surfaceUploadRuns;
    static constexpr uint32_t MixedSurfaceBit=0x80000000u;
    rtr::AttributeRanges surfaceRanges;
    std::array<nvrhi::SamplerHandle,8> textureSamplers;
    Constants constants;
    bool active=false,metadataDirty=true;
    bool metadataInitialized=false;
    std::unordered_set<std::string> specialInstances;
    std::unordered_set<std::string> scrollingNormals;
    bool instanceCandidates=false,maskedScalarCandidates=false;
    RtrNativeRR reconstruction;
    RtrApertureField apertureField;
    uint64_t apertureMaterialRevision=0;
    bool useApertureField=false;
    RtrCachedBindings dispatchBindings,encodeBindings,penumbraDispatchBindings,dielectricDispatchBindings;
    RtrCachedBindings dielectricClassifyBindings,dielectricRefineBindings;
    std::array<RtrCachedBindings,2> sourceHistoryBindings;
    nvrhi::BindingLayoutHandle sourceHistoryLayout;
    std::array<nvrhi::TextureHandle,2> sourceHistory;
    unsigned sourceHistoryRead=0;
    bool sourceHistoryActive=false,sourceHistoryClear=false;
    uint32_t width=0,height=0,mask=0;
    uint64_t executedFrames=0,beautyFrames=0,publication=0,metadataUploads=0;
    // The built-in evaluator is deterministic and independent of frame time.
    // Only managed, non-skinned scenes opt in with an authoritative generation.
    bool retainSignalsAllowed=false,retainedSignals=false,retainedReconstruction=false;
    bool materialIndependentDiffuse=false;
    uint64_t inputGeneration=0,retainedInputGeneration=0,retainedSourceGeneration=0,retainedMetadata=0;
    uint64_t geometryGeneration=0,lastGeometryGeneration=0;
    uint64_t analyticGeneration=0,retainedAnalyticGeneration=0;
    Constants retainedConstants;
    // Same-frame diagnostic only. Each dispatch owns immutable mode bits.
    nvrhi::BufferHandle localReplaySamples;
    std::array<nvrhi::BufferHandle,2> replayConstants;
    std::array<RtrCachedBindings,4> replayBindings;
    RtrReplayCheck replayCheck;
    RtrSurfaceCache surfaceCache;
    static uint32_t TraceBits(float x){return RtrSurfaceTrace::F(x);}
    std::array<float,19> surfaceView{};
    uint64_t localReplayBytes=0;
    uint32_t localReplayLastGate=~0u;
    using BakeSource=rtr::upstream::MeshInputSource;
    std::function<BakeSource(const donut::engine::MeshInfo&)> bakeInputs;
    struct BakeMesh {
        std::weak_ptr<const void> owner;
        std::array<float,12> pose{};
        RtrVisibilityBox bounds;
        uint32_t seen=0;
        bool terrain=false,opaque=false,casts=false;
        uint32_t traceId=0;
        uint64_t traceRevision=0;
    };
    std::unordered_map<const donut::engine::MeshInstance*,BakeMesh> bakeMeshes;
    void BakeSurfaces(const std::shared_ptr<donut::engine::Scene>& scene,const RtrSparseLighting& sources,bool check){
        using Cache=RtrSurfaceCache;
        auto& cache=surfaceCache;
        if(cache.diagnostics!=check)cache.Invalidate();
        cache.diagnostics=check;
        cache.Begin(sources.records.size());
        auto* trace=cache.trace;
        if(trace)trace->Begin(sequence,cache.phase,unsigned(constants.words.size()),unsigned(sources.records.size()));
        if(cache.phase==1)bakeMeshes.clear();
        const auto& live=scene->GetSceneGraph()->GetMeshInstances();
        std::vector<Cache::Box> moving;
        unsigned meshSerial=0;
        for(const auto& instance:live){
            const auto& mesh=*instance->GetMesh();auto src=bakeInputs(mesh);
            ++meshSerial;
            std::shared_ptr<const void> owner=src.hot?std::shared_ptr<const void>(src.hot):std::shared_ptr<const void>(src.archive);
            auto& prior=bakeMeshes[instance.get()];std::array<float,12> pose;
            rtr::upstream::ManagedScene::CopyPublishedCurrentPose(instance,pose.data());
            const auto row=instanceAttributes.find(instance->GetNode()->GetName());
            const auto& attrs=row==instanceAttributes.end()?InstanceAttributes{}:row->second;
            const bool casts=(uint32_t(attrs.rolesVisibility.x)&2u)!=0;
            const bool opaque=CertifiedShadowCaster(attrs);
            const auto& b=mesh.objectSpaceBounds;
            bool terrain=casts&&owner&&attrs.rolesVisibility.w==0&&pose[0]==1&&pose[5]==1&&pose[10]==1&&!pose[1]&&!pose[2]&&!pose[4]&&!pose[6]&&!pose[8]&&!pose[9];
            for(int a=0;a<3&&terrain;++a)terrain=std::fmod(pose[4*a+3],16.f)==0&&b.m_mins[a]>=-2&&b.m_maxs[a]<=18;
            const bool changed=!prior.seen||!owner||prior.owner.lock()!=owner||prior.pose!=pose||prior.opaque!=opaque||prior.terrain!=terrain||prior.casts!=casts;
            if(changed){
                if(trace)trace->Add({15,meshSerial,unsigned(prior.seen),unsigned(prior.terrain),unsigned(terrain),unsigned(opaque),unsigned(casts),unsigned(!owner),unsigned(prior.owner.lock()!=owner),unsigned(prior.pose!=pose),unsigned(prior.opaque!=opaque),unsigned(prior.casts!=casts),unsigned(prior.terrain!=terrain),TraceBits(pose[3]),TraceBits(pose[7]),TraceBits(pose[11])});
                if(prior.seen&&prior.terrain)cache.Dirty(prior.bounds);
                Cache::Box local{{b.m_mins.x,b.m_mins.y,b.m_mins.z},{b.m_maxs.x,b.m_maxs.y,b.m_maxs.z}};
                auto world=local.World(pose.data());
                if(!world){cache.Invalidate();cache.Begin(sources.records.size());bakeMeshes.clear();return;}
                if(check&&cache.phase==9&&(terrain||prior.terrain)&&Cache::Overlap(*world,cache.tiles[0].lamp.Domain()))
                    std::fprintf(stderr,"RTXPT dirty mesh: name=%s role=%u vertices=%u translation=%.0f,%.0f,%.0f\n",instance->GetNode()->GetName().c_str(),unsigned(attrs.rolesVisibility.x),mesh.totalVertices,pose[3],pose[7],pose[11]);
                prior={owner,pose,*world,cache.phase,terrain,opaque,casts};if(terrain)cache.Dirty(*world);
            }
            prior.traceId=meshSerial;
            if(trace){
                const auto& name=instance->GetNode()->GetName();
                const auto& box=prior.bounds;
                trace->Add({19,meshSerial,unsigned(terrain),unsigned(casts),unsigned(opaque),TraceBits(box.lo[0]),TraceBits(box.lo[1]),TraceBits(box.lo[2]),TraceBits(box.hi[0]),TraceBits(box.hi[1]),TraceBits(box.hi[2]),unsigned(attrs.rolesVisibility.x),TraceBits(attrs.rolesVisibility.w),TraceBits(attrs.surfaceVisibility.x),TraceBits(attrs.surfaceVisibility.w),unsigned(name.size())});
                if(terrain&&(!prior.seen||cache.phase==1||prior.seen==cache.phase)){
                    for(size_t offset=0;offset<name.size();offset+=52){
                        RtrSurfaceTrace::Row text{20,meshSerial,unsigned(offset)};
                        std::memcpy(text.data()+3,name.data()+offset,std::min<size_t>(52,name.size()-offset));trace->Add(text);
                    }
                }
                // Store the terrain input once per changed mesh, even when
                // none of its lights have a page or have reached the bake budget.
                if(terrain&&(!prior.traceRevision||changed)){
                    prior.traceRevision=sequence;
                    const auto input=src.Read();
                    const bool valid=input&&input->canonicalIndices.count&&input->canonicalIndices.count%3==0;
                    trace->Add({24,meshSerial,valid?unsigned(input->canonicalIndices.count/3):0u,unsigned(valid),unsigned(opaque)});
                    if(valid)for(unsigned k=0;k<input->canonicalIndices.count;k+=3){
                        RtrSurfaceTrace::Row row{25,meshSerial,k/3};
                        for(unsigned c=0;c<3;++c){uint32_t vertex;
                            std::memcpy(&vertex,input->canonicalIndices.data+size_t(k+c)*4,4);
                            for(unsigned a=0;a<3;++a)row[3+c*3+a]=TraceBits(input->positions[size_t(vertex)*3+a]+pose[4*a+3]);
                        }
                        trace->Add(row);
                    }
                }
                if(terrain)trace->Add({26,meshSerial,unsigned(prior.traceRevision),unsigned(prior.traceRevision>>32),unsigned(instance->GetInstanceIndex())});
            }
            if(casts&&!prior.terrain){
                const auto startBox=moving.size();
                bool split=false;
                if(prior.bounds.SpanCost()>64&&moving.size()<8192&&owner){
                    auto input=src.Read();
                    if(input&&input->canonicalIndices.count&&input->canonicalIndices.count%3==0&&input->canonicalIndices.count<=12288){
                        const auto start=moving.size();split=true;
                        for(unsigned i=0;i<input->canonicalIndices.count;i+=3){
                            Cache::Box tri;
                            for(unsigned c=0;c<3;++c){
                                uint32_t v;std::memcpy(&v,input->canonicalIndices.data+(i+c)*4,4);
                                for(int a=0;a<3;++a){float x=input->positions[size_t(v)*3+a];
                                    tri.lo[a]=c?std::min(tri.lo[a],x):x;tri.hi[a]=c?std::max(tri.hi[a],x):x;}
                            }
                            const auto world=tri.World(pose.data());
                            if(!world){moving.resize(start);split=false;break;}
                            moving.push_back(*world);
                        }
                    }
                    if(check&&cache.phase==15&&Cache::Overlap(cache.tiles[3].lamp.Domain(),prior.bounds))
                        std::fprintf(stderr,"RTXPT wide mesh: name=%s vertices=%u split=%u span=%.1f\n",instance->GetNode()->GetName().c_str(),mesh.totalVertices,unsigned(split),prior.bounds.SpanCost());
                }
                if(!split)moving.push_back(prior.bounds);
                if(trace)for(size_t at=startBox;at<moving.size();++at){const auto& b=moving[at];
                    trace->Add({27,unsigned(at),meshSerial,split?unsigned(at-startBox):~0u,
                        TraceBits(b.lo[0]),TraceBits(b.lo[1]),TraceBits(b.lo[2]),TraceBits(b.hi[0]),TraceBits(b.hi[1]),TraceBits(b.hi[2])});}
            }
            prior.seen=cache.phase;
        }
        std::erase_if(bakeMeshes,[&](const auto& pair){
            if(pair.second.seen==cache.phase)return false;
            if(trace){const auto& b=pair.second.bounds;trace->Add({21,pair.second.traceId,pair.second.seen,unsigned(pair.second.terrain),TraceBits(b.lo[0]),TraceBits(b.lo[1]),TraceBits(b.lo[2]),TraceBits(b.hi[0]),TraceBits(b.hi[1]),TraceBits(b.hi[2])});}
            if(pair.second.terrain)cache.Dirty(pair.second.bounds);return true;
        });
        if(trace){trace->meshEnd=RtrSurfaceTrace::Now();cache.traceMoving=unsigned(moving.size());}
        const Cache::Point camera{constants.words[32],constants.words[33],constants.words[34]};
        const auto atlasRegion=Cache::AtlasRegion(camera);
        std::vector<std::pair<float,uint32_t>> order;
        for(uint32_t slot=0;slot<sources.records.size();++slot){
            const auto& s=sources.records[slot];const unsigned flags=unsigned(s.identity[3]);
            if(!Cache::Overlap(atlasRegion,Cache::SourceReach(s)))continue;
            bool grid=true;
            for(int i=0;i<3;++i)grid&=s.extent[i]==.5f&&std::abs(s.position[i])<1024&&s.position[i]-std::floor(s.position[i])==.5f;
            const auto mode=(flags>>2)&3;
            const unsigned reason=(flags&3)!=2?1:s.position[3]!=1?2:s.identity[0]!=1?3:
                s.direction[3]>15||s.direction[3]<=1?4:!grid?5:mode!=1&&mode!=2?6:0;
            if(trace)trace->Add({30,slot,reason,flags,TraceBits(s.position[3]),TraceBits(s.identity[0]),TraceBits(s.direction[3])});
            if(reason)continue;
            float d=0;
            for(int i=0;i<3;++i){float x=s.position[i]-(atlasRegion.lo[i]+atlasRegion.hi[i])*.5f;d+=x*x;}
            order.emplace_back(d,slot);
        }
        auto count=std::min<size_t>(order.size(),RTR_SURFACE_LIGHTS);
        std::partial_sort(order.begin(),order.begin()+count,order.end());
        if(trace)for(unsigned rank=0;rank<order.size();++rank){
            const auto slot=order[rank].second;const auto id=uint64_t(sources.ids[slot]);
            if(rank<count)trace->Add({16,slot,rank,TraceBits(order[rank].first),unsigned(id),unsigned(id>>32)});
            else trace->Add({28,slot,rank,3});
        }
        std::array<bool,RTR_SURFACE_LIGHTS> used{};
        auto& blockers=cache.geometry;
        for(size_t visit=0;visit<count;++visit){
            size_t rank=(visit+2*(cache.phase-1))%count;
            auto slot=order[rank].second;const auto& s=sources.records[slot];Cache::Lamp lamp{};
            for(int a=0;a<3;++a){lamp.p[a]=s.position[a];lamp.extent[a]=s.extent[a];}
            lamp.range=s.direction[3];unsigned flags=unsigned(s.identity[3]);
            if(((flags>>2)&3)==2){
                lamp.guard=flags&16?s.cone[0]:s.extent[0];
                lamp.aperture=(flags&16)&&s.cone[1]<=-2?-2-s.cone[1]:s.extent[0];
                if(lamp.guard<=0||lamp.aperture>lamp.guard){
                    if(trace)trace->Add({28,slot,unsigned(rank),4,0,0,0,TraceBits(lamp.guard),TraceBits(lamp.aperture)});
                    continue;
                }
            }
            size_t j=0;
            for(;j<used.size();++j)if(!used[j]&&cache.tiles[j].baked&&cache.tiles[j].lamp==lamp)break;
            if(j==used.size()){
                if(cache.built>=2){if(trace)trace->Add({28,slot,unsigned(rank),1});continue;}
                for(j=0;j<used.size();++j)if(!used[j]&&!cache.tiles[j].baked)break;
                if(j==used.size())j=std::find(used.begin(),used.end(),false)-used.begin();
                if(j==used.size())break;
                auto domain=lamp.Domain();blockers.clear();bool safe=true;
                for(auto& [instance,m]:bakeMeshes){
                    if(!m.terrain||!Cache::Overlap(domain,m.bounds))continue;
                    const auto& t=m.pose;
                    auto input=bakeInputs(*instance->GetMesh()).Read();
                    if(!input||!input->canonicalIndices.count||input->canonicalIndices.count%3){blockers.push_back({m.bounds,-1,false,m.traceId});continue;}
                    for(unsigned k=0;k<input->canonicalIndices.count;k+=3){
                        Cache::Box b;Cache::Point pts[6];
                        for(int corner=0;corner<3;++corner){
                            uint32_t v;std::memcpy(&v,input->canonicalIndices.data+(k+corner)*4,4);
                            for(int a=0;a<3;++a){float p=pts[corner][a]=input->positions[size_t(v)*3+a]+t[4*a+3];
                                b.lo[a]=corner?std::min(b.lo[a],p):p;b.hi[a]=corner?std::max(b.hi[a],p):p;}
                        }
                        if(!Cache::Overlap(domain,b))continue;
                        int axis=-1;
                        if(k+6<=input->canonicalIndices.count&&k%6==0){
                            for(int c=3;c<6;++c){uint32_t v;std::memcpy(&v,input->canonicalIndices.data+(k+c)*4,4);
                                for(int a=0;a<3;++a)pts[c][a]=input->positions[size_t(v)*3+a]+t[4*a+3];}
                            axis=Cache::UnitFace(b,pts);if(axis>=0)k+=3;
                        }
                        if(!Cache::EmitterBody(lamp,b)){
                            const auto triangle=unsigned(k/3)-(axis>=0?1u:0u);
                            blockers.push_back({b,axis,axis>=0&&m.opaque,m.traceId,triangle});
                            if(axis<0)std::copy_n(pts,3,blockers.back().vertices.begin());
                            if(trace)for(unsigned part=0;part<(axis>=0?2u:1u);++part){
                                const auto* v=pts+part*3;
                                trace->Add({22,unsigned(j+1),m.traceId,triangle,part,TraceBits(v[0][0]),TraceBits(v[0][1]),TraceBits(v[0][2]),TraceBits(v[1][0]),TraceBits(v[1][1]),TraceBits(v[1][2]),TraceBits(v[2][0]),TraceBits(v[2][1]),TraceBits(v[2][2]),unsigned(m.opaque)});
                            }
                        }
                        if(blockers.size()>65536){safe=false;break;}
                    }
                    if(!safe)break;
                }
                if(trace){cache.tracePage=unsigned(j+1);cache.traceSlot=slot;trace->Add({17,slot,unsigned(j+1),unsigned(blockers.size()),unsigned(safe),unsigned(cache.tiles[j].baked)});}
                if(!safe)blockers.clear();
                cache.Bake(cache.tiles[j],lamp);++cache.built;
                if(check&&(rank<12||cache.phase<12))std::fprintf(stderr,"RTXPT surface page: seq=%llu slot=%u blockers=%zu bright=%u dark=%u moving=%zu\n",
                    (unsigned long long)sequence,slot,blockers.size(),cache.tiles[j].bright,cache.tiles[j].dark,moving.size());
            }else ++cache.reused;
            used[j]=true;auto& tile=cache.tiles[j];
            if(trace)trace->Add({28,slot,unsigned(rank),tile.faces.empty()?2u:0u,unsigned(j+1),tile.generation,unsigned(tile.faces.size())});
            if(tile.faces.empty())continue;
            cache.index[slot]=uint32_t(j+1);++cache.valid;
        }
        if(trace){
            trace->pageEnd=RtrSurfaceTrace::Now();
            for(unsigned slot=0;slot<sources.records.size();++slot){
                const auto& src=sources.records[slot];
                if(!Cache::Overlap(atlasRegion,Cache::SourceReach(src)))continue;
                const auto id=uint64_t(sources.ids[slot]);const auto page=cache.index[slot];
                trace->Add({23,slot,unsigned(id),unsigned(id>>32),page,page?cache.tiles[page-1].generation:0u,TraceBits(src.identity[0]),TraceBits(src.position[3]),TraceBits(src.cone[0]),TraceBits(src.cone[1]),TraceBits(src.cone[2]),TraceBits(src.cone[3]),unsigned(src.identity[3])});
            }
        }
        const auto* disabledBounds=std::getenv("RTR_RTXPT_DISABLE_SPARSE_NODE_BOUNDS");
        const bool ordered=!disabledBounds||std::string_view(disabledBounds)!="1";
        cache.ComposeChecked(sources.records,camera,moving,
            [&](const Cache::Sample& sample){return ordered?cache.EdgeOrder(sources,sample):0u;});
        if(check){
            const auto& r=cache.rejected;
            std::fprintf(stderr,"RTXPT surface dominance: sequence=%llu orderBlocked=%u dominant=%u\n",
                (unsigned long long)sequence,cache.orderBlocked,cache.dominant);
            std::fprintf(stderr,"RTXPT merged faces: sequence=%llu cells=%zu active=%u upload=%u generation=%u base=%.0f,%.0f,%.0f eligible=%zu selected=%zu nearby=%zu unsupportedSlotPlusOne=%u movingBoxes=%zu attempted=%u boundary=%u powerless=%u noPage=%u contact=%u unknown=%u noSupport=%u ambiguous=%u slotLimit=%u rival=%u dynamicBlocked=%u movingBlocked=%u\n",
                (unsigned long long)sequence,cache.samples.size(),cache.active,unsigned(cache.upload),cache.generation,cache.base[0],cache.base[1],cache.base[2],order.size(),count,cache.nearby.size(),cache.unsupported,moving.size(),cache.attempted,r[1],r[2],r[3],r[4],r[5],r[6],r[7],r[8],r[9],cache.dynamicBlocked,cache.movingBlocked);
        }
    }
    int64_t timeNanos=0,deltaNanos=0;
    bool workStatisticsEnabled=false;
    size_t specialRoleCount=0;
    uint64_t sequence=0,sceneRevision=0;
    nvrhi::TextureHandle direct,indirect,geometry,identity,directionalSpecular,dummyColor,dummyIdentity;
    nvrhi::TextureHandle sunPenumbra,sunEvidence;
    nvrhi::BindingLayoutHandle penumbraLayout;
    nvrhi::ComputePipelineHandle penumbraPipeline,singleGroupPenumbraPipeline,apertureContourPipeline;
    nvrhi::TextureHandle dielectricRadiance;
    nvrhi::TextureHandle dielectricRefinement,dielectricDetailMask;
    nvrhi::BufferHandle dielectricRefinementJobs,dielectricRefinementDispatch;
    uint32_t refinementCapacity=0;
    nvrhi::TextureHandle dielectricSky;
    std::vector<float> pendingDielectricSky;
    nvrhi::BindingLayoutHandle dielectricLayout;
    std::array<nvrhi::ComputePipelineHandle,2> dielectricPipelines,dielectricRefinePipelines;
    bool singleOpticalChannelGroup=false;
    nvrhi::BindingLayoutHandle dielectricClassifyLayout,dielectricRefineLayout;
    nvrhi::ComputePipelineHandle dielectricClassifyPipeline,dielectricQuotaPipeline,dielectricAllocationPipeline;
    RtrDielectricProbe dielectricProbe;
    RtrInternalGpuTiming internalTiming;
    RtrCachedBindings timedLightingBindings,timedEdgeBindings;
    static bool GrassQueueRequested(){const char* value=std::getenv("RTR_RTXPT_GRASS_QUEUE");return value&&std::string_view(value)=="1";}
    nvrhi::BindingLayoutHandle grassClassifyLayout,grassArgsLayout,grassShadeLayout;
    nvrhi::ComputePipelineHandle grassClassify,grassArgsPipeline,grassShade,timedGrassShade;
    nvrhi::BufferHandle grassOwners,grassCount,grassDispatch;
    uint64_t grassOwnerCapacity=0;
    RtrCachedBindings grassClassifyBindings,grassArgsBindings,grassShadeBindings,timedGrassShadeBindings;
    nvrhi::BindingLayoutHandle timedGrassShadeLayout;
    static bool LightingQueueRequested(){const char* value=std::getenv("RTR_RTXPT_LIGHTING_QUEUE");return value&&std::string_view(value)=="1";}
    static constexpr uint32_t LightingBins=4,LightingReceiverStride=144; // RtrReceiver with RTR_DIRECT_ONLY
    struct LightingQueuePass {
        nvrhi::BindingLayoutHandle layout;
        nvrhi::ComputePipelineHandle pipeline;
        RtrCachedBindings bindings;
    };
    std::array<LightingQueuePass,2> lightClassify,lightShade;
    LightingQueuePass lightArgs;
    nvrhi::BufferHandle lightReceivers,lightPixels,lightCounts,lightDispatch;
    uint64_t lightQueueCapacity=0;
    RtrDirectionalFlux directionalFlux;
    rtr::optical::DirectionalMediumBounds directionalMedia;
    rtr::optical::DirectionalMediumBounds contourCasters;
    rtr::optical::ContourCasterIndex contourIndex;
    nvrhi::BufferHandle contourNodes;
    std::unordered_set<std::string> pendingContourCasters;
    uint64_t contourUploadRevision=0;
    bool contourSynchronized=false,contourIndexActive=false;
    std::unordered_set<std::string> pendingMediumRoles;
    uint32_t directionalBoundsEpsilon=0;
    bool directionalBoundsSynchronized=false;
    bool compactEncoding=false;
    bool compactResponseEncoding=false;
    nvrhi::TextureHandle compactDirect,compactIndirect,compactDummy;
    nvrhi::BufferHandle compactConstants;
    nvrhi::BindingLayoutHandle compactLayout;
    nvrhi::ComputePipelineHandle compactPipeline;
    nvrhi::BufferHandle constantBuffer,instances,baselineCoordinates,geometryBaselines,lookup,application,work;
    nvrhi::BindingLayoutHandle layout;
    nvrhi::ComputePipelineHandle pipeline;
    nvrhi::ComputePipelineHandle receiverSignalsPipeline;
    nvrhi::ComputePipelineHandle directionalLightingPipeline;
    nvrhi::ComputePipelineHandle singleGroupPipeline;
    nvrhi::ComputePipelineHandle sparseOnlyPipeline,sparseOnlySingleGroupPipeline,smallGroupPipeline,sparseOnlySmallGroupPipeline;
    nvrhi::ComputePipelineHandle pairGroupPipeline,sparseOnlyPairGroupPipeline;
    std::array<nvrhi::ComputePipelineHandle,8> uninstrumentedPipelines,directPipelines,directChannelPipelines;
    RtrVisibilityHistory visibilityHistory;
    nvrhi::ComputePipelineHandle sparseDirectional,selectedSparseDirect;
    std::array<nvrhi::ComputePipelineHandle,8> sparseDirectSum,sparseDirectChannel;
    bool sparseDirectUnavailable=false;
    bool UseDirectPipeline(bool maximum) const{
        return !reconstruction.requested&&!maximum&&(!(mask&2u)||constants.words[43]==0);
    }
    bool UseReceiverSignalsPipeline() const{
        return !(mask&1u)&&UseDirectPipeline(false)&&!workStatisticsEnabled;
    }
    bool UseDirectionalLightingPipeline(const RtrSparseLighting& sources,uint32_t analyticCount) const{
        // Slot zero in the analytic table is metadata, not a source.
        return analyticCount<=1&&sources.records.empty()&&UseDirectPipeline(false)&&
            !workStatisticsEnabled;
    }
    bool RunMainLighting() const{return (mask&LegacySignalMask)||reconstruction.requested||workStatisticsEnabled;}
    std::array<nvrhi::ComputePipelineHandle,16> maxPipelines;
    std::array<nvrhi::ComputePipelineHandle,8> countedMaxPipelines;
    std::array<nvrhi::ComputePipelineHandle,16> channelMaxPipelines;
    std::unordered_map<std::string,InstanceAttributes> instanceAttributes;
    // The lean managed TLAS exposes traversal roles as hardware masks. Keep
    // only exceptions; ordinary instances are not dielectric boundaries.
    static constexpr uint32_t DefaultTraversalRoles=7u, MediumTraversalRole=32u, AllTraversalRoles=DefaultTraversalRoles|MediumTraversalRole;
    std::unordered_map<std::string,uint32_t> traversalRoles;
    std::unordered_set<std::string> traversalMaskChanges;
    size_t mediumTraversalCount=0;
    bool roleMaskTraversal=false;
    std::unordered_map<std::string,std::vector<float>> meshBaselines; // two floats per corner
    std::unordered_map<std::string,std::vector<uint32_t>> meshColors;
    std::function<bool(const std::string&)> geometryTransmits;
    std::unordered_map<std::string,rtr::upstream::ReceiverGeometry> meshReceivers;
    bool SameBaseline(const std::string& name,const std::vector<float>& values)const{
        if(const auto old=meshBaselines.find(name);old!=meshBaselines.end())
            return old->second.size()==values.size()&&(values.empty()||std::memcmp(old->second.data(),values.data(),values.size()*sizeof(float))==0);
        const auto found=meshReceivers.find(name);
        if(found==meshReceivers.end()||values.size()!=found->second.indices.size()*2)return false;
        const auto& receiver=found->second;
        for(size_t i=0;i<receiver.indices.size();++i)for(unsigned axis=0;axis<2;++axis){
            const float previous=receiver.baseline.empty()?0:receiver.baseline[size_t(receiver.indices[i])*2+axis];
            if(std::memcmp(&previous,&values[i*2+axis],sizeof(float))!=0)return false;
        }
        return true;
    }
    bool SamePublishedColors(const std::string& name,const std::vector<uint32_t>& values)const{
        if(const auto old=meshColors.find(name);old!=meshColors.end())return old->second==values;
        const auto found=meshReceivers.find(name);
        if(found==meshReceivers.end()||values.size()!=found->second.indices.size())return false;
        const auto& receiver=found->second;
        for(size_t i=0;i<values.size();++i)
            if(values[i]!=(receiver.colors.empty()?0xffffffffu:receiver.colors[receiver.indices[i]]))return false;
        return true;
    }
    template<class GetColor>
    void ChangingColors(const std::string& name,size_t count,GetColor after){
        // Compare just the effective alpha unless this material actually uses
        // vertex RGB in transmission. Baseline-only updates never enter here.
        if(!visibilityHistory.previous&&!visibilityHistory.pending&&!apertureField.available&&!apertureField.pending)return;
        const auto invalidate=[&]{apertureField.Invalidate();visibilityHistory.Invalidate(RtrVisibilityTrace::Vertex);};
        if(!geometryTransmits||geometryTransmits(name)){invalidate();return;}
        const auto expanded=meshColors.find(name), end=meshColors.end();
        const auto source=meshReceivers.find(name);
        if((expanded!=end&&expanded->second.size()!=count)||(expanded==end&&source!=meshReceivers.end()&&source->second.indices.size()!=count)){
            invalidate();return;
        }
        for(size_t i=0;i<count;++i){const auto before=expanded!=end?expanded->second[i]:
            source!=meshReceivers.end()&&!source->second.colors.empty()?source->second.colors[source->second.indices[i]]:0xffffffffu;
            if((before^after(i))&0xff000000u){invalidate();return;}
        }
    }
    // Publication gate used immediately before the JNI batch replaces the
    // override. This is the last point at which both effective colors exist.
    bool SameColors(const std::string& name,const std::vector<uint32_t>& values){
        if(SamePublishedColors(name,values))return true;
        ChangingColors(name,values.size(),[&](size_t i){return values[i];});return false;
    }
    void CompactReceiver(const rtr::upstream::MeshInputLease* original,rtr::upstream::ReceiverGeometry& compact){
        const auto found=meshReceivers.find(compact.name);
        if(found==meshReceivers.end()||found->second.indexOwner.get()!=original)return;
        // The channel contents and metadata identity are unchanged. Do not
        // mark GPU attribute rows dirty just because the backing moved.
        auto& receiver=found->second;
        receiver.baseline=compact.baseline;
        receiver.colors=compact.colors;
        receiver.indices=compact.indices;
        receiver.indexOwner=std::move(compact.indexOwner);
    }
    void PublishReceivers(std::vector<rtr::upstream::ReceiverGeometry>& values){
        for(auto& value:values){
            // A geometry/identity packet republishes canonical receiver input,
            // but it need not rewrite unchanged corner attributes. Compare the
            // actual effective channels, including preceding public overrides.
            auto previous=meshReceivers.find(value.name);
            auto baseline=meshBaselines.find(value.name);auto colors=meshColors.find(value.name);
            const auto exact=[](const auto& a,const auto& b){
                return a.size()==b.size()&&(a.empty()||std::memcmp(a.data(),b.data(),a.size()*sizeof(a[0]))==0);
            };
            bool baselineChanged=true,colorsChanged=true;
            if(previous!=meshReceivers.end()&&previous->second.indices.size()==value.indices.size()){
                const auto& old=previous->second;
                baselineChanged=baseline!=meshBaselines.end()||!exact(old.baseline,value.baseline);
                colorsChanged=colors!=meshColors.end()||old.colors!=value.colors;
                const bool sameMap=old.indices==value.indices;
                baselineChanged|=!sameMap&&(!old.baseline.empty()||!value.baseline.empty());
                colorsChanged|=!sameMap&&(!old.colors.empty()||!value.colors.empty());
                if(baselineChanged){
                    baselineChanged=false;
                    for(size_t i=0;i<value.indices.size()&&!baselineChanged;++i)for(unsigned axis=0;axis<2;++axis){
                        const float before=baseline!=meshBaselines.end()?baseline->second.at(i*2+axis)
                            :old.baseline.empty()?0:old.baseline[size_t(old.indices[i])*2+axis];
                        const float after=value.baseline.empty()?0:value.baseline[size_t(value.indices[i])*2+axis];
                        if(std::memcmp(&before,&after,sizeof(float))!=0){baselineChanged=true;break;}
                    }
                }
                if(colorsChanged){
                    colorsChanged=false;
                    for(size_t i=0;i<value.indices.size();++i){
                        const uint32_t before=colors!=meshColors.end()?colors->second.at(i)
                            :old.colors.empty()?0xffffffffu:old.colors[old.indices[i]];
                        const uint32_t after=value.colors.empty()?0xffffffffu:value.colors[value.indices[i]];
                        if(before!=after){colorsChanged=true;break;}
                    }
                }
            }else{
                // A public clear/reset may leave only expanded overrides. They
                // remain the actual previous GPU inputs until this publication.
                if(baseline!=meshBaselines.end()&&baseline->second.size()==value.indices.size()*2){
                    baselineChanged=false;
                    for(size_t i=0;i<value.indices.size()&&!baselineChanged;++i)for(unsigned axis=0;axis<2;++axis){
                        const float after=value.baseline.empty()?0:value.baseline[size_t(value.indices[i])*2+axis];
                        if(std::memcmp(&baseline->second[i*2+axis],&after,sizeof(float))!=0){baselineChanged=true;break;}
                    }
                }
                if(colors!=meshColors.end()&&colors->second.size()==value.indices.size()){
                    colorsChanged=false;
                    for(size_t i=0;i<value.indices.size();++i)
                        if(colors->second[i]!=(value.colors.empty()?0xffffffffu:value.colors[value.indices[i]])){colorsChanged=true;break;}
                }
            }
            if(colorsChanged)ChangingColors(value.name,value.indices.size(),[&](size_t i){return value.colors.empty()?0xffffffffu:value.colors[value.indices[i]];});
            meshBaselines.erase(value.name);meshColors.erase(value.name);
            if(value.alpha)alphaMeshes.insert(value.name);else alphaMeshes.erase(value.name);
            if(baselineChanged||colorsChanged)dirtyVertexAttributes.insert(value.name);
            auto name=std::move(value.name);meshReceivers.insert_or_assign(std::move(name),std::move(value));
        }
    }
    std::unordered_set<std::string> alphaMeshes;
    std::unordered_map<std::string,uint32_t> instanceSlots;
    std::unordered_map<std::string,GeometryAttributes> geometrySlots;
    struct GeometryIndex {uint32_t index;uint64_t epoch;GeometryAttributes* attributes=nullptr;};
    std::unordered_map<std::string,GeometryIndex> geometryIndices;
    struct GeometryMetadata {
        std::string name;
        std::string materialName;
        std::weak_ptr<donut::engine::Material> material;
        std::array<uint32_t,4> texturePolicies{};
        bool policiesInitialized=false;
        // unordered_map rehash preserves references to its nodes. Retirement
        // removes the corresponding layout before it can be visited again.
        GeometryIndex* mapping=nullptr;
        uint64_t collected=0;
    };
    struct MeshMetadata {
        std::weak_ptr<donut::engine::MeshInfo> owner;
        std::vector<GeometryMetadata> groups;
        bool seenInSnapshot=false;
    };
    // Reindexing preserves the native mesh owner even when its dense slot moves.
    // The weak owner guards address reuse without keeping the mesh/BLAS alive.
    std::unordered_map<const donut::engine::MeshInfo*,MeshMetadata> metadataLayouts;
    struct MaterialGeometryUser {std::weak_ptr<donut::engine::MeshInfo> owner;uint32_t group=0;};
    struct MaterialMetadata {
        std::weak_ptr<donut::engine::Material> owner;
        std::array<uint32_t,4> texturePolicies{};
        std::unordered_map<std::string,MaterialGeometryUser> users;
        bool policiesInitialized=false;
    };
    // This is an adapter-metadata dependency index, not a second scene/resource
    // owner. Retirement removes keys and every resource reference stays weak.
    std::unordered_map<std::string,MaterialMetadata> materialGeometryUsers;
    std::unordered_map<std::string,uint8_t> materialMetadataChanges; // sampler/reference=1, opacity=2
    std::unordered_set<std::string> maskedScalarGeometries;
    uint64_t metadataScan=0;
    std::array<uint64_t,4> metadataWork{}; // names built, policy reads, geometry checks, policies reused
    void InvalidateMaterialMetadata(const std::unordered_set<std::string>& policies,const std::unordered_set<std::string>& opacity){
        for(const auto& name:policies){
            materialMetadataChanges[name]|=1;
            if(auto found=materialGeometryUsers.find(name);found!=materialGeometryUsers.end())found->second.policiesInitialized=false;
        }
        for(const auto& name:opacity)materialMetadataChanges[name]|=2;
    }
    void ForgetMetadataGroup(const GeometryMetadata& group){
        if(auto found=materialGeometryUsers.find(group.materialName);found!=materialGeometryUsers.end()){
            found->second.users.erase(group.name);if(found->second.users.empty())materialGeometryUsers.erase(found);
        }
        maskedScalarGeometries.erase(group.name);maskedScalarCandidates=!maskedScalarGeometries.empty();
    }
    void ForgetMetadataLayout(const MeshMetadata& layout){for(const auto& group:layout.groups)ForgetMetadataGroup(group);}
    void ForgetMeshMetadata(const std::shared_ptr<donut::engine::MeshInfo>& mesh){
        const auto found=metadataLayouts.find(mesh.get());
        if(found==metadataLayouts.end()||found->second.owner.owner_before(mesh)||mesh.owner_before(found->second.owner))return;
        ForgetMetadataLayout(found->second);metadataLayouts.erase(found);
    }
    MeshMetadata& MetadataLayout(const std::shared_ptr<donut::engine::MeshInfo>& mesh){
        auto& result=metadataLayouts[mesh.get()];
        if(result.owner.owner_before(mesh)||mesh.owner_before(result.owner)){
            ForgetMetadataLayout(result);
            result.owner=mesh;result.groups.clear();
        }
        const size_t before=result.groups.size();
        for(size_t group=mesh->geometries.size();group<before;++group)ForgetMetadataGroup(result.groups[group]);
        result.groups.resize(mesh->geometries.size());
        for(size_t group=before;group<result.groups.size();++group){
            result.groups[group].name=mesh->name+":"+std::to_string(group);++metadataWork[0];
        }
        return result;
    }
    void RefreshMetadataPolicy(GeometryMetadata& cached,const std::shared_ptr<donut::engine::Material>& material,
            const std::shared_ptr<donut::engine::MeshInfo>& mesh,uint32_t group){
        static const std::string emptyName;
        const auto& name=material?material->name:emptyName;
        const bool ownerChanged=cached.material.owner_before(material)||material.owner_before(cached.material);
        const bool nameChanged=cached.materialName!=name;
        if(cached.policiesInitialized&&!nameChanged&&!ownerChanged
            &&(materialMetadataChanges.empty()||!materialMetadataChanges.contains(name))){
            ++metadataWork[3];return;
        }
        if(nameChanged){
            ForgetMetadataGroup(cached);cached.materialName=name;
        }
        if(material){
            auto& dependency=materialGeometryUsers[name];
            if(!cached.policiesInitialized||nameChanged||ownerChanged)
                dependency.users.insert_or_assign(cached.name,MaterialGeometryUser{mesh,group});
            if(!dependency.policiesInitialized||dependency.owner.owner_before(material)||material.owner_before(dependency.owner)){
                dependency.texturePolicies=texturePolicies?texturePolicies(name):std::array<uint32_t,4>{};
                dependency.owner=material;dependency.policiesInitialized=true;++metadataWork[1];
            }else ++metadataWork[3];
            cached.texturePolicies=dependency.texturePolicies;
        }else{cached.texturePolicies={};++metadataWork[3];}
        cached.material=material;cached.policiesInitialized=true;
    }
    static float MetadataOpacity(const std::shared_ptr<donut::engine::Material>& material){
        return material&&(material->domain==donut::engine::MaterialDomain::AlphaTested
            ||material->domain==donut::engine::MaterialDomain::TransmissiveAlphaTested)?material->opacity:1.f;
    }
    void TrackMaskedScalar(const std::string& name,float opacity){
        if(opacity!=1.f)maskedScalarGeometries.insert(name);else maskedScalarGeometries.erase(name);
        maskedScalarCandidates=!maskedScalarGeometries.empty();
    }
    uint64_t geometryIndexEpoch=0;
    struct GeometryEntry {std::string name;uint32_t index=0,corners=0;bool indexChanged=false;GeometryIndex* slot=nullptr;std::array<uint32_t,4> texturePolicies{};float maskedOpacity=1.f;rtr::upstream::MeshSurfaceSlots surfaces;};
    std::vector<GeometryEntry> geometryEntriesScratch;
    std::unordered_set<std::string> dirtyInstances,dirtyVertexAttributes;
    std::vector<InstanceAttributes> instanceUploadScratch;
    std::vector<GeometryAttributes> geometryUploadScratch;
    rtr::ReceiverUploadStorage<VertexAttributes> vertexUploadScratch;
    struct VertexUploadRun {const std::string* name;GeometryAttributes attributes;};
    std::vector<VertexUploadRun> vertexUploadRuns;
    std::vector<uint32_t> instanceUploadIndices,geometryUploadIndices;
    std::vector<uint64_t> instanceUploadMarks;
    uint64_t instanceUploadEpoch=0;
    std::vector<const std::string*> instanceNamesScratch;
    template<class T> static void UploadAttributeRuns(nvrhi::ICommandList* command,nvrhi::IBuffer* buffer,
            const std::vector<T>& values,std::vector<uint32_t>& indices){
        std::sort(indices.begin(),indices.end());
        for(size_t begin=0;begin<indices.size();){
            size_t end=begin+1;while(end<indices.size()&&indices[end]==indices[end-1]+1)++end;
            const size_t bytes=(end-begin)*sizeof(T);
            RtrDiagnostics::Scope upload(RtrDiagnostics::BufferUpload,end-begin,bytes,1,0,0,0,RtrDiagnostics::Topology,bytes);
            command->writeBuffer(buffer,values.data()+indices[begin],bytes,size_t(indices[begin])*sizeof(T));
            begin=end;
        }
    }
    rtr::AttributeRanges attributeRanges;
    RtrReceiverArena receiverArena;
    uint64_t attributeMigrationBytes=0,attributeTableVisits=0;
    void FreeAttributeRangeAt(uint32_t offset,uint32_t count){attributeRanges.Release(offset,count);}
    uint32_t AllocateAttributeRange(uint32_t count){return attributeRanges.Allocate(count);}
    void EnsureAttributeBuffer(nvrhi::IDevice* device,nvrhi::ICommandList* command,nvrhi::BufferHandle& buffer,size_t bytes,size_t stride,const char* name){
        bytes=std::max(bytes,stride);
        if(std::addressof(buffer)==std::addressof(baselineCoordinates)&&receiverArena.Ensure(device,buffer,bytes,stride,name))return;
        if(buffer&&buffer->getDesc().byteSize>=bytes)return;
        const size_t oldCapacity=buffer?buffer->getDesc().byteSize:0;
        const size_t capacity=rtr::AttributeBufferCapacity(bytes,oldCapacity,stride);
        nvrhi::BufferHandle next;
        try{next=Buffer(device,capacity,stride,name);}
        catch(const std::runtime_error& failure){
            uint64_t retiredBytes=0;for(const auto& old:retired)retiredBytes+=old.bytes;
            throw std::runtime_error(std::string(failure.what())+" liveBytes="+std::to_string(bytes)+" oldCapacityBytes="+std::to_string(oldCapacity)
                +" retiredBytes="+std::to_string(retiredBytes)+" reclaimerPendingBytes="+std::to_string(reclaimer->pendingBytes.load()));
        }
        if(buffer){auto copy=buffer->getDesc().byteSize;command->copyBuffer(next,0,buffer,0,copy);attributeMigrationBytes+=copy;Retire(device,{buffer});}
        buffer=next;
    }
    // Cumulative operational counts, independent of optional diagnostic recording.
    std::array<uint64_t,5> attributeWork{}; // layout builds, corners packed, instance writes, attribute bytes, local geometry writes
    void PackVertices(const std::string& name,size_t count,VertexAttributes* target){
        const auto baseline=meshBaselines.find(name);const auto colors=meshColors.find(name);
        if(baseline!=meshBaselines.end()&&baseline->second.size()!=count*2)throw std::invalid_argument("Baseline update changes geometry layout");
        if(colors!=meshColors.end()&&colors->second.size()!=count)throw std::invalid_argument("Vertex color update changes geometry layout");
        RtrInputSpan<uint32_t> indices,receiverColors;RtrInputSpan<float> receiverBaseline;
        if(auto receiver=meshReceivers.find(name);receiver!=meshReceivers.end()){
            const auto& value=receiver->second;
            if(value.indices.size()!=count)throw std::invalid_argument("Receiver update changes geometry layout");
            indices=value.indices;receiverBaseline=value.baseline;receiverColors=value.colors;
        }
        rtr::PackReceiverUpload(target,count,indices,receiverBaseline,receiverColors,
            baseline==meshBaselines.end()?nullptr:baseline->second.data(),
            colors==meshColors.end()?nullptr:colors->second.data());
        attributeWork[1]+=count;
    }
    void UploadVertexRuns(nvrhi::ICommandList* command,const std::unordered_set<std::string>& names){
        vertexUploadRuns.clear();
        for(const auto& name:names)if(auto found=geometrySlots.find(name);found!=geometrySlots.end())
            vertexUploadRuns.push_back({&found->first,found->second});
        std::sort(vertexUploadRuns.begin(),vertexUploadRuns.end(),[](const auto& a,const auto& b){return a.attributes.offset<b.attributes.offset;});
        // Coalesce authored adjacent slices only. NVRHI still owns staging,
        // fences and GPU resources; no second upload allocator is introduced.
        constexpr size_t batchCorners=1024*1024/sizeof(VertexAttributes);
        for(size_t begin=0;begin<vertexUploadRuns.size();){
            const size_t offset=vertexUploadRuns[begin].attributes.offset;
            size_t end=begin+1,corners=size_t(vertexUploadRuns[begin].attributes.triangles)*3;
            while(end<vertexUploadRuns.size()
                &&vertexUploadRuns[end].attributes.offset==offset+corners
                &&size_t(vertexUploadRuns[end].attributes.triangles)*3<=batchCorners-std::min(corners,batchCorners)){
                corners+=size_t(vertexUploadRuns[end].attributes.triangles)*3;++end;
            }
            vertexUploadScratch.reserve(corners);size_t written=0;
            for(size_t at=begin;at<end;++at){
                const auto& run=vertexUploadRuns[at];const size_t count=size_t(run.attributes.triangles)*3;
                PackVertices(*run.name,count,vertexUploadScratch.data()+written);written+=count;++attributeWork[4];
            }
            const size_t bytes=corners*sizeof(VertexAttributes);
            if(bytes){
                RtrDiagnostics::Scope upload(RtrDiagnostics::BufferUpload,corners,bytes,1,0,0,0,RtrDiagnostics::Attributes,bytes);
                command->writeBuffer(baselineCoordinates,vertexUploadScratch.data(),bytes,offset*sizeof(VertexAttributes));
                attributeWork[3]+=bytes;
            }
            begin=end;
        }
    }
    void ReleaseGeometryRanges(const GeometryAttributes& attributes){
        FreeAttributeRangeAt(attributes.offset,attributes.triangles*3);
        if(attributes.surfaceSelector&MixedSurfaceBit)
            surfaceRanges.Release(attributes.surfaceSelector&~MixedSurfaceBit,attributes.triangles);
    }
    bool SetSurfaceMapping(GeometryAttributes& attributes,rtr::upstream::MeshSurfaceSlots slots){
        const auto before=attributes.surfaceSelector;
        if(slots.mixed){
            if(slots.mixed->size()!=attributes.triangles)throw std::invalid_argument("Surface update changes triangle layout");
            // Mixed ranges are a subset of the live corner ranges, but churn can
            // leave holes. The tag bit is reserved even if the arena fragments.
            if(!(before&MixedSurfaceBit)){
                const auto offset=surfaceRanges.Allocate(attributes.triangles);
                if(uint64_t(offset)+attributes.triangles>MixedSurfaceBit)throw std::length_error("Triangle surfaces exceed selector capacity");
                attributes.surfaceSelector=MixedSurfaceBit|offset;
            }
            surfaceUploadRuns.push_back({attributes.surfaceSelector&~MixedSurfaceBit,slots.mixed});
        }else{
            if(before&MixedSurfaceBit)surfaceRanges.Release(before&~MixedSurfaceBit,attributes.triangles);
            attributes.surfaceSelector=slots.uniform;
        }
        return before!=attributes.surfaceSelector;
    }
    bool StageChangedSurfaces(){
        bool staged=false;
        for(const auto& name:dirtySurfaces){
            auto found=geometryIndices.find(name);
            if(found==geometryIndices.end()||!found->second.attributes)continue;
            auto& attributes=*found->second.attributes;
            if(!SetSurfaceMapping(attributes,surfaceSlots(name)))continue;
            geometryUploadScratch.at(found->second.index)=attributes;
            geometryUploadIndices.push_back(found->second.index);attributeWork[3]+=sizeof(attributes);staged=true;
        }
        dirtySurfaces.clear();return staged;
    }
    void UploadGeometryRows(nvrhi::ICommandList* command){
        const bool overlap=!geometryUploadIndices.empty();
        if(StageChangedSurfaces()&&overlap){
            std::sort(geometryUploadIndices.begin(),geometryUploadIndices.end());
            geometryUploadIndices.erase(std::unique(geometryUploadIndices.begin(),geometryUploadIndices.end()),geometryUploadIndices.end());
        }
        UploadAttributeRuns(command,geometryBaselines,geometryUploadScratch,geometryUploadIndices);
        geometryUploadIndices.clear();
    }
    void UploadSurfaceRuns(nvrhi::IDevice* device,nvrhi::ICommandList* command){
        EnsureAttributeBuffer(device,command,surfaceIndices,surfaceRanges.end*sizeof(uint32_t),sizeof(uint32_t),"Finite-signal triangle surfaces");
        std::sort(surfaceUploadRuns.begin(),surfaceUploadRuns.end(),[](const auto& a,const auto& b){return a.offset<b.offset;});
        for(size_t begin=0;begin<surfaceUploadRuns.size();){
            const auto& first=surfaceUploadRuns[begin];size_t count=first.slots->size(),end=begin+1;
            for(;end<surfaceUploadRuns.size();++end){
                const auto& next=surfaceUploadRuns[end];
                if(next.offset!=first.offset+count||count+next.slots->size()>262144)break;
                count+=next.slots->size();
            }
            const uint32_t* data=first.slots->data();
            if(end>begin+1){
                surfaceUploadScratch.clear();surfaceUploadScratch.reserve(count);
                for(size_t i=begin;i<end;++i){const auto& slots=*surfaceUploadRuns[i].slots;
                    surfaceUploadScratch.insert(surfaceUploadScratch.end(),slots.begin(),slots.end());}
                data=surfaceUploadScratch.data();
            }
            const size_t bytes=count*sizeof(uint32_t);
            RtrDiagnostics::Scope upload(RtrDiagnostics::BufferUpload,count,bytes,1,0,0,0,RtrDiagnostics::Material|RtrDiagnostics::Attributes,bytes);
            command->writeBuffer(surfaceIndices,data,bytes,size_t(first.offset)*sizeof(uint32_t));attributeWork[3]+=bytes;begin=end;
        }
        if(!surfaceUploadRuns.empty())++metadataUploads;
        surfaceUploadRuns.clear();
    }
    std::vector<uint8_t> applicationData;
    std::vector<RtrNativeApplicationRange> applicationDirtyRanges;
    uint64_t applicationUploadedBytes=0,applicationUploadCalls=0,applicationPatches=0;
    bool lookupDirty=true,applicationDirty=true;
    void PatchApplication(uint64_t generation,size_t offset,const std::vector<uint8_t>& bytes){
        // Public Java publications require strictly increasing generations. Their
        // bounded uploader may emit several disjoint slices of that same generation.
        if(generation==0||generation<publication)throw std::invalid_argument("Application patch generation cannot precede the resident publication");
        auto next=RtrMergeApplicationRange(applicationDirtyRanges,offset,bytes.size(),applicationData.size());
        // All validation/allocation precedes mutation, including the dirty-range metadata.
        std::copy(bytes.begin(),bytes.end(),applicationData.begin()+offset);
        applicationDirtyRanges=std::move(next);publication=generation;++applicationPatches;
    }
    // Baseline float2[256], followed by packed host-response RGB[256]. The
    // Java contract requires an explicit table before selecting response mode.
    std::array<float2,640> baselineLookup=rtr::DefaultHostResponseLookup<float2>();
    nvrhi::IBuffer* previousSceneInstances=nullptr;
    nvrhi::IBuffer* previousSceneGeometry=nullptr;
    size_t previousInstanceCount=0,previousGeometryCount=0;
    struct Retired {std::vector<nvrhi::BufferHandle> buffers;std::vector<nvrhi::TextureHandle> textures;std::vector<nvrhi::ComputePipelineHandle> pipelines;std::vector<nvrhi::BindingSetHandle> bindings;nvrhi::EventQueryHandle done,computeDone;uint64_t bytes=0;};
    std::vector<Retired> retired;
    RtrNativeLightingPass(){retired.reserve(64);}
    std::shared_ptr<RtrResourceReclaimer> reclaimer=std::make_shared<RtrResourceReclaimer>();
    void PollRetired(nvrhi::IDevice* device){
        size_t budget=2;
        RtrDiagnostics::Scope maintenance(RtrDiagnostics::ResourceRetirement);
        for(auto i=retired.begin();i!=retired.end()&&budget&&reclaimer->Available();){
            bool done;{RtrDiagnostics::Scope poll(RtrDiagnostics::CompletionPoll,2);done=device->pollEventQuery(i->done)&&device->pollEventQuery(i->computeDone);}
            if(!done)break;
            RtrDiagnostics::Scope transfer(RtrDiagnostics::ReclaimEnqueue,1,0,1,0,0,0,0,i->bytes);
            if(!reclaimer->Enqueue(*i,i->bytes))break;i=retired.erase(i);--budget;
        }
    }
    void Configure(const std::vector<float>& parameters){
        if(parameters.size()!=98&&parameters.size()!=99&&parameters.size()!=103)throw std::invalid_argument("Invalid native-lighting parameter count");
        for(auto v:parameters)if(!std::isfinite(v))throw std::invalid_argument("Non-finite native-lighting parameter");
        auto integer=[&](size_t i,uint32_t minimum,uint32_t maximum){float value=parameters[i];
            if(value<float(minimum)||value>float(maximum)||float(uint32_t(value))!=value)throw std::invalid_argument("Invalid native-lighting integer parameter");return uint32_t(value);};
        uint32_t w=integer(40,1,16384),h=integer(41,1,16384),outputs=integer(42,1,ContourMask|RefinementMask|DielectricMask|LegacySignalMask),samples=integer(43,0,8);
        if((outputs&ContourMask)&&(!(outputs&1)||(outputs&32)))throw std::invalid_argument("Combined shadow contours require direct gain and replace directional penumbra");
        const bool separateAlbedo=parameters.size()>=99&&integer(98,0,1)!=0;
        if(separateAlbedo&&(!(outputs&2)||samples!=0))
            throw std::invalid_argument("Material-independent diffuse output requires INDIRECT_DIFFUSE and zero GI samples");
        if((outputs&RefinementMask)&&!(outputs&DielectricMask))throw std::invalid_argument("Dielectric refinement requires its coarse plane");
        if((outputs&48)&&!(outputs&1))throw std::invalid_argument("Directional lighting evidence requires direct gain");
        if(parameters[85]<0)throw std::invalid_argument("Invalid directional source angular radius");
        if(parameters[88]<0||parameters[88]>1||parameters[89]<=0)
            throw std::invalid_argument("Invalid diffuse sky occlusion parameters");
        if(parameters[92]<0||parameters[93]>1||parameters[92]>=parameters[93]
            ||parameters[94]<0||parameters[94]>65504)throw std::invalid_argument("Invalid native wet-film roughness response");
        if(parameters[56]<=0||parameters[57]<0||parameters[58]<=0||parameters[58]>.1f)
            throw std::invalid_argument("Invalid native-lighting GI budget or offset");
        if(parameters[47]<0||parameters[47]>1||parameters[55]<0||parameters[55]>1)
            throw std::invalid_argument("Style directional weights must be in [0,1]");
        Constants prepared;std::copy_n(parameters.begin(),prepared.words.size(),prepared.words.begin());
        if(parameters.size()==103){
            std::copy_n(parameters.begin()+99,4,prepared.exteriorMedium.begin());
            for(auto value:prepared.exteriorMedium)if(value<0)throw std::invalid_argument("Exterior medium parameters must be nonnegative");
        }
        if(outputs&(ContourMask|RefinementMask)){
            const uint32_t vw=integer(96,0,16384),vh=integer(97,0,16384);
            if(outputs&ContourMask){prepared.opticalViewport[0]=vw;prepared.opticalViewport[1]=vh;}
            if((outputs&RefinementMask)&&vw>=w&&vh>=h&&vw<=4*w&&vh<=4*h&&(vw>w||vh>h)){
                const uint32_t rays=((vw+w-1)/w)*((vh+h-1)/h);
                const uint32_t atlasTexels=w*h-(w*h+3)/4;
                // Bound work independently of the number of discontinuities and the display size.
                const uint32_t jobs=std::min({atlasTexels/rays,vw*vh/(32*rays),16384u});
                if(jobs)prepared.opticalViewport={vw,vh,jobs,std::min(atlasTexels-jobs*rays,131072u)};
            }
            if(!prepared.opticalViewport[2])outputs&=~RefinementMask;
        }
        auto* integers=reinterpret_cast<uint32_t*>(prepared.words.data());integers[40]=w;integers[41]=h;integers[42]=outputs;integers[43]=samples;
        // Counter enable is not a float identity payload. The caller updates it
        // from the actual diagnostic setting, separately from required state.
        integers[72]=0;integers[73]=uint32_t(publication);integers[74]=uint32_t(publication>>32);integers[75]=0;
        for(size_t i=76;i<80;i++)integers[i]=0;
        if(materialIndependentDiffuse!=separateAlbedo)retainedSignals=false;
        materialIndependentDiffuse=separateAlbedo;
        constants=prepared;cameraVolumes.reset();active=true;
        static const bool traceRequested=RtrVisibilityTrace::Requested();
        if(traceRequested&&SparseVisibilityOpted())visibilityHistory.trace.enabled=true;
    }
    static nvrhi::BufferHandle Buffer(nvrhi::IDevice* device,size_t bytes,size_t stride,const char* name,bool raw=false){
        nvrhi::BufferDesc desc;desc.byteSize=std::max<size_t>(bytes,stride?stride:4);desc.structStride=uint32_t(stride);
        desc.debugName=name;desc.initialState=nvrhi::ResourceStates::ShaderResource;desc.keepInitialState=true;desc.canHaveRawViews=raw;
        auto buffer=device->createBuffer(desc);if(!buffer)throw std::runtime_error(RtrAllocationFailure(device,name,desc.byteSize));return buffer;
    }
    void Retire(nvrhi::IDevice* device,std::vector<nvrhi::BufferHandle> buffers,std::vector<nvrhi::TextureHandle> textures={}){
        PollRetired(device);if(retired.size()>=64)throw std::runtime_error("Lighting retirement capacity exhausted");
        Retired old;old.buffers=std::move(buffers);old.textures=std::move(textures);
        // NVRHI binding sets own their resources. An inactive variant (for
        // example DEEP after it is disabled) must not pin a replaced buffer.
        // Preserve unrelated caches and let NVRHI retain submitted bindings
        // until GPU completion; release our cache references on the reclaimer.
        auto retireBindings=[&](RtrCachedBindings& cache){
            if(!cache.value)return;const auto* desc=cache.value->getDesc();if(!desc)return;
            for(const auto& item:desc->bindings){
                bool matches=false;
                for(const auto& buffer:old.buffers)if(buffer&&item.resourceHandle==buffer.operator->()){matches=true;break;}
                if(!matches)for(const auto& texture:old.textures)if(texture&&item.resourceHandle==texture.operator->()){matches=true;break;}
                if(matches){old.bindings.push_back(std::move(cache.value));return;}
            }
        };
        retireBindings(dispatchBindings);retireBindings(encodeBindings);retireBindings(penumbraDispatchBindings);
        retireBindings(dielectricDispatchBindings);
        retireBindings(dielectricClassifyBindings);retireBindings(dielectricRefineBindings);
        for(const auto& buffer:old.buffers)if(buffer)directionalFlux.RetireBindingFor(buffer,nullptr,old.bindings);
        for(const auto& texture:old.textures)if(texture)directionalFlux.RetireBindingFor(nullptr,texture,old.bindings);
        for(auto& cache:sourceHistoryBindings)retireBindings(cache);
        for(auto& cache:apertureField.bindings)retireBindings(cache);
        for(auto& cache:apertureField.contourBindings)retireBindings(cache);
        for(auto& cache:visibilityHistory.bindings)retireBindings(cache);
        retireBindings(reconstruction.resolveBindings);retireBindings(reconstruction.reduceBindings);retireBindings(reconstruction.upsampleBindings);
        for(auto& b:old.buffers)if(b)old.bytes+=b->getDesc().byteSize;
        old.done=device->createEventQuery();old.computeDone=device->createEventQuery();
        if(!old.done||!old.computeDone)throw std::runtime_error("Lighting completion query allocation failed");
        device->setEventQuery(old.done,nvrhi::CommandQueue::Graphics);device->setEventQuery(old.computeDone,nvrhi::CommandQueue::Compute);retired.push_back(std::move(old));
    }
    static nvrhi::ComputePipelineHandle CreateLightingPipeline(nvrhi::IDevice* device,const nvrhi::ComputePipelineDesc& desc,
        const char* name,unsigned variant=0){
        if(!desc.CS)throw std::runtime_error(std::string("Missing precompiled lighting shader: ")+name);
        using Clock=std::chrono::steady_clock;
        std::fprintf(stderr,"RTXPT lighting PSO begin: %s variant=%u\n",name,variant);
        std::fflush(stderr);
        const auto start=Clock::now();
        rtr::upstream::startup::NamedPso active(std::string(name) + " #" + std::to_string(variant));
        auto result=device->createComputePipeline(desc);
        const auto elapsed=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        std::fprintf(stderr,"RTXPT lighting PSO end: %s variant=%u ms=%.3f ready=%d\n",name,variant,elapsed,result?1:0);
        std::fflush(stderr);
        return result;
    }
    void PrepareChannelMaximum(nvrhi::IDevice* device, donut::engine::ShaderFactory& factory,
            nvrhi::IBindingLayout* bindless, unsigned variant, bool direct, unsigned instrumented) {
        auto& pipeline = direct ? directChannelPipelines[variant] : channelMaxPipelines[instrumented * 8 + variant];
        if (pipeline) return;
        // Single-group direct uses the uniform analytic-count guard in the shader.
        // Both dispatch slots share a PSO, including when a host adds its first analytic light.
        if (direct && variant == 3) {
            if (!directChannelPipelines[1]) PrepareChannelMaximum(device, factory, bindless, 1, true, instrumented);
            pipeline = directChannelPipelines[1];
            return;
        }
        const char* capacity = variant >= 6 ? "2" : variant >= 4 ? "4" : (variant & 1) ? "1" : "32";
        const bool hasAnalytic = variant >= 4 ? !(variant & 1) : !(variant & 2);
        const std::vector<donut::engine::ShaderMacro> macros{{"RTR_LIGHT_GROUP_CAPACITY", capacity},
            {"RTR_ANALYTIC_LIGHTS", hasAnalytic ? "1" : "0"},
            {"RTR_WORK_STATISTICS", instrumented ? "1" : "0"}, {"RTR_MAX_COMPOSITION", "2"}};
        nvrhi::ComputePipelineDesc desc;
        desc.bindingLayouts = {layout, bindless};
        desc.CS = factory.CreateShader(direct && (variant == 1 || variant == 3)
            ? "app/ProcessingPasses/RtrSingleGroupLighting.hlsl"
            : direct ? "app/ProcessingPasses/RtrNativeDirectLighting.hlsl" : "app/ProcessingPasses/RtrNativeLighting.hlsl",
            "main", &macros, nvrhi::ShaderType::Compute);
        pipeline = CreateLightingPipeline(device, desc, direct ? "direct-channel-maximum" : "channel-maximum",
            instrumented * 8 + variant);
        if (!pipeline) throw std::runtime_error("Channel-maximum lighting pipeline unavailable");
    }

    bool SparseVisibilityOpted()const{
        const float policy=constants.words[71];constexpr uint32_t sparseVisibilityBit=4;
        return policy>=0&&policy<16777216.f&&float(uint32_t(policy))==policy&&(uint32_t(policy)&sparseVisibilityBit);
    }
    bool SparseDirectEligible(bool authoritative,bool maximum)const{
        return authoritative&&SparseVisibilityOpted()&&(mask&1u)&&UseDirectPipeline(maximum)&&!workStatisticsEnabled;
    }
    void DenseVisibilityFallback(const std::runtime_error& error){
        std::fprintf(stderr,"RTXPT sparse direct unavailable; using dense direct: %s\n",error.what());
        sparseDirectUnavailable=true;visibilityHistory.Invalidate(RtrVisibilityTrace::Fallback);
    }
    void PrewarmDirectChannelMaximum(nvrhi::IDevice* device, donut::engine::ShaderFactory& factory,
            nvrhi::IBindingLayout* bindless,bool authoritative) {
        if (!RtrSparseLighting::ChannelExecutorEnabled()) return;
        // Warm the single-group variants for scenes with and without analytic lights.
        // Prepare selects larger capacities when the published scene requires them.
        if(SparseDirectEligible(authoritative,false)&&!sparseDirectUnavailable){
            try{
                PrepareSparseDirectPipeline(device,factory,bindless,0,true,false);
                for(unsigned variant:{1u,3u})PrepareSparseDirectPipeline(device,factory,bindless,variant,false,true);
                return;
            }catch(const std::runtime_error& error){DenseVisibilityFallback(error);}
        }
        for (unsigned variant : {1u, 3u})
            PrepareChannelMaximum(device, factory, bindless, variant, true, 0);
        if(layout)apertureField.Prepare(device,factory,layout,bindless,0,0);
    }

    // PSO-only: empty-scene and explicit startup prewarm hit the very same
    // cache entries as production. Neither owns history images or a CB.
    nvrhi::ComputePipelineHandle PrepareSparseDirectPipeline(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,
            nvrhi::IBindingLayout* bindless,unsigned variant,bool directional,bool channel){
        auto& h=visibilityHistory;h.PrepareLayout(device);
        auto& target=directional?sparseDirectional:(channel?sparseDirectChannel:sparseDirectSum)[variant];
        if(!target){
            const char* capacity=variant>=6?"2":variant>=4?"4":(variant&1)?"1":"32";
            const bool analytic=variant>=4?!(variant&1):!(variant&2);
            const std::vector<donut::engine::ShaderMacro> macros{{"RTR_LIGHT_GROUP_CAPACITY",capacity},
                {"RTR_ANALYTIC_LIGHTS",analytic?"1":"0"},{"RTR_WORK_STATISTICS","0"},{"RTR_MAX_COMPOSITION",channel?"2":"0"}};
            nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={layout,bindless,h.layout};
            pso.CS=factory.CreateShader(directional?"app/ProcessingPasses/RtrNativeSparseDirectionalLighting.hlsl"
                :"app/ProcessingPasses/RtrNativeSparseDirectLighting.hlsl","main",directional?nullptr:&macros,nvrhi::ShaderType::Compute);
            target=CreateLightingPipeline(device,pso,directional?"sparse-directional-direct":channel?"sparse-direct-channel-maximum":"sparse-direct-sum",variant);
            if(!target)throw std::runtime_error("Sparse direct lighting pipeline unavailable");
        }
        return target;
    }

    void PrepareLightingQueue(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,
            nvrhi::IBindingLayout* bindless,bool timed){
        using Item=nvrhi::BindingLayoutItem;
        auto prepare=[&](LightingQueuePass& pass,nvrhi::BindingLayoutDesc desc,const char* shader,
                const char* name,bool withBindless,bool diagnostic){
            if(pass.pipeline)return;
            nvrhi::ShaderDesc compute;compute.setShaderType(nvrhi::ShaderType::Compute);
            if(diagnostic){
                desc.bindings.push_back(Item::TypedBuffer_UAV(RtrInternalGpuTiming::ExtensionSlot));
                compute.setHlslExtensionsUAV(RtrInternalGpuTiming::ExtensionSlot);
            }
            pass.layout=device->createBindingLayout(desc);
            nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={pass.layout};
            if(withBindless)pso.bindingLayouts.push_back(bindless);
            pso.CS=factory.CreateShader(shader,"main",nullptr,compute);
            if(!pass.layout||!pso.CS)throw std::runtime_error("Lighting queue shader or layout unavailable");
            pass.pipeline=CreateLightingPipeline(device,pso,name);
            if(!pass.pipeline)throw std::runtime_error("Lighting queue pipeline unavailable");
        };
        auto classify=*layout->getDesc(),shade=classify;
        classify.bindings.push_back(Item::StructuredBuffer_UAV(21));
        classify.bindings.push_back(Item::RawBuffer_UAV(22));
        classify.bindings.push_back(Item::StructuredBuffer_UAV(23));
        shade.bindings.push_back(Item::StructuredBuffer_SRV(21));
        shade.bindings.push_back(Item::RawBuffer_SRV(22));
        shade.bindings.push_back(Item::StructuredBuffer_SRV(23));
        shade.bindings.push_back(Item::PushConstants(1,4));
        nvrhi::BindingLayoutDesc args;args.visibility=nvrhi::ShaderType::Compute;
        args.bindings={Item::RawBuffer_SRV(22),Item::RawBuffer_UAV(23)};
        prepare(lightClassify[0],classify,"app/ProcessingPasses/RtrLightingQueueClassify.hlsl","lighting-queue-classify",true,false);
        prepare(lightArgs,args,"app/ProcessingPasses/RtrLightingQueueArgs.hlsl","lighting-queue-args",false,false);
        prepare(lightShade[0],shade,"app/ProcessingPasses/RtrLightingQueueShade.hlsl","lighting-queue-shade",true,false);
        if(timed){
            prepare(lightClassify[1],classify,"app/ProcessingPasses/RtrTimedLightingQueueClassify.hlsl","timed-lighting-queue-classify",true,true);
            prepare(lightShade[1],shade,"app/ProcessingPasses/RtrTimedLightingQueueShade.hlsl","timed-lighting-queue-shade",true,true);
        }
        if(!lightCounts){
            lightCounts=device->createBuffer(nvrhi::BufferDesc().setByteSize(LightingBins*sizeof(uint32_t)).setCanHaveRawViews(true)
                .setCanHaveUAVs(true).setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true));
            nvrhi::BufferDesc indirect;indirect.byteSize=LightingBins*sizeof(nvrhi::DispatchIndirectArguments);indirect.isDrawIndirectArgs=true;
            indirect.canHaveRawViews=indirect.canHaveUAVs=true;indirect.initialState=nvrhi::ResourceStates::IndirectArgument;indirect.keepInitialState=true;
            lightDispatch=device->createBuffer(indirect);
            if(!lightCounts||!lightDispatch)throw std::runtime_error("Lighting queue resources unavailable");
        }
        const uint64_t pixels=uint64_t(width)*height;
        if(pixels>lightQueueCapacity){
            auto make=[&](uint32_t stride,uint64_t count){
                return device->createBuffer(nvrhi::BufferDesc().setByteSize(stride*count).setStructStride(stride)
                    .setCanHaveUAVs(true).setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true));
            };
            auto receivers=make(LightingReceiverStride,pixels),indices=make(sizeof(uint32_t),pixels*LightingBins);
            if(!receivers||!indices)throw std::runtime_error("Lighting queue pixel allocation failed");
            if(lightReceivers)Retire(device,{lightReceivers,lightPixels});
            lightReceivers=std::move(receivers);lightPixels=std::move(indices);lightQueueCapacity=pixels;
        }
    }

    void RecordLightingQueue(nvrhi::IDevice* device,nvrhi::ICommandList* command,nvrhi::IBindingSet* bindless,
            const nvrhi::BindingSetDesc& bindings,bool timed,int parent){
        using Item=nvrhi::BindingSetItem;
        // RtrReceiverLattice.hlsli classifies one 22x22 tile per group.
        constexpr uint32_t latticeTile=22;
        auto classifyScope=RtrGpuProfile::Begin(command,"NativeLightingQueueClassify",parent);
        command->clearBufferUInt(lightCounts,0);
        auto classify=bindings;
        classify.bindings.push_back(Item::StructuredBuffer_UAV(21,lightReceivers));
        classify.bindings.push_back(Item::RawBuffer_UAV(22,lightCounts));
        classify.bindings.push_back(Item::StructuredBuffer_UAV(23,lightPixels));
        auto& c=lightClassify[timed];
        nvrhi::ComputeState stage;stage.pipeline=c.pipeline;
        stage.bindings={c.bindings.Get(device,timed?internalTiming.Bindings(classify):classify,c.layout),bindless};
        command->setComputeState(stage);command->dispatch((width+latticeTile-1)/latticeTile,(height+latticeTile-1)/latticeTile);
        RtrGpuProfile::End(command,classifyScope);
        auto argsScope=RtrGpuProfile::Begin(command,"NativeLightingQueueArgs",parent);
        nvrhi::BindingSetDesc args;args.bindings={Item::RawBuffer_SRV(22,lightCounts),Item::RawBuffer_UAV(23,lightDispatch)};
        stage.pipeline=lightArgs.pipeline;stage.bindings={lightArgs.bindings.Get(device,args,lightArgs.layout)};
        command->setComputeState(stage);command->dispatch(1);
        RtrGpuProfile::End(command,argsScope);
        auto shadeScope=RtrGpuProfile::Begin(command,"NativeLightingQueueShade",parent);
        auto shade=bindings;
        shade.bindings.push_back(Item::StructuredBuffer_SRV(21,lightReceivers));
        shade.bindings.push_back(Item::RawBuffer_SRV(22,lightCounts));
        shade.bindings.push_back(Item::StructuredBuffer_SRV(23,lightPixels));
        shade.bindings.push_back(Item::PushConstants(1,4));
        auto& s=lightShade[timed];stage.pipeline=s.pipeline;stage.indirectParams=lightDispatch;
        stage.bindings={s.bindings.Get(device,timed?internalTiming.Bindings(shade):shade,s.layout),bindless};
        command->setComputeState(stage);
        for(uint32_t bin=0;bin<LightingBins;++bin){
            command->setPushConstants(&bin,sizeof(bin));
            command->dispatchIndirect(bin*sizeof(nvrhi::DispatchIndirectArguments));
        }
        RtrGpuProfile::End(command,shadeScope);
    }

    void Prepare(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,nvrhi::IBindingLayout* bindlessLayout,
            const RtrSparseLighting* sources,uint32_t analyticCount,bool authoritativeVisibility,bool hasGeometry){
        dielectricProbe.Poll();
        internalTiming.Poll();
        if(localReplaySamples)replayCheck.Poll(device);
        // Retirement must advance on stable and empty frames too. Polling only
        // from Retire keeps the final replaced buffers alive indefinitely once
        // growth stops; the same two-queue completion checks remain mandatory.
        PollRetired(device);
        if(!layout){
            RtrDiagnostics::Scope initialize(RtrDiagnostics::LightingInitialize);
            nvrhi::BindingLayoutDesc desc;desc.visibility=nvrhi::ShaderType::Compute;
            desc.bindings={nvrhi::BindingLayoutItem::ConstantBuffer(0),nvrhi::BindingLayoutItem::RayTracingAccelStruct(0),
                nvrhi::BindingLayoutItem::StructuredBuffer_SRV(1),nvrhi::BindingLayoutItem::StructuredBuffer_SRV(2),
                nvrhi::BindingLayoutItem::StructuredBuffer_SRV(3),nvrhi::BindingLayoutItem::StructuredBuffer_SRV(4),
                nvrhi::BindingLayoutItem::StructuredBuffer_SRV(5),nvrhi::BindingLayoutItem::StructuredBuffer_SRV(6),
                nvrhi::BindingLayoutItem::StructuredBuffer_SRV(7),nvrhi::BindingLayoutItem::StructuredBuffer_SRV(8),
                nvrhi::BindingLayoutItem::RawBuffer_SRV(9),nvrhi::BindingLayoutItem::StructuredBuffer_SRV(10),nvrhi::BindingLayoutItem::StructuredBuffer_SRV(11),
                nvrhi::BindingLayoutItem::StructuredBuffer_SRV(12),
                nvrhi::BindingLayoutItem::StructuredBuffer_SRV(13),
                nvrhi::BindingLayoutItem::Sampler(0),nvrhi::BindingLayoutItem::Texture_UAV(0),nvrhi::BindingLayoutItem::Texture_UAV(1),
                nvrhi::BindingLayoutItem::Texture_UAV(2),nvrhi::BindingLayoutItem::Texture_UAV(3),nvrhi::BindingLayoutItem::RawBuffer_UAV(4),
                nvrhi::BindingLayoutItem::Texture_UAV(12)};
            for(uint32_t i=0;i<8;++i)desc.bindings.push_back(nvrhi::BindingLayoutItem::Sampler(i+1));
            desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(13));
            auto preparedLayout=device->createBindingLayout(desc);
            if(!preparedLayout)throw std::runtime_error("Could not prepare native-lighting bindings");
            nvrhi::BufferDesc cb;cb.byteSize=sizeof(Constants);cb.isConstantBuffer=true;cb.debugName="Native lighting parameters";
            cb.initialState=nvrhi::ResourceStates::ConstantBuffer;cb.keepInitialState=true;constantBuffer=device->createBuffer(cb);
            application=Buffer(device,4,0,"Native lighting application data",true);
            lookup=Buffer(device,sizeof(baselineLookup),sizeof(float2),"Native lighting baseline lookup");
            nvrhi::BufferDesc counter;counter.byteSize=48;counter.canHaveRawViews=counter.canHaveUAVs=true;
            counter.debugName="Native lighting work counters";counter.initialState=nvrhi::ResourceStates::UnorderedAccess;counter.keepInitialState=true;work=device->createBuffer(counter);
            auto td=nvrhi::TextureDesc().setWidth(1).setHeight(1).setFormat(nvrhi::Format::RGBA16_FLOAT).setIsUAV(true)
                .setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true);
            dummyColor=device->createTexture(td);td.format=nvrhi::Format::RGBA32_UINT;dummyIdentity=device->createTexture(td);
            if(!constantBuffer||!application||!lookup||!work||!dummyColor||!dummyIdentity)
                throw std::runtime_error("Could not allocate native-lighting common resources");
            layout=preparedLayout;
        }
        const auto* integers=reinterpret_cast<const uint32_t*>(constants.words.data());
        const bool extentChanged=width!=integers[40]||height!=integers[41];
        if(extentChanged||((mask^integers[42])&(LegacySignalMask|ContourMask))){
            std::array<nvrhi::TextureHandle,DielectricSignal> next{};
            for(unsigned i=0;i<next.size();i++)if((integers[42]&((1u<<i)|(i==5?ContourMask:0)))!=0){
                auto desc=nvrhi::TextureDesc().setWidth(integers[40]).setHeight(integers[41])
                    .setFormat(i==3?nvrhi::Format::RGBA32_UINT:i==2?nvrhi::Format::RGBA32_FLOAT:nvrhi::Format::RGBA16_FLOAT).setIsUAV(true)
                    .setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true);
                desc.debugName="Native lighting requested signal";next[i]=device->createTexture(desc);
                if(!next[i])throw std::runtime_error("Could not allocate native-lighting output");
            }
            nvrhi::TextureHandle evidence;
            if(next[5]){
                auto desc=next[5]->getDesc();desc.format=nvrhi::Format::RGBA32_FLOAT;desc.debugName="Directional shadow evidence";
                evidence=device->createTexture(desc);
                if(!evidence)throw std::runtime_error("Could not allocate directional shadow evidence");
            }
            Retire(device,{}, {direct,indirect,geometry,identity,directionalSpecular,sunPenumbra,sunEvidence});
            direct=next[0];indirect=next[1];geometry=next[2];identity=next[3];directionalSpecular=next[4];sunPenumbra=next[5];sunEvidence=evidence;
        }
        if(extentChanged||((mask^integers[42])&DielectricMask)){
            nvrhi::TextureHandle next;
            if(integers[42]&DielectricMask){
                auto desc=nvrhi::TextureDesc().setWidth(integers[40]).setHeight(integers[41])
                    .setFormat(nvrhi::Format::RGBA32_FLOAT).setIsUAV(true)
                    .setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true);
                desc.debugName="Dielectric radiance and camera-ray distance";
                next=device->createTexture(desc);
                if(!next)throw std::runtime_error("Could not allocate dielectric radiance output");
            }
            if(dielectricRadiance)Retire(device,{}, {dielectricRadiance});
            dielectricRadiance=std::move(next);
        }
        if(extentChanged||((mask^integers[42])&RefinementMask)){
            nvrhi::TextureHandle next,detail;
            if(integers[42]&RefinementMask){
                auto desc=dielectricRadiance->getDesc();desc.debugName="Sparse exact-pixel dielectric radiance";
                next=device->createTexture(desc);
                if(!next)throw std::runtime_error("Could not allocate dielectric refinement atlas");
                desc.format=nvrhi::Format::R32_FLOAT;desc.debugName="Dielectric disocclusion classification";
                detail=device->createTexture(desc);
                if(!detail)throw std::runtime_error("Could not allocate dielectric disocclusion mask");
            }
            if(dielectricDetailMask)Retire(device,{}, {dielectricDetailMask});
            dielectricDetailMask=std::move(detail);
            if(dielectricRefinement)Retire(device,{}, {dielectricRefinement});
            dielectricRefinement=std::move(next);
        }
        const uint32_t refinementWords=4+constants.opticalViewport[2]+constants.opticalViewport[3]+2*((integers[40]*integers[41]+255)/256);
        if(dielectricRefinement&&refinementCapacity<refinementWords){
            nvrhi::BufferDesc desc;desc.byteSize=size_t(refinementWords)*sizeof(uint32_t);
            desc.canHaveUAVs=true;desc.canHaveRawViews=true;
            desc.initialState=nvrhi::ResourceStates::UnorderedAccess;desc.keepInitialState=true;
            desc.debugName="Dielectric refinement job queue";
            auto next=device->createBuffer(desc);
            if(!next)throw std::runtime_error("Could not allocate dielectric refinement jobs");
            if(dielectricRefinementJobs)Retire(device,{dielectricRefinementJobs});
            dielectricRefinementJobs=std::move(next);refinementCapacity=refinementWords;
        }
        if(dielectricRefinement&&!dielectricRefinementDispatch){
            nvrhi::BufferDesc desc;desc.byteSize=sizeof(nvrhi::DispatchIndirectArguments);
            desc.canHaveUAVs=true;desc.canHaveRawViews=true;desc.isDrawIndirectArgs=true;
            desc.initialState=nvrhi::ResourceStates::IndirectArgument;desc.keepInitialState=true;
            desc.debugName="Dielectric refinement indirect dispatch";
            dielectricRefinementDispatch=device->createBuffer(desc);
            if(!dielectricRefinementDispatch)throw std::runtime_error("Could not allocate dielectric refinement dispatch arguments");
        }
        if(extentChanged||mask!=integers[42])retainedSignals=false;
        width=integers[40];height=integers[41];mask=integers[42];
        if(extentChanged||!indirect||!mediumTraversalCount){
            std::vector<nvrhi::TextureHandle> opticalBins;
            for(auto* bin:{&directionalFlux.bins,&directionalFlux.directionalBins,&directionalFlux.exactBins,&directionalFlux.receiverGuide})
                if(*bin)opticalBins.push_back(std::exchange(*bin,{}));
            if(!opticalBins.empty())Retire(device,{},std::move(opticalBins));
        }
        if(indirect&&mediumTraversalCount&&(!directionalFlux.triangles.Empty()||constants.words[47]>0||constants.words[55]>0))
            directionalFlux.Prepare(device,factory,layout,bindlessLayout);
        singleOpticalChannelGroup=dielectricRadiance&&analyticCount<=1&&sources&&sources->SingleGroup()
            &&(sources->records.empty()||sources->ChannelExecutor());
        auto createOpticalPipeline=[&](nvrhi::IBindingLayout* passLayout,const char* pass,const char* name,bool trace,bool specialize){
            nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={passLayout};
            if(trace)pso.bindingLayouts.push_back(bindlessLayout);
            std::vector<donut::engine::ShaderMacro> macros{{"RTR_DIELECTRIC_PASS",pass}};
            if(specialize)macros.push_back({"RTR_OPTICAL_SINGLE_CHANNEL_GROUP","1"});
            pso.CS=factory.CreateShader("app/ProcessingPasses/RtrNativeDielectric.hlsl","main",&macros,nvrhi::ShaderType::Compute);
            auto pipeline=CreateLightingPipeline(device,pso,name,specialize?1:0);
            if(!pipeline)throw std::runtime_error(std::string("Could not prepare ")+name);
            return pipeline;
        };
        if(dielectricRadiance&&!dielectricLayout){
            auto desc=*layout->getDesc();
            desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(DielectricUav));
            desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(20));
            desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_SRV(DielectricSkySrv));
            auto nextLayout=device->createBindingLayout(desc);
            if(!nextLayout)throw std::runtime_error("Could not prepare dielectric radiance bindings");
            dielectricLayout=nextLayout;
        }
        auto& coarsePipeline=dielectricPipelines[singleOpticalChannelGroup];
        if(dielectricRadiance&&!coarsePipeline)
            coarsePipeline=createOpticalPipeline(dielectricLayout,"0","dielectric-radiance",true,singleOpticalChannelGroup);
        if(dielectricRadiance&&!dielectricProbe.pipeline&&dielectricProbe.NeedsPipeline()){
            auto desc=*dielectricLayout->getDesc();
            desc.bindings.push_back(nvrhi::BindingLayoutItem::RawBuffer_UAV(RtrDielectricProbe::UavSlot));
            auto nextLayout=device->createBindingLayout(desc);
            if(!nextLayout)throw std::runtime_error("Could not prepare dielectric probe bindings");
            nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={nextLayout,bindlessLayout};
            std::vector<donut::engine::ShaderMacro> macros{{"RTR_DIELECTRIC_PASS","1"}};
            pso.CS=factory.CreateShader("app/ProcessingPasses/RtrNativeDielectric.hlsl","main",&macros,nvrhi::ShaderType::Compute);
            auto nextPipeline=CreateLightingPipeline(device,pso,"dielectric-probe");
            if(!nextPipeline)throw std::runtime_error("Could not prepare dielectric probe pipeline");
            dielectricProbe.layout=nextLayout;dielectricProbe.pipeline=nextPipeline;
        }
        if(dielectricRefinement&&!dielectricClassifyPipeline){
            nvrhi::BindingLayoutDesc classify;classify.visibility=nvrhi::ShaderType::Compute;
            classify.bindings={nvrhi::BindingLayoutItem::ConstantBuffer(0),nvrhi::BindingLayoutItem::Texture_SRV(CoarseDielectricSrv),
                nvrhi::BindingLayoutItem::Texture_SRV(18),
                nvrhi::BindingLayoutItem::Texture_UAV(RefinementUav),nvrhi::BindingLayoutItem::RawBuffer_UAV(RefinementJobsUav),
                nvrhi::BindingLayoutItem::RawBuffer_UAV(RefinementDispatchUav)};
            auto classifyLayout=device->createBindingLayout(classify);
            auto refine=*dielectricLayout->getDesc();
            refine.bindings.erase(std::remove_if(refine.bindings.begin(),refine.bindings.end(),[](const auto& item){
                return (item.slot==DielectricUav||item.slot==20)&&item.type==nvrhi::ResourceType::Texture_UAV;
            }),refine.bindings.end());
            refine.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(RefinementUav));
            refine.bindings.push_back(nvrhi::BindingLayoutItem::RawBuffer_SRV(RefinementJobsSrv));
            auto refineLayout=device->createBindingLayout(refine);
            if(!classifyLayout||!refineLayout)throw std::runtime_error("Could not prepare dielectric refinement bindings");
            auto classifyPipeline=createOpticalPipeline(classifyLayout,"2","dielectric-classify",false,false);
            auto quotaPipeline=createOpticalPipeline(classifyLayout,"4","dielectric-quota",false,false);
            auto allocationPipeline=createOpticalPipeline(classifyLayout,"5","dielectric-allocation",false,false);
            dielectricClassifyLayout=classifyLayout;dielectricRefineLayout=refineLayout;
            dielectricClassifyPipeline=classifyPipeline;
            dielectricQuotaPipeline=quotaPipeline;dielectricAllocationPipeline=allocationPipeline;
        }
        auto& exactPipeline=dielectricRefinePipelines[singleOpticalChannelGroup];
        if(dielectricRefinement&&!exactPipeline)
            exactPipeline=createOpticalPipeline(dielectricRefineLayout,"3","dielectric-refine",true,singleOpticalChannelGroup);
        if(sunPenumbra&&!penumbraLayout){
            auto desc=*layout->getDesc();
            desc.bindings.pop_back(); // u13 is written by direct lighting and read as t14 here.
            desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_SRV(14));
            desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(14));
            desc.bindings.push_back(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(15));
            penumbraLayout=device->createBindingLayout(desc);
            if(!penumbraLayout)throw std::runtime_error("Directional shadow penumbra bindings unavailable");
        }
        if(sunPenumbra&&!penumbraPipeline){
            nvrhi::ComputePipelineDesc pso;
            pso.bindingLayouts={penumbraLayout,bindlessLayout};
            pso.CS=factory.CreateShader("app/ProcessingPasses/RtrSunPenumbra.hlsl","main",nullptr,nvrhi::ShaderType::Compute);
            if(!pso.CS)throw std::runtime_error("Directional shadow penumbra shader unavailable");
            penumbraPipeline=CreateLightingPipeline(device,pso,"sun-penumbra",0);
            if(!penumbraPipeline)throw std::runtime_error("Could not prepare directional shadow penumbra");
        }
        if(sunPenumbra&&sources&&sources->SingleGroup()&&sources->ChannelExecutor()&&!singleGroupPenumbraPipeline){
            nvrhi::ComputePipelineDesc pso;
            pso.bindingLayouts={penumbraLayout,bindlessLayout};
            pso.CS=factory.CreateShader("app/ProcessingPasses/RtrSingleGroupPenumbra.hlsl","main",nullptr,nvrhi::ShaderType::Compute);
            if(!pso.CS)throw std::runtime_error("Missing single-group penumbra shader");
            singleGroupPenumbraPipeline=CreateLightingPipeline(device,pso,"sun-penumbra-single-group",0);
            if(!singleGroupPenumbraPipeline)throw std::runtime_error("Could not prepare single-group penumbra");
        }
        if(GrassQueueRequested()&&sunPenumbra&&singleGroupPenumbraPipeline){
            if(!grassClassify){
                auto classify=*penumbraLayout->getDesc(),shade=classify;
                classify.bindings.push_back(nvrhi::BindingLayoutItem::StructuredBuffer_UAV(21));
                classify.bindings.push_back(nvrhi::BindingLayoutItem::RawBuffer_UAV(22));
                shade.bindings.push_back(nvrhi::BindingLayoutItem::StructuredBuffer_SRV(21));
                shade.bindings.push_back(nvrhi::BindingLayoutItem::RawBuffer_SRV(22));
                nvrhi::BindingLayoutDesc args;args.visibility=nvrhi::ShaderType::Compute;
                args.bindings={nvrhi::BindingLayoutItem::RawBuffer_SRV(22),nvrhi::BindingLayoutItem::RawBuffer_UAV(23)};
                grassClassifyLayout=device->createBindingLayout(classify);
                grassShadeLayout=device->createBindingLayout(shade);
                grassArgsLayout=device->createBindingLayout(args);
                if(!grassClassifyLayout||!grassShadeLayout||!grassArgsLayout)throw std::runtime_error("Grass queue layout unavailable");
                auto prepare=[&](nvrhi::IBindingLayout* layout,const char* file,const char* name,bool bindless){
                    nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={layout};if(bindless)pso.bindingLayouts.push_back(bindlessLayout);
                    pso.CS=factory.CreateShader(file,"main",nullptr,nvrhi::ShaderType::Compute);
                    auto result=CreateLightingPipeline(device,pso,name);
                    if(!result)throw std::runtime_error("Grass queue pipeline unavailable");return result;
                };
                grassClassify=prepare(grassClassifyLayout,"app/ProcessingPasses/RtrGrassQueueClassify.hlsl","grass-queue-classify",true);
                grassArgsPipeline=prepare(grassArgsLayout,"app/ProcessingPasses/RtrGrassQueueArgs.hlsl","grass-queue-args",false);
                grassShade=prepare(grassShadeLayout,"app/ProcessingPasses/RtrGrassQueueShade.hlsl","grass-queue-shade",true);
                grassCount=device->createBuffer(nvrhi::BufferDesc().setByteSize(4).setCanHaveRawViews(true).setCanHaveUAVs(true)
                    .setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true));
                nvrhi::BufferDesc indirect;indirect.byteSize=sizeof(nvrhi::DispatchIndirectArguments);indirect.isDrawIndirectArgs=true;
                indirect.canHaveRawViews=indirect.canHaveUAVs=true;indirect.initialState=nvrhi::ResourceStates::IndirectArgument;indirect.keepInitialState=true;
                grassDispatch=device->createBuffer(indirect);
                if(!grassCount||!grassDispatch)throw std::runtime_error("Grass queue resources unavailable");
            }
            const uint64_t owners=uint64_t(width)*height;
            if(owners>grassOwnerCapacity){
                auto next=device->createBuffer(nvrhi::BufferDesc().setByteSize(owners*sizeof(uint32_t)).setStructStride(sizeof(uint32_t))
                    .setCanHaveUAVs(true).setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true));
                if(!next)throw std::runtime_error("Grass queue owner allocation failed");
                if(grassOwners)Retire(device,{grassOwners});grassOwners=std::move(next);grassOwnerCapacity=owners;
            }
        }
        if(RtrInternalGpuTiming::Requested()&&singleGroupPenumbraPipeline&&!internalTiming.edge){
            internalTiming.Init(device);
            auto prepareTimed=[&](nvrhi::IBindingLayout* base,nvrhi::BindingLayoutHandle& target,
                    const char* file,const char* name){
                auto desc=*base->getDesc();
                desc.bindings.push_back(nvrhi::BindingLayoutItem::TypedBuffer_UAV(RtrInternalGpuTiming::ExtensionSlot));
                target=device->createBindingLayout(desc);
                if(!target)throw std::runtime_error("Internal timing layout unavailable");
                nvrhi::ComputePipelineDesc pso;
                pso.bindingLayouts={target,bindlessLayout};
                pso.CS=factory.CreateShader(file,"main",nullptr,nvrhi::ShaderDesc()
                    .setShaderType(nvrhi::ShaderType::Compute).setHlslExtensionsUAV(RtrInternalGpuTiming::ExtensionSlot));
                auto pipeline=CreateLightingPipeline(device,pso,name);
                if(!pipeline)throw std::runtime_error("Internal timing PSO unavailable");
                return pipeline;
            };
            internalTiming.edge=prepareTimed(penumbraLayout,internalTiming.edgeLayout,
                "app/ProcessingPasses/RtrTimedSingleGroupPenumbra.hlsl","timed-single-group-penumbra");
            if(grassShade)timedGrassShade=prepareTimed(grassShadeLayout,timedGrassShadeLayout,
                "app/ProcessingPasses/RtrTimedGrassQueueShade.hlsl","timed-grass-queue-shade");
            internalTiming.lighting=prepareTimed(layout,internalTiming.lightingLayout,
                "app/ProcessingPasses/RtrTimedSingleGroupLighting.hlsl","timed-single-group-lighting");
        }
        PrepareCompact(device,factory);
        useApertureField=hasGeometry&&(mask&1u)&&(mask&ContourMask)&&sources&&sources->VisibleMax()
            &&!workStatisticsEnabled;
        if(LightingQueueRequested()&&sunPenumbra&&!useApertureField&&!workStatisticsEnabled&&!reconstruction.requested
            &&(mask&1u)&&sources&&sources->SingleGroup()&&sources->ChannelExecutor())
            PrepareLightingQueue(device,factory,bindlessLayout,internalTiming.lighting!=nullptr);
        if(apertureField.image&&(extentChanged||!useApertureField)){Retire(device,{}, {apertureField.image,apertureField.alternate,apertureField.receiverLighting});apertureField.image=nullptr;apertureField.alternate=nullptr;apertureField.receiverLighting=nullptr;}
        if(useApertureField){
            apertureField.Prepare(device,factory,layout,bindlessLayout,width,height);
            if(!apertureContourPipeline){
                nvrhi::ComputePipelineDesc p;p.bindingLayouts={penumbraLayout,bindlessLayout,apertureField.contourLayout};
                p.CS=factory.CreateShader("app/ProcessingPasses/RtrApertureContour.hlsl","main",nullptr,nvrhi::ShaderType::Compute);
                if(!p.CS)throw std::runtime_error("Missing local aperture contour shader");
                apertureContourPipeline=CreateLightingPipeline(device,p,"aperture-contour",0);
                if(!apertureContourPipeline)throw std::runtime_error("Could not prepare local aperture contours");
            }
        }
        // words[71] is a numeric policy word, unlike the raw uint grid. Only
        // the two direct-only binaries have space4. A plan without DirectGain,
        // a standalone scene, or an instrumented/full pipeline stays dense.
        const bool opted=SparseVisibilityOpted();
        const bool sparseEligible=sources&&SparseDirectEligible(authoritativeVisibility,sources->VisibleMax());
        selectedSparseDirect=nullptr;
        if(!opted||extentChanged)sparseDirectUnavailable=false;
        auto& history=visibilityHistory;
        if(history.images[0]&&(!opted||extentChanged)){
            Retire(device,{history.constants},{history.images[0],history.images[1]});
            history.images={};history.constants=nullptr;
            history.Invalidate((opted?0u:RtrVisibilityTrace::OptOut)|(extentChanged?RtrVisibilityTrace::Extent:0u));
        }
        if(sparseEligible&&!sparseDirectUnavailable){
            const bool directional=UseDirectionalLightingPipeline(*sources,analyticCount);
            const unsigned group=sources->SingleGroup()?1:sources->PairGroups()?6:sources->SmallGroups()?4:0;
            const unsigned variant=directional?0:group+(analyticCount>1?0:group<4?2:1);
            try{
                auto prepared=PrepareSparseDirectPipeline(device,factory,bindlessLayout,variant,directional,sources->ChannelExecutor());
                if(hasGeometry){history.PrepareImages(device,width,height);selectedSparseDirect=prepared;}
                sourceHistoryActive=false;return;
            }catch(const std::runtime_error& error){DenseVisibilityFallback(error);}
        }
        if(!RunMainLighting())return;
        if(UseReceiverSignalsPipeline()){
            if(!receiverSignalsPipeline){
                nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={layout,bindlessLayout};
                pso.CS=factory.CreateShader("app/ProcessingPasses/RtrNativeReceiverSignals.hlsl","main",nullptr,nvrhi::ShaderType::Compute);
                receiverSignalsPipeline=CreateLightingPipeline(device,pso,"receiver-signals");
                if(!receiverSignalsPipeline)throw std::runtime_error("Receiver signals pipeline unavailable");
            }
            return;
        }
        if(sources&&UseDirectionalLightingPipeline(*sources,analyticCount)){
            if(!directionalLightingPipeline){
                nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={layout,bindlessLayout};
                pso.CS=factory.CreateShader("app/ProcessingPasses/RtrNativeDirectionalLighting.hlsl","main",nullptr,nvrhi::ShaderType::Compute);
                directionalLightingPipeline=CreateLightingPipeline(device,pso,"directional-direct");
                if(!directionalLightingPipeline)throw std::runtime_error("Directional direct lighting pipeline unavailable");
            }
            return;
        }
        const bool maximum=sources&&sources->VisibleMax();
        const bool channelMaximum=sources&&sources->ChannelExecutor();
        const unsigned groupVariant=!sources?0:sources->SingleGroup()?1:sources->PairGroups()?6:sources->SmallGroups()?4:0;
        const unsigned instrumentedCapacity=groupVariant==1?1:groupVariant==6?2:groupVariant==4?4:32;
        for(unsigned analytic=0;analytic<2;++analytic){
            auto& target=instrumentedCapacity==1?(analytic?singleGroupPipeline:sparseOnlySingleGroupPipeline):
                instrumentedCapacity==2?(analytic?pairGroupPipeline:sparseOnlyPairGroupPipeline):
                instrumentedCapacity==4?(analytic?smallGroupPipeline:sparseOnlySmallGroupPipeline):(analytic?pipeline:sparseOnlyPipeline);
            if(workStatisticsEnabled&&!reconstruction.requested&&!maximum&&!channelMaximum&&!target){
                RtrDiagnostics::Scope prepare(RtrDiagnostics::Pipeline,1);
                std::vector<donut::engine::ShaderMacro> macros{{"RTR_LIGHT_GROUP_CAPACITY",std::to_string(instrumentedCapacity)},
                    {"RTR_ANALYTIC_LIGHTS",analytic?"1":"0"},{"RTR_WORK_STATISTICS","1"},{"RTR_MAX_COMPOSITION","0"}};
                nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={layout,bindlessLayout};
                pso.CS=factory.CreateShader(instrumentedCapacity==1?"app/ProcessingPasses/RtrSingleGroupLighting.hlsl":"app/ProcessingPasses/RtrNativeLighting.hlsl","main",&macros,nvrhi::ShaderType::Compute);
                target=CreateLightingPipeline(device,pso,"counted-sum",instrumentedCapacity*2+analytic);if(!target)throw std::runtime_error("Diagnostic lighting pipeline unavailable");
            }
        }
        const bool directOnly=UseDirectPipeline(maximum);
        const char* directShader="app/ProcessingPasses/RtrNativeDirectLighting.hlsl";
        auto& productionPipelines=directOnly?directPipelines:uninstrumentedPipelines;
        if(!reconstruction.requested&&!workStatisticsEnabled&&!maximum&&!channelMaximum)
        for(unsigned i:{groupVariant,groupVariant+(groupVariant<4?2u:1u)})if(!productionPipelines[i]){
            RtrDiagnostics::Scope prepare(RtrDiagnostics::Pipeline,1);
            std::vector<donut::engine::ShaderMacro> macros{{"RTR_LIGHT_GROUP_CAPACITY",i>=6?"2":i>=4?"4":(i&1)?"1":"32"},
                {"RTR_ANALYTIC_LIGHTS",(i>=4?(i&1)!=0:(i&2)!=0)?"0":"1"},{"RTR_WORK_STATISTICS","0"},{"RTR_MAX_COMPOSITION","0"}};
            nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={layout,bindlessLayout};
            pso.CS=factory.CreateShader(directOnly?directShader:(instrumentedCapacity==1?"app/ProcessingPasses/RtrSingleGroupLighting.hlsl":"app/ProcessingPasses/RtrNativeLighting.hlsl"),"main",&macros,nvrhi::ShaderType::Compute);
            productionPipelines[i]=CreateLightingPipeline(device,pso,directOnly?"direct-sum":"sum",i);
            if(!productionPipelines[i])throw std::runtime_error("Production lighting pipeline unavailable");
        }
        const bool allDynamic=sources&&sources->dynamicCount==sources->records.size();
        const unsigned maxOffset=allDynamic?8:0;
        const unsigned capacity=groupVariant==1?1:groupVariant==6?2:groupVariant==4?4:32;
        if(!sourceHistoryLayout){
            // Host augmentation owns the remaining space-zero registers.
            nvrhi::BindingLayoutDesc desc;desc.visibility=nvrhi::ShaderType::Compute;desc.registerSpace=3;
            desc.bindings={nvrhi::BindingLayoutItem::Texture_SRV(0),nvrhi::BindingLayoutItem::Texture_UAV(0)};
            sourceHistoryLayout=device->createBindingLayout(desc);
            if(!sourceHistoryLayout)throw std::runtime_error("Could not create sparse winner seed layout");
        }
        const char* disabled=std::getenv("RTR_RTXPT_DISABLE_SPARSE_HISTORY");
        sourceHistoryActive=maximum&&capacity<=4&&(mask&1)!=0&&uint64_t(width)*height*capacity*8<=64*1024*1024&&(!disabled||std::string(disabled)!="1");
        if(!sourceHistory[0]||(sourceHistoryActive&&(sourceHistory[0]->getDesc().width!=width||sourceHistory[0]->getDesc().height!=height||sourceHistory[0]->getDesc().arraySize<capacity))){
            auto desc=nvrhi::TextureDesc().setWidth(sourceHistoryActive?width:1).setHeight(sourceHistoryActive?height:1)
                .setArraySize(sourceHistoryActive?capacity:1).setDimension(nvrhi::TextureDimension::Texture2DArray)
                .setFormat(nvrhi::Format::R32_UINT).setIsUAV(true).setInitialState(nvrhi::ResourceStates::ShaderResource).setKeepInitialState(true);
            desc.debugName="Exact sparse light winner seeds";std::array<nvrhi::TextureHandle,2> next;
            for(auto& texture:next){texture=device->createTexture(desc);if(!texture)throw std::runtime_error("Could not allocate sparse winner seeds");}
            if(sourceHistory[0])Retire(device,{}, {sourceHistory[0],sourceHistory[1]});
            sourceHistory=std::move(next);sourceHistoryRead=0;sourceHistoryClear=true;
        }
        if(!reconstruction.requested&&maximum&&!workStatisticsEnabled)for(unsigned i:{groupVariant,groupVariant+(groupVariant<4?2u:1u)})if(!maxPipelines[maxOffset+i]){
            std::vector<donut::engine::ShaderMacro> macros{{"RTR_LIGHT_GROUP_CAPACITY",i>=6?"2":i>=4?"4":(i&1)?"1":"32"},{"RTR_ANALYTIC_LIGHTS",(i>=4?(i&1)!=0:(i&2)!=0)?"0":"1"},{"RTR_WORK_STATISTICS","0"},{"RTR_MAX_COMPOSITION","1"}};
            nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={layout,bindlessLayout,sourceHistoryLayout};
            pso.CS=factory.CreateShader(allDynamic?"app/ProcessingPasses/RtrNativeDynamicLighting.hlsl":"app/ProcessingPasses/RtrNativeLighting.hlsl","main",&macros,nvrhi::ShaderType::Compute);maxPipelines[maxOffset+i]=CreateLightingPipeline(device,pso,"maximum",maxOffset+i);
            if(!maxPipelines[maxOffset+i])throw std::runtime_error("Max-composition native lighting pipeline unavailable");
        }
        // Diagnostic observation must not force a different composition
        // executor. Count actual work in the exact maximum-only path, with no
        // previous-frame winner seed or extra history binding.
        if(!reconstruction.requested&&maximum&&workStatisticsEnabled)for(unsigned i:{groupVariant,groupVariant+(groupVariant<4?2u:1u)})if(!countedMaxPipelines[i]){
            std::vector<donut::engine::ShaderMacro> macros{{"RTR_LIGHT_GROUP_CAPACITY",i>=6?"2":i>=4?"4":(i&1)?"1":"32"},
                {"RTR_ANALYTIC_LIGHTS",(i>=4?(i&1)!=0:(i&2)!=0)?"0":"1"},{"RTR_WORK_STATISTICS","1"},{"RTR_MAX_COMPOSITION","1"}};
            nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={layout,bindlessLayout};
            pso.CS=factory.CreateShader("app/ProcessingPasses/RtrNativeLighting.hlsl","main",&macros,nvrhi::ShaderType::Compute);
            countedMaxPipelines[i]=CreateLightingPipeline(device,pso,"counted-maximum",i);
            if(!countedMaxPipelines[i])throw std::runtime_error("Counted maximum-composition lighting pipeline unavailable");
        }
        // CHANNEL_MAX has independent RGB winners and needs neither scalar
        // luminance/ID arrays nor a dynamically indexed per-ray stack.
        const unsigned instrumented=workStatisticsEnabled?1:0;
        if(!reconstruction.requested&&channelMaximum)
            for(unsigned i:{groupVariant,groupVariant+(groupVariant<4?2u:1u)})
                PrepareChannelMaximum(device, factory, bindlessLayout, i, directOnly && !instrumented, instrumented);
        reconstruction.Prepare(device,factory,layout,bindlessLayout,sourceHistoryLayout,width,height,groupVariant,maximum,allDynamic,channelMaximum);
    }
    float maximumGi()const{return constants.words[70];}
    std::array<nvrhi::TextureHandle,DielectricSignal+3> Outputs()const{
        return {compactEncoding?compactDirect:direct,compactEncoding?compactIndirect:(reconstruction.requested&&reconstruction.valid?reconstruction.result:indirect),geometry,identity,directionalSpecular,(mask&32)?sunPenumbra:nvrhi::TextureHandle{},dielectricRadiance,dielectricRefinement,(mask&ContourMask)?sunPenumbra:nvrhi::TextureHandle{}};
    }
    void PrepareCompact(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory){
        if(!compactEncoding||!(mask&3)){
            if(compactDirect||compactIndirect){Retire(device,{}, {compactDirect,compactIndirect});compactDirect=nullptr;compactIndirect=nullptr;}return;
        }
        if(!compactPipeline){
            nvrhi::BindingLayoutDesc layoutDesc;layoutDesc.visibility=nvrhi::ShaderType::Compute;
            layoutDesc.bindings={nvrhi::BindingLayoutItem::ConstantBuffer(0),nvrhi::BindingLayoutItem::Texture_SRV(0),nvrhi::BindingLayoutItem::Texture_SRV(1),
                nvrhi::BindingLayoutItem::Texture_UAV(0),nvrhi::BindingLayoutItem::Texture_UAV(1)};
            auto nextLayout=device->createBindingLayout(layoutDesc);
            auto shader=factory.CreateShader("app/ProcessingPasses/RtrNativeLightingEncode.hlsl","main",nullptr,nvrhi::ShaderType::Compute);
            if(!shader)throw std::runtime_error("Compact native-lighting encoder is unavailable");
            nvrhi::ComputePipelineDesc desc;desc.bindingLayouts={nextLayout};desc.CS=shader;
            auto nextPipeline=device->createComputePipeline(desc);if(!nextPipeline)throw std::runtime_error("Could not prepare compact lighting encoder");
            nvrhi::BufferDesc cb;cb.byteSize=16;cb.isConstantBuffer=true;cb.initialState=nvrhi::ResourceStates::ConstantBuffer;cb.keepInitialState=true;
            auto nextConstants=device->createBuffer(cb);if(!nextConstants)throw std::runtime_error("Could not allocate compact lighting parameters");
            auto td=nvrhi::TextureDesc().setWidth(1).setHeight(1).setFormat(nvrhi::Format::RGBA8_UNORM).setIsUAV(true)
                .setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true);
            auto nextDummy=device->createTexture(td);if(!nextDummy)throw std::runtime_error("Could not allocate compact lighting dummy");
            compactLayout=nextLayout;compactConstants=nextConstants;compactDummy=nextDummy;compactPipeline=nextPipeline;
        }
        auto nextDirect=compactDirect,nextIndirect=compactIndirect;
        auto prepare=[&](unsigned bit,nvrhi::TextureHandle& output){
            if(!(mask&bit)){output=nullptr;return;}
            if(output&&output->getDesc().width==width&&output->getDesc().height==height)return;
            auto td=nvrhi::TextureDesc().setWidth(width).setHeight(height).setFormat(nvrhi::Format::RGBA8_UNORM).setIsUAV(true)
                .setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true);
            td.debugName="Compact native lighting UNORM8 signal";output=device->createTexture(td);
            if(!output)throw std::runtime_error("Could not allocate requested compact lighting output");
        };
        prepare(1,nextDirect);prepare(2,nextIndirect);
        if(nextDirect!=compactDirect||nextIndirect!=compactIndirect){Retire(device,{}, {compactDirect,compactIndirect});compactDirect=nextDirect;compactIndirect=nextIndirect;}
    }
    void EncodeOutputs(nvrhi::IDevice* device,nvrhi::ICommandList* command){
        if(!compactEncoding||!(mask&3))return;
        struct EncodeParameters {uint32_t width,height;float maximumGi;uint32_t mask;};
        const EncodeParameters parameters{width,height,maximumGi(),mask|(compactResponseEncoding?0x10000u:0u)};
        const auto scope=RtrGpuProfile::Begin(command,"NativeLightingEncode",-1);
        command->writeBuffer(compactConstants,&parameters,sizeof(parameters));
        nvrhi::BindingSetDesc desc;desc.bindings={nvrhi::BindingSetItem::ConstantBuffer(0,compactConstants),
            nvrhi::BindingSetItem::Texture_SRV(0,direct?direct:dummyColor),nvrhi::BindingSetItem::Texture_SRV(1,reconstruction.requested&&reconstruction.valid?reconstruction.result:(indirect?indirect:dummyColor)),
            nvrhi::BindingSetItem::Texture_UAV(0,compactDirect?compactDirect:compactDummy),nvrhi::BindingSetItem::Texture_UAV(1,compactIndirect?compactIndirect:compactDummy)};
        auto bindings=encodeBindings.Get(device,desc,compactLayout);
        nvrhi::ComputeState state;state.pipeline=compactPipeline;state.bindings={bindings};command->setComputeState(state);
        command->dispatch((width+7)/8,(height+7)/8);RtrGpuProfile::End(command,scope);
    }
    void TrackInstanceRole(const std::string& name,const InstanceAttributes& value){
        if(value.surfaceVisibility.y!=0||value.surfaceVisibility.z!=0)scrollingNormals.insert(name);
        else if(!scrollingNormals.empty())scrollingNormals.erase(name);
        if(value.rolesVisibility.x!=23||value.surfaceVisibility.x!=1)specialInstances.insert(name);else specialInstances.erase(name);
        specialRoleCount=specialInstances.size();
    }
    void PublishInstanceAttributes(const std::string& name,const InstanceAttributes& value){
        const auto oldAttributes=instanceAttributes.find(name);
        const InstanceAttributes defaults;
        if(MaterialContourCaster(value)!=MaterialContourCaster(oldAttributes==instanceAttributes.end()?defaults:oldAttributes->second))
            pendingContourCasters.insert(name);
        if(CertifiedShadowCaster(value)!=(oldAttributes!=instanceAttributes.end()&&CertifiedShadowCaster(oldAttributes->second)))
            traversalMaskChanges.insert(name);
        if(visibilityHistory.previous||visibilityHistory.pending||apertureField.available||apertureField.pending){
            const auto found=instanceAttributes.find(name);
            const InstanceAttributes defaults;const auto& old=found==instanceAttributes.end()?defaults:found->second;
            // GI-only and dielectric-boundary-only role changes affect neither
            // primary nor directional/sky shadow traversal. Sidedness does.
            constexpr uint32_t visibilityRoles=1u|2u|8u|16u;
            if(((uint32_t(old.rolesVisibility.x)^uint32_t(value.rolesVisibility.x))&visibilityRoles)||(old.rolesVisibility.w!=0)!=(value.rolesVisibility.w!=0)
                ||old.surfaceVisibility.x!=value.surfaceVisibility.x||old.surfaceVisibility.w!=value.surfaceVisibility.w)
                {apertureField.Invalidate();visibilityHistory.Invalidate(RtrVisibilityTrace::Instance);}
        }
        const uint32_t roles=uint32_t(value.rolesVisibility.x)&AllTraversalRoles;
        const uint32_t previousRoles=TraversalRoles(name);
        if(roles!=previousRoles){
            if((roles^previousRoles)&MediumTraversalRole){
                if(roles&MediumTraversalRole){++mediumTraversalCount;pendingMediumRoles.insert(name);}
                else{--mediumTraversalCount;pendingMediumRoles.erase(name);directionalMedia.Erase(name);}
                retainedSignals=false;
            }
            if(roles==DefaultTraversalRoles)traversalRoles.erase(name);
            else traversalRoles.insert_or_assign(name,roles);
            traversalMaskChanges.insert(name);
        }
        instanceAttributes.insert_or_assign(name,value);
        dirtyInstances.insert(name);TrackInstanceRole(name,value);
    }
    uint32_t TraversalRoles(const std::string& name)const{
        const auto found=traversalRoles.find(name);
        return found==traversalRoles.end()?DefaultTraversalRoles:found->second;
    }
    static bool CertifiedShadowCaster(const InstanceAttributes& a){
        return (uint32_t(a.rolesVisibility.x)&18u)==18u&&a.surfaceVisibility.w==1&&a.surfaceVisibility.x==1&&a.rolesVisibility.w==0;
    }
    static bool MaterialContourCaster(const InstanceAttributes& a){
        return (uint32_t(a.rolesVisibility.x)&2u)!=0&&!CertifiedShadowCaster(a);
    }
    // Auxiliary TLAS masks partition the existing shadow set, never replace
    // its public traversal roles. Only double-sided, full-coverage rows can
    // terminate a visibility ray without checking any material or triangle.
    uint32_t DirectInstanceMask(const std::string& name)const{
        const auto roles=TraversalRoles(name);if(!(roles&2u))return roles;
        const auto a=instanceAttributes.find(name);
        return roles|(a!=instanceAttributes.end()&&CertifiedShadowCaster(a->second)?64u:128u);
    }
    void ClearTraversalMasks(){
        apertureField.Invalidate();
        visibilityHistory.Invalidate(RtrVisibilityTrace::ClearAttributes);
        for(const auto& [name,roles]:traversalRoles)traversalMaskChanges.insert(name);
        for(const auto& [name,value]:instanceAttributes)if(CertifiedShadowCaster(value))traversalMaskChanges.insert(name);
        traversalRoles.clear();mediumTraversalCount=0;
        ResetDirectionalBounds();
    }
    void RetireInstance(const std::string& name){
        contourCasters.Erase(name);pendingContourCasters.erase(name);
        if(!scrollingNormals.empty())scrollingNormals.erase(name);
        if(auto role=traversalRoles.find(name);role!=traversalRoles.end()){
            if(role->second&MediumTraversalRole){
                --mediumTraversalCount;
                pendingMediumRoles.erase(name);directionalMedia.Erase(name);retainedSignals=false;
            }
            traversalRoles.erase(role);
        }
        traversalMaskChanges.erase(name);
        instanceAttributes.erase(name);instanceSlots.erase(name);dirtyInstances.erase(name);specialInstances.erase(name);specialRoleCount=specialInstances.size();metadataDirty=true;
    }
    void ResetDirectionalBounds(){
        contourCasters.Clear();pendingContourCasters.clear();contourSynchronized=false;
        directionalMedia.Clear();pendingMediumRoles.clear();directionalBoundsSynchronized=false;retainedSignals=false;
    }
    void SyncContourIndex(nvrhi::IDevice* device,nvrhi::ICommandList* command,const std::shared_ptr<donut::engine::Scene>& scene,
            const RtrSceneRowChanges& changes,bool enabled){
        const bool snapshot=enabled&&(!contourSynchronized||changes.RequiresSpatialSnapshot());
        const auto& live=scene->GetSceneGraph()->GetMeshInstances();
        const auto update=[&](const auto& instance){
            const auto& name=instance->GetNode()->GetName();const auto row=instanceAttributes.find(name);
            if(row!=instanceAttributes.end()&&!MaterialContourCaster(row->second)){contourCasters.Erase(name);return;}
            const auto& local=instance->GetMesh()->objectSpaceBounds;
            if(!rtr::optical::ValidDirectionalMediumBounds(local)){contourCasters.Erase(name);return;}
            float pose[12];rtr::upstream::ManagedScene::CopyPublishedCurrentPose(instance,pose);
            contourCasters.Set(name,rtr::optical::TransformDirectionalMediumBounds(local,pose,0));
        };
        if(snapshot){contourCasters.Clear();for(auto& instance:live)update(instance);}
        else if(enabled){
            for(auto& name:pendingContourCasters){auto slot=instanceSlots.find(name);
                if(slot!=instanceSlots.end()&&slot->second<live.size())update(live[slot->second]);}
            for(auto& instance:changes.boundsInstances)update(instance);
        }else contourCasters.Clear();
        pendingContourCasters.clear();contourSynchronized=enabled;
        if(contourNodes&&contourUploadRevision==contourCasters.Revision()&&contourIndexActive==enabled)return;
        auto nodes=contourIndex.Build(contourCasters.Rows());const size_t bytes=nodes.size_bytes();
        if(!contourNodes||contourNodes->getDesc().byteSize<bytes){
            auto next=Buffer(device,bytes,sizeof(nodes[0]),"Directional contour caster bounds");
            if(contourNodes)Retire(device,{contourNodes});contourNodes=std::move(next);
        }
        command->writeBuffer(contourNodes,nodes.data(),bytes);contourUploadRevision=contourCasters.Revision();
        contourIndexActive=enabled;retainedSignals=false;
    }
    void SyncDirectionalBounds(const std::shared_ptr<donut::engine::Scene>& scene,
            const RtrSceneRowChanges& changes,bool managed,float epsilon){
        const auto epsilonBits=std::bit_cast<uint32_t>(epsilon);
        const bool snapshot=!directionalBoundsSynchronized||!managed||changes.RequiresSpatialSnapshot()||epsilonBits!=directionalBoundsEpsilon;
        if(!snapshot&&pendingMediumRoles.empty()&&changes.boundsInstances.empty())return;
        const auto before=directionalMedia.Revision();
        const auto& live=scene->GetSceneGraph()->GetMeshInstances();
        RtrDiagnostics::Scope boundsScope(RtrDiagnostics::LightingDirectionalBounds,
            snapshot?mediumTraversalCount:pendingMediumRoles.size()+changes.boundsInstances.size(),0,2);
        const auto publish=[&](const std::string& name,const auto& instance){
            const auto& local=instance->GetMesh()->objectSpaceBounds;
            if(!rtr::optical::ValidDirectionalMediumBounds(local)){directionalMedia.Erase(name);return;}
            float pose[12];rtr::upstream::ManagedScene::CopyPublishedCurrentPose(instance,pose);
            directionalMedia.Set(name,rtr::optical::TransformDirectionalMediumBounds(local,pose,epsilon));
        };
        const auto publishNamed=[&](const std::string& name){
            const auto slot=instanceSlots.find(name);
            if(slot!=instanceSlots.end()&&slot->second<live.size())publish(name,live[slot->second]);
        };
        if(snapshot){
            directionalBoundsSynchronized=false;
            directionalMedia.Clear();directionalMedia.Reserve(mediumTraversalCount);
            for(const auto& [name,roles]:traversalRoles)if(roles&MediumTraversalRole)publishNamed(name);
        }else{
            for(const auto& name:pendingMediumRoles)publishNamed(name);
            for(const auto& instance:changes.boundsInstances){
                const auto& name=instance->GetNode()->GetName();
                if(TraversalRoles(name)&MediumTraversalRole)publish(name,instance);
            }
        }
        pendingMediumRoles.clear();directionalBoundsEpsilon=epsilonBits;directionalBoundsSynchronized=true;
        if(before!=directionalMedia.Revision())retainedSignals=false;
    }
    void RetireGeometry(const std::string& name){
        dirtySurfaces.erase(name);
        if(auto found=geometrySlots.find(name);found!=geometrySlots.end()){
            ReleaseGeometryRanges(found->second);geometrySlots.erase(found);
        }
        geometryIndices.erase(name);meshBaselines.erase(name);meshColors.erase(name);meshReceivers.erase(name);alphaMeshes.erase(name);dirtyVertexAttributes.erase(name);metadataDirty=true;
    }
    void RenameGeometry(const std::string& before,const std::string& after){
        if(before==after)return;
        if(geometrySlots.contains(after)||geometryIndices.contains(after))throw std::logic_error("Geometry metadata rename target is live");
        auto rename=[&](auto& map){auto item=map.extract(before);if(!item.empty()){item.key()=after;map.insert(std::move(item));}};
        rename(geometrySlots);rename(geometryIndices);rename(meshBaselines);rename(meshColors);rename(meshReceivers);
        auto renameSet=[&](auto& values){if(values.erase(before))values.insert(after);};
        renameSet(alphaMeshes);renameSet(dirtyVertexAttributes);renameSet(dirtySurfaces);
        metadataDirty=true;
    }
    template<class Visit> void VisitMaterialMetadataUsers(Visit visit){
        for(const auto& [name,flags]:materialMetadataChanges){
            auto found=materialGeometryUsers.find(name);if(found==materialGeometryUsers.end())continue;
            auto& users=found->second.users;
            for(auto user=users.begin();user!=users.end();){
                auto mesh=user->second.owner.lock();
                auto layout=mesh?metadataLayouts.find(mesh.get()):metadataLayouts.end();
                if(!mesh||layout==metadataLayouts.end()||layout->second.owner.owner_before(mesh)
                    ||mesh.owner_before(layout->second.owner)||user->second.group>=mesh->geometries.size()
                    ||user->second.group>=layout->second.groups.size()){
                    user=users.erase(user);continue;
                }
                const auto group=user->second.group;auto& cached=layout->second.groups[group];
                const auto& geometry=*mesh->geometries[group];
                const auto& material=geometry.material;
                if(cached.name!=user->first||cached.materialName!=name||!material||material->name!=name){
                    user=users.erase(user);continue;
                }
                visit(mesh,group,geometry,cached,false);
                ++user;
            }
            if(users.empty())materialGeometryUsers.erase(found);
        }
    }
    void UploadChangedAttributes(nvrhi::IDevice* device,nvrhi::ICommandList* command,
            const std::shared_ptr<donut::engine::Scene>& scene,const RtrSceneRowChanges* rows){
        const auto graph=scene->GetSceneGraph();
        const size_t instanceCount=graph->GetMeshInstances().size(),geometryCount=graph->GetGeometryCount();
        RtrDiagnostics::Scope indexScope(RtrDiagnostics::ResourceIndex);
        ++metadataScan;
        EnsureAttributeBuffer(device,command,instances,std::max<size_t>(1,instanceCount)*sizeof(InstanceAttributes),sizeof(InstanceAttributes),"Native receiver roles");
        EnsureAttributeBuffer(device,command,geometryBaselines,std::max<size_t>(1,geometryCount)*sizeof(GeometryAttributes),sizeof(GeometryAttributes),"Native receiver geometry mapping");
        instanceUploadScratch.resize(instanceCount);instanceUploadIndices.clear();
        instanceUploadMarks.resize(instanceUploadScratch.size());
        if(++instanceUploadEpoch==0){std::fill(instanceUploadMarks.begin(),instanceUploadMarks.end(),0);++instanceUploadEpoch;}
        auto stageInstance=[&](const std::string& name,uint32_t slot,bool updateRole=true){
            if(slot>=instanceUploadScratch.size())throw std::runtime_error("Invalid changed instance index");
            if(instanceUploadMarks[slot]==instanceUploadEpoch)return;
            instanceUploadMarks[slot]=instanceUploadEpoch;
            auto attribute=instanceAttributes.find(name);InstanceAttributes value=attribute==instanceAttributes.end()?InstanceAttributes{}:attribute->second;
            instanceUploadScratch[slot]=value;instanceUploadIndices.push_back(slot);
            if(updateRole)TrackInstanceRole(name,value);
            ++attributeWork[2];attributeWork[3]+=sizeof(value);
        };
        geometryUploadScratch.resize(geometryCount);geometryUploadIndices.clear();
        if(rows)for(const auto& instance:rows->instances){
            const auto& name=instance->GetNode()->GetName();
            const auto slot=uint32_t(instance->GetInstanceIndex());
            if(slot>=instanceCount)throw std::runtime_error("Invalid changed instance index");
            const auto [entry,newIdentity]=instanceSlots.try_emplace(name,slot);
            if(!newIdentity&&entry->second==slot)continue;
            entry->second=slot;
            // A dense-index move does not alter the identity's authored role.
            stageInstance(name,slot,newIdentity||dirtyInstances.contains(name));
            ++attributeTableVisits;++indexScope.event[8];
        }
        auto& upload=dirtyVertexAttributes;
        const bool materialsChanged=!materialMetadataChanges.empty();
        const auto stageGeometry=[&](const auto& mesh,uint32_t group,const auto& geometry,GeometryMetadata& metadata,bool nativeRowChanged){
            if(metadata.collected==metadataScan)return;
            metadata.collected=metadataScan;
            const auto& key=metadata.name;
            const auto index=uint32_t(geometry.globalGeometryIndex);
            auto* mapping=metadata.mapping;
            auto* attributes=mapping?mapping->attributes:nullptr;
            const auto& material=geometry.material;
            // A row can return to its former index after another owner wrote it.
            // Reuse the attribute range, and stage the row whenever Donut publishes it.
            const bool reusePolicy=nativeRowChanged&&metadata.policiesInitialized&&attributes
                &&attributes->triangles*3==geometry.numIndices
                &&(!materialsChanged||!materialMetadataChanges.contains(metadata.materialName))
                &&!metadata.material.owner_before(material)&&!material.owner_before(metadata.material);
            float opacity=1.f;
            if(!reusePolicy){
                RefreshMetadataPolicy(metadata,material,mesh,group);++metadataWork[2];
                if(!mapping)if(auto found=geometryIndices.find(key);found!=geometryIndices.end())mapping=metadata.mapping=&found->second;
                attributes=mapping?mapping->attributes:nullptr;
                opacity=MetadataOpacity(material);
                if(!attributes||attributes->maskedOpacity!=opacity)TrackMaskedScalar(key,opacity);
                if(!rtr::ReceiverGeometryRowNeedsUpload(nativeRowChanged,index,mapping?mapping->index:0,
                    geometry.numIndices,attributes,metadata.texturePolicies,opacity))return;
            }
            if(index>=geometryCount)throw std::runtime_error("Invalid changed geometry index");
            if(!attributes||attributes->triangles*3!=geometry.numIndices){
                if(attributes)ReleaseGeometryRanges(*attributes);
                attributes=&geometrySlots.insert_or_assign(key,GeometryAttributes{AllocateAttributeRange(geometry.numIndices),geometry.numIndices/3}).first->second;upload.insert(key);
                SetSurfaceMapping(*attributes,rtr::upstream::MeshSurfaces(*mesh));dirtySurfaces.erase(key);
            }
            if(!mapping)mapping=&geometryIndices.try_emplace(key,GeometryIndex{}).first->second;
            *mapping=GeometryIndex{index,geometryIndexEpoch,attributes};metadata.mapping=mapping;
            if(!reusePolicy){
                attributes->texturePolicies=metadata.texturePolicies;
                attributes->maskedOpacity=opacity;
            }
            geometryUploadScratch[index]=*attributes;geometryUploadIndices.push_back(index);attributeWork[3]+=sizeof(GeometryAttributes);
            ++attributeTableVisits;++indexScope.event[8];
        };
        if(rows)for(const auto& mesh:rows->meshes){
            auto& layout=MetadataLayout(mesh);
            for(uint32_t group=0;group<mesh->geometries.size();++group)
                stageGeometry(mesh,group,*mesh->geometries[group],layout.groups[group],true);
        }
        if(materialsChanged)VisitMaterialMetadataUsers(stageGeometry);
        for(const auto& name:dirtyInstances){auto found=instanceSlots.find(name);if(found==instanceSlots.end())continue;
            stageInstance(name,found->second);
        }
        UploadGeometryRows(command);
        UploadAttributeRuns(command,instances,instanceUploadScratch,instanceUploadIndices);
        specialRoleCount=specialInstances.size();
        EnsureAttributeBuffer(device,command,baselineCoordinates,attributeRanges.end*sizeof(VertexAttributes),sizeof(VertexAttributes),"Native receiver attributes arena");
        UploadVertexRuns(command,upload);
        UploadPublications(device,command);previousSceneInstances=scene->GetInstanceBuffer();previousSceneGeometry=scene->GetGeometryBuffer();
        previousInstanceCount=graph->GetMeshInstances().size();previousGeometryCount=graph->GetGeometryCount();
        metadataDirty=false;materialMetadataChanges.clear();dirtyInstances.clear();dirtyVertexAttributes.clear();++metadataUploads;
    }
    void UploadAttributes(nvrhi::IDevice* device,nvrhi::ICommandList* command,const std::shared_ptr<donut::engine::Scene>& scene,const RtrSceneRowChanges& rows){
        const auto graph=scene->GetSceneGraph();
        const size_t instanceCount=graph->GetMeshInstances().size(),geometryCount=graph->GetGeometryCount();
        if(previousInstanceCount!=instanceCount||previousGeometryCount!=geometryCount)metadataDirty=true;
        if(rows.prepared&&(rows.snapshot||!rows.instances.empty()||!rows.meshes.empty()))metadataDirty=true;
        if(metadataDirty&&!rows.prepared)throw std::runtime_error("Native receiver metadata changed without a prepared scene-row journal");
        if(metadataDirty&&metadataInitialized&&!rows.snapshot){UploadChangedAttributes(device,command,scene,&rows);return;}
        if(!metadataDirty&&!materialMetadataChanges.empty()){
            UploadChangedAttributes(device,command,scene,nullptr);return;
        }
        if(!metadataDirty){
            bool changed=!dirtyInstances.empty()||!dirtyVertexAttributes.empty()||lookupDirty||applicationDirty||!applicationDirtyRanges.empty();
            instanceUploadScratch.resize(instanceCount);instanceUploadIndices.clear();
            for(const auto& name:dirtyInstances){auto found=instanceSlots.find(name);if(found!=instanceSlots.end()){
                const auto& value=instanceAttributes.at(name);const auto slot=found->second;
                if(slot>=instanceUploadScratch.size())throw std::runtime_error("Invalid retained instance index");
                instanceUploadScratch[slot]=value;instanceUploadIndices.push_back(slot);
                TrackInstanceRole(name,value);++attributeWork[2];attributeWork[3]+=sizeof(value);}}
            UploadAttributeRuns(command,instances,instanceUploadScratch,instanceUploadIndices);
            UploadVertexRuns(command,dirtyVertexAttributes);
            if(!dirtySurfaces.empty()){UploadGeometryRows(command);changed=true;}
            UploadPublications(device,command);dirtyInstances.clear();dirtyVertexAttributes.clear();if(changed)++metadataUploads;return;
        }
        RtrDiagnostics::Scope indexScope(RtrDiagnostics::ResourceIndex);
        ++metadataScan;
        // Donut can replace its dense tables without replacing any of the mesh
        // owners. Keep the adapter's group names and material dependency index.
        // Drop absent owners before collecting rows, so a retired name cannot
        // erase a new owner's material registration later in this snapshot.
        for(const auto& mesh:rows.meshes){
            auto cached=metadataLayouts.find(mesh.get());
            if(cached!=metadataLayouts.end()&&!cached->second.owner.owner_before(mesh)
                &&!mesh.owner_before(cached->second.owner))cached->second.seenInSnapshot=true;
        }
        for(auto cached=metadataLayouts.begin();cached!=metadataLayouts.end();){
            if(!cached->second.seenInSnapshot){ForgetMetadataLayout(cached->second);cached=metadataLayouts.erase(cached);}
            else{cached->second.seenInSnapshot=false;++cached;}
        }
        EnsureAttributeBuffer(device,command,instances,std::max<size_t>(1,instanceCount)*sizeof(InstanceAttributes),sizeof(InstanceAttributes),"Native receiver roles");
        instanceUploadScratch.resize(instanceCount);instanceUploadIndices.clear();
        instanceNamesScratch.assign(instanceCount,nullptr);
        for(const auto& instance:rows.instances){
            const auto& name=instance->GetNode()->GetName();auto index=instance->GetInstanceIndex();
            if(index>=instanceNamesScratch.size()||instanceNamesScratch[index])throw std::runtime_error("Invalid dense instance index");
            instanceNamesScratch[index]=&name;
            auto old=instanceSlots.find(name);
            const bool changed=!metadataInitialized||rows.snapshot||old==instanceSlots.end()||old->second!=index||dirtyInstances.count(name);
            instanceSlots.insert_or_assign(name,index);
            if(changed){
                auto found=instanceAttributes.find(name);InstanceAttributes value=found==instanceAttributes.end()?InstanceAttributes{}:found->second;
                if(index>=instanceUploadScratch.size())throw std::runtime_error("Invalid dense instance index");
                instanceUploadScratch[index]=value;instanceUploadIndices.push_back(index);++attributeWork[2];attributeWork[3]+=sizeof(value);
            }
        }
        for(auto entry=instanceSlots.begin();entry!=instanceSlots.end();){
            const auto index=entry->second;
            if(index>=instanceNamesScratch.size()||!instanceNamesScratch[index]||entry->first!=*instanceNamesScratch[index])entry=instanceSlots.erase(entry);else ++entry;
        }
        UploadAttributeRuns(command,instances,instanceUploadScratch,instanceUploadIndices);
        specialRoleCount=0;specialInstances.clear();scrollingNormals.clear();
        for(auto entry=instanceAttributes.begin();entry!=instanceAttributes.end();)if(!instanceSlots.count(entry->first))entry=instanceAttributes.erase(entry);
            else{TrackInstanceRole(entry->first,entry->second);++entry;}
        // Reuse names and map nodes. A dense-index migration must still inspect
        // the complete table, but it need not allocate a temporary hash set for it.
        if(++geometryIndexEpoch==0){for(auto& [name,index]:geometryIndices)index.epoch=0;++geometryIndexEpoch;}
        geometryEntriesScratch.resize(geometryCount);size_t entryCount=0;
        for(const auto& mesh:rows.meshes){
            auto& layout=MetadataLayout(mesh);
            for(size_t j=0;j<mesh->geometries.size();j++){
                if(entryCount>=geometryEntriesScratch.size())throw std::runtime_error("Invalid dense geometry count");
                const auto& g=mesh->geometries[j];auto& entry=geometryEntriesScratch[entryCount++];
                auto& metadata=layout.groups[j];entry.name=metadata.name;
                entry.index=uint32_t(g->globalGeometryIndex);entry.corners=g->numIndices;
                entry.surfaces=rtr::upstream::MeshSurfaces(*mesh);
                RefreshMetadataPolicy(metadata,g->material,mesh,uint32_t(j));entry.texturePolicies=metadata.texturePolicies;
                // Donut normalizes masked MaterialConstants.opacity to one. Its
                // original Material object still retains the consumer's float scalar.
                // Keep that input in adapter metadata for this independent pass only.
                entry.maskedOpacity=MetadataOpacity(g->material);TrackMaskedScalar(entry.name,entry.maskedOpacity);
                auto old=geometryIndices.find(entry.name);
                entry.indexChanged=old==geometryIndices.end()||old->second.index!=entry.index;
                if(old==geometryIndices.end())old=geometryIndices.emplace(entry.name,GeometryIndex{entry.index,geometryIndexEpoch}).first;
                else{old->second.index=entry.index;old->second.epoch=geometryIndexEpoch;}
                entry.slot=&old->second;metadata.mapping=entry.slot;++attributeTableVisits;
            }
        }
        if(entryCount!=geometryCount)throw std::runtime_error("Invalid dense geometry count");
        // Release only retired identities. Same-size replacements keep their stable range.
        for(auto i=geometryIndices.begin();i!=geometryIndices.end();)if(i->second.epoch!=geometryIndexEpoch){
            if(auto* attributes=i->second.attributes)ReleaseGeometryRanges(*attributes);
            meshBaselines.erase(i->first);meshColors.erase(i->first);meshReceivers.erase(i->first);alphaMeshes.erase(i->first);geometrySlots.erase(i->first);
            i=geometryIndices.erase(i);
        }else ++i;
        EnsureAttributeBuffer(device,command,geometryBaselines,std::max<size_t>(1,geometryCount)*sizeof(GeometryAttributes),sizeof(GeometryAttributes),"Native receiver geometry mapping");
        geometryUploadScratch.resize(geometryCount);geometryUploadIndices.clear();
        auto& upload=dirtyVertexAttributes;
        for(const auto& entry:geometryEntriesScratch){auto*& attributes=entry.slot->attributes;
            bool mappingChanged=!attributes||attributes->triangles*3!=entry.corners;
            if(mappingChanged){
                if(attributes)ReleaseGeometryRanges(*attributes);
                auto [found,inserted]=geometrySlots.insert_or_assign(entry.name,GeometryAttributes{AllocateAttributeRange(entry.corners),entry.corners/3});
                attributes=&found->second;upload.insert(entry.name);
            }
            // Full native table publication and resource resets invalidate dense
            // row ownership, even for the same logical name and triangle count.
            // Rebind the current surface namespace and republish snapshot rows.
            const bool surfacesChanged=SetSurfaceMapping(*attributes,entry.surfaces);
            dirtySurfaces.erase(entry.name);
            const bool policiesChanged=attributes->texturePolicies!=entry.texturePolicies;
            const bool opacityChanged=attributes->maskedOpacity!=entry.maskedOpacity;
            attributes->texturePolicies=entry.texturePolicies;
            attributes->maskedOpacity=entry.maskedOpacity;
            if(!metadataInitialized||rows.snapshot||mappingChanged||surfacesChanged||entry.indexChanged||policiesChanged||opacityChanged){auto value=*attributes;
                if(entry.index>=geometryUploadScratch.size())throw std::runtime_error("Invalid dense geometry index");
                geometryUploadScratch[entry.index]=value;geometryUploadIndices.push_back(entry.index);attributeWork[3]+=sizeof(value);}
        }
        UploadGeometryRows(command);
        EnsureAttributeBuffer(device,command,baselineCoordinates,attributeRanges.end*sizeof(VertexAttributes),sizeof(VertexAttributes),"Native receiver attributes arena");
        UploadVertexRuns(command,upload);
        ++attributeWork[0];
        UploadPublications(device,command);
        previousSceneInstances=scene->GetInstanceBuffer();previousSceneGeometry=scene->GetGeometryBuffer();previousInstanceCount=instanceCount;previousGeometryCount=geometryCount;
        metadataDirty=false;materialMetadataChanges.clear();metadataInitialized=true;dirtyInstances.clear();dirtyVertexAttributes.clear();++metadataUploads;
    }
    void UploadPublications(nvrhi::IDevice* device,nvrhi::ICommandList* command){
        if(lookupDirty){command->writeBuffer(lookup,baselineLookup.data(),sizeof(baselineLookup));lookupDirty=false;}
        if(applicationDirty){
            size_t bytes=std::max<size_t>(4,applicationData.size());
            if(application->getDesc().byteSize<bytes){size_t capacity=4;while(capacity<bytes)capacity*=2;
                auto next=Buffer(device,capacity,0,"Native lighting application data",true);Retire(device,{application});application=next;}
            if(applicationData.empty()){uint32_t zero=0;command->writeBuffer(application,&zero,4);applicationUploadedBytes+=4;}
            else{command->writeBuffer(application,applicationData.data(),applicationData.size());applicationUploadedBytes+=applicationData.size();}
            ++applicationUploadCalls;applicationDirty=false;applicationDirtyRanges.clear();
        }else if(!applicationDirtyRanges.empty()){
            for(const auto& range:applicationDirtyRanges){
                command->writeBuffer(application,applicationData.data()+range.offset,range.size,range.offset);
                applicationUploadedBytes+=range.size;++applicationUploadCalls;
            }
            applicationDirtyRanges.clear();
        }
    }
    void SetOpticalTriangleEmitters(std::vector<float> records,std::vector<int64_t> volumes){
        directionalFlux.triangles.Set(records,volumes);
        retainedSignals=false;
    }
#if defined(_MSC_VER)
    // Keep this command recorder out of the large SDK host Render function.
    __declspec(noinline)
#endif
    void SetDielectricSky(std::vector<float> sky){
        // Previously submitted bindings keep the old image alive until completion.
        if(dielectricSky){dielectricDispatchBindings.value=nullptr;dielectricSky=nullptr;}
        if(sky.size()==4)std::vector<float>().swap(pendingDielectricSky);
        else pendingDielectricSky=std::move(sky);
    }
    void UploadDielectricSky(nvrhi::IDevice* device,nvrhi::ICommandList* command){
        const uint32_t width=uint32_t(pendingDielectricSky[4]),height=uint32_t(pendingDielectricSky[5]);
        auto desc=nvrhi::TextureDesc().setWidth(width).setHeight(height).setFormat(nvrhi::Format::RGBA32_FLOAT)
            .setInitialState(nvrhi::ResourceStates::ShaderResource).setKeepInitialState(true);
        desc.debugName="Dielectric directional environment";
        auto texture=device->createTexture(desc);
        if(!texture)throw std::runtime_error("Could not allocate dielectric environment texture");
        const size_t count=size_t(width)*height;
        auto rgba=std::make_unique_for_overwrite<std::array<float,4>[]>(count);
        const float* rgb=pendingDielectricSky.data()+6;
        for(size_t i=0;i<count;++i,rgb+=3)rgba[i]={rgb[0],rgb[1],rgb[2],1.f};
        command->writeTexture(texture,0,0,rgba.get(),size_t(width)*sizeof(rgba[0]));
        dielectricSky=std::move(texture);
        std::vector<float>().swap(pendingDielectricSky);
    }
    void Dispatch(nvrhi::IDevice* device,nvrhi::ICommandList* command,const std::shared_ptr<donut::engine::Scene>& scene,
            const RtrSceneRowChanges& rows,bool managed,nvrhi::rt::IAccelStruct* tlas,RtrSparseLighting& sources,nvrhi::ISampler* sampler,nvrhi::IBuffer* analytic,
            uint32_t lightCount,uint32_t lightRoot,uint32_t treeBase,nvrhi::ITexture* fallbackSky){
        std::optional<RtrDiagnostics::Scope> cpuPhase;
        cpuPhase.emplace(RtrDiagnostics::LightingResourceUpdates,1,0,2);
        const auto uploadScope=RtrGpuProfile::Begin(command,"NativeLightingUpload",-1);
        if(surfaceUpdates)surfaceUpdates(surfaceRows,surfaceDirty);
        EnsureAttributeBuffer(device,command,surfaceMaterials,std::max<size_t>(1,surfaceRows.size())*sizeof(rtr::upstream::SurfaceMaterialRow),sizeof(rtr::upstream::SurfaceMaterialRow),"Finite-signal surface materials");
        for(size_t slot=surfaceRows.size();slot<surfaceCoverage.size();++slot)surfaceCandidateCount-=surfaceCoverage[slot];
        surfaceCoverage.resize(surfaceRows.size());
        for(uint32_t slot:surfaceDirty){
            const auto& row=surfaceRows.at(slot);
            const bool candidate=row.indexOfRefraction>0&&(row.material.domain!=0||row.maskedOpacity!=1.f);
            surfaceCandidateCount-=surfaceCoverage.at(slot);surfaceCandidateCount+=candidate;surfaceCoverage[slot]=candidate;
        }
        if(!surfaceDirty.empty()){
            apertureField.Invalidate();
            RtrDiagnostics::Scope rowsScope(RtrDiagnostics::SceneMaterialRows,surfaceDirty.size(),surfaceDirty.size(),1,0,0,0,
                RtrDiagnostics::Material|RtrDiagnostics::Attributes,surfaceDirty.size()*sizeof(rtr::upstream::SurfaceMaterialRow));
            UploadAttributeRuns(command,surfaceMaterials,surfaceRows,surfaceDirty);++metadataUploads;
            attributeWork[3]+=surfaceDirty.size()*sizeof(rtr::upstream::SurfaceMaterialRow);
            surfaceDirty.clear();
        }
        UploadAttributes(device,command,scene,rows);UploadSurfaceRuns(device,command);sources.Upload(device,command);
        // Resolve names after resident instance rows are final, never persist scene GPU slots across frames.
        if(indirect&&directionalFlux.triangles.ResolveVolumes([&](const std::string& name){
            const auto found=instanceSlots.find(name);
            if(found==instanceSlots.end()||!(TraversalRoles(name)&MediumTraversalRole))
                throw std::invalid_argument("Optical triangle emitter medium is not resident in the traced scene: "+name);
            return found->second;
        }))retainedSignals=false;
        if(mask&DielectricMask){
            if(mediumTraversalCount&&!pendingDielectricSky.empty())UploadDielectricSky(device,command);
            auto& slots=constants.cameraSlots;
            slots.fill(cameraVolumes?UINT32_MAX:0u);
            if(cameraVolumes)for(size_t i=0;i<cameraVolumes->size();++i){
                const auto found=instanceSlots.find((*cameraVolumes)[i]);
                if(found==instanceSlots.end())throw std::invalid_argument("Camera medium is not resident in the traced scene");
                slots[i]=found->second+1u;
            }
        }
        const bool runMain=RunMainLighting();
        if(runMain&&sourceHistoryClear){for(auto& texture:sourceHistory)command->clearTextureUInt(texture,nvrhi::AllSubresources,0);sourceHistoryClear=false;}
        const bool seeded=runMain&&sourceHistoryActive&&!workStatisticsEnabled;
        auto* words=reinterpret_cast<uint32_t*>(constants.words.data());words[72]=uint32_t(applicationData.size());words[73]=uint32_t(publication);words[74]=uint32_t(publication>>32);
        const bool mappedSky=dielectricRadiance&&dielectricSky;
        words[75]=(workStatisticsEnabled?1:0)|((specialRoleCount||!alphaMeshes.empty())?2:0)|(instanceCandidates?4:0)|(seeded?8:0)|((maskedScalarCandidates||surfaceCandidateCount)?32:0)
            |(geometryGeneration!=lastGeometryGeneration?16:0)|(roleMaskTraversal?64:0)|(mappedSky?DielectricSkyFlag:0);
        words[76]=uint32_t(timeNanos);words[77]=uint32_t(uint64_t(timeNanos)>>32);
        if(!scrollingNormals.empty()){
            constexpr int64_t nanosPerSecond=1000000000;
            auto seconds=timeNanos/nanosPerSecond, nanos=timeNanos%nanosPerSecond;
            if(nanos<0){--seconds;nanos+=nanosPerSecond;}
            words[78]=uint32_t(seconds)&65535u;constants.words[79]=float(nanos)*1e-9f;
        }
        words[39]=lightCount;words[51]=lightRoot;words[59]=treeBase;
        const char* disableReuse=std::getenv("RTR_RTXPT_DISABLE_SIGNAL_REUSE");
        const bool runDirectionalFlux=indirect&&mediumTraversalCount&&directionalFlux.Prepared()&&(constants.words[47]>0||constants.words[55]>0);
        if(runDirectionalFlux)SyncDirectionalBounds(scene,rows,managed,constants.words[58]);
        else directionalBoundsSynchronized=false;
        if(sunPenumbra)SyncContourIndex(device,command,scene,rows,managed&&(mask&ContourMask)&&
            (constants.opticalViewport[0]+2)/3==width&&(constants.opticalViewport[1]+2)/3==height&&
            (constants.words[47]>0||constants.words[55]>0)&&scene->GetSceneGraph()->GetSkinnedMeshInstances().empty());
        else contourSynchronized=false;
        const char* diagnosticReplay=std::getenv("RTR_RTXPT_DIAGNOSTIC_LOCAL_REPLAY");
        const std::string_view replayMode=diagnosticReplay?diagnosticReplay:"";
        const char* cacheEnv=std::getenv("RTR_RTXPT_SURFACE_CACHE");
        const bool checkSurface=replayMode=="surface-validate";
        const bool useSurface=checkSurface||(replayMode.empty()&&cacheEnv&&std::string_view(cacheEnv)=="1");
        const bool retain=retainSignalsAllowed&&!workStatisticsEnabled&&!useSurface&&replayMode.empty()
            &&(!disableReuse||std::string(disableReuse)!="1");
        const bool probeFrame=dielectricRadiance&&dielectricProbe.Select(sequence,sceneRevision,width,height,constants.words.data(),timeNanos);
        const bool runFiniteFlux=indirect&&mediumTraversalCount&&directionalFlux.Prepared()&&!directionalFlux.triangles.Empty();
        if(materialIndependentDiffuse&&reconstruction.requested)
            throw std::logic_error("Material-independent diffuse output requires reconstruction NONE");
        // RR rewrites its result every evaluation. In this case the finite
        // pass must composite again, without entering the RR history.
        const bool reuse=!selectedSparseDirect&&!probeFrame&&!(runFiniteFlux&&reconstruction.requested)&&retain&&retainedSignals
            &&(scrollingNormals.empty()||std::memcmp(words+76,retainedConstants.words.data()+76,2*sizeof(uint32_t))==0)
            &&retainedReconstruction==reconstruction.requested&&retainedInputGeneration==inputGeneration
            &&retainedAnalyticGeneration==analyticGeneration
            &&retainedSourceGeneration==sources.work[1]&&retainedMetadata==metadataUploads
            &&std::memcmp(constants.words.data(),retainedConstants.words.data(),72*sizeof(float))==0
            &&std::memcmp(constants.words.data()+80,retainedConstants.words.data()+80,16*sizeof(float))==0
            &&constants.cameraSlots==retainedConstants.cameraSlots
            &&constants.opticalViewport==retainedConstants.opticalViewport
            &&constants.exteriorMedium==retainedConstants.exteriorMedium
            &&(words[75]&~16u)==(reinterpret_cast<const uint32_t*>(retainedConstants.words.data())[75]&~16u);
        if(reuse){
            RtrGpuProfile::End(command,uploadScope);
            cpuPhase.reset();
            cpuPhase.emplace(RtrDiagnostics::LightingReuseRecord,1,0,2);
            const auto scope=RtrGpuProfile::Begin(command,"NativeLightingReuse",-1);
            if(reconstruction.requested){
                // A repeated camera and unchanged scene have zero screen motion.
                // Do not reuse the nonzero motion from the last changed frame.
                nvrhi::BindingSetDesc unused;
                reconstruction.Bind(command,unused,constants.words.data(),sequence);
                command->clearTextureFloat(reconstruction.guides[3],nvrhi::AllSubresources,nvrhi::Color(0));
            }
            RtrGpuProfile::End(command,scope);
            if(reconstruction.requested)reconstruction.Evaluate(device,command,indirect,constants.words.data(),sequence);
            cpuPhase.reset();
            cpuPhase.emplace(RtrDiagnostics::LightingEncodeRecord,1,0,2);
            EncodeOutputs(device,command);++executedFrames;return;
        }
        retainedSignals=false;
        const bool singlePass=useSurface&&!checkSurface;
        const bool replayStatic=replayMode=="static"||replayMode=="static-validate";
        const bool replayReference=replayMode=="reference-validate";
        const bool replayValidate=checkSurface||replayReference||replayMode=="validate"||replayMode=="static-validate";
        const bool replayRequested=useSurface||replayValidate||replayStatic||replayMode=="1";
        uint32_t replayGate=0;
        if(replayRequested){
            replayGate=(!runMain?1u:0u)|(selectedSparseDirect?2u:0u)|(useApertureField?4u:0u)
                |(workStatisticsEnabled?8u:0u)|(reconstruction.requested?16u:0u)
                |(lightReceivers?32u:0u)|(!sunPenumbra?64u:0u)|(!sources.SingleGroup()?128u:0u)
                |(!sources.ChannelExecutor()?256u:0u)|(!UseDirectPipeline(sources.VisibleMax())?512u:0u)
                |(lightCount>1?2048u:0u)|(replayStatic&&sources.dynamicCount>64?4096u:0u)
                |(!(mask&1u)||!direct?8192u:0u)|(useSurface&&(!bakeInputs||sources.records.size()>RtrSparseLighting::Maximum)?32768u:0u)
                |(useSurface&&(!managed||!scene->GetSceneGraph()->GetSkinnedMeshInstances().empty())?16384u:0u);
            if(replayGate!=localReplayLastGate){
                std::fprintf(stderr,"RTXPT diagnostic local replay: gate=0x%x dynamic=%zu analytic=%u\n",
                    replayGate,size_t(sources.dynamicCount),unsigned(lightCount));
                localReplayLastGate=replayGate;
            }
        }
        const bool localReplayEnabled=replayRequested&&replayGate==0;
        if(checkSurface&&replayGate)std::fprintf(stderr,"RTXPT surface bypass: sequence=%llu gate=%u lights=%zu\n",
            (unsigned long long)sequence,replayGate,sources.records.size());
        nvrhi::IBuffer* replayWork=nullptr;
        uint32_t chainOffset=0;
        if(checkSurface)replayCheck.trace.Open();
        const bool chain=checkSurface&&replayCheck.trace.file;
        surfaceCache.trace=chain?&replayCheck.trace:nullptr;
        if(localReplayEnabled){
            const uint64_t sampleBytes=singlePass?0:uint64_t(width)*height*(replayValidate?RTR_REPLAY_CHECK_SAMPLE:RTR_REPLAY_SAMPLE);
            const uint64_t payloadEnd=RTR_REPLAY_PREFIX+sampleBytes;
            const uint64_t normalBytes=payloadEnd+(replayStatic?RTR_DYNAMIC_HEADER_BYTES:0)
                +(useSurface?RTR_SURFACE_HEADER_BYTES+RtrSurfaceCache::TableBytes:0);
            const uint64_t bytes=normalBytes+(chain?uint64_t(width)*height*RTR_SURFACE_CHAIN_STRIDE:0);
            const uint64_t replayBudget=(chain?192ull:128ull)*1024*1024;
            if(chain){
                if(!width||!height||bytes>replayBudget)throw std::runtime_error("Surface chain buffer exceeds capture budget");
                chainOffset=uint32_t(normalBytes);
            }
            if(width&&height&&bytes<=replayBudget){
                if(!localReplaySamples||localReplayBytes!=bytes){
                    surfaceCache.Invalidate();
                    nvrhi::BufferDesc desc;desc.byteSize=bytes;desc.canHaveRawViews=desc.canHaveUAVs=true;
                    desc.debugName=useSurface?"Exact world surface lighting":"Diagnostic local-light replay";
                    desc.initialState=nvrhi::ResourceStates::UnorderedAccess;desc.keepInitialState=true;
                    if(localReplaySamples)Retire(device,{localReplaySamples});
                    localReplaySamples=device->createBuffer(desc);localReplayBytes=bytes;
                }
                if(localReplaySamples){
                    replayWork=localReplaySamples.Get();
                    bool reset=true;
                    if(useSurface){
                        BakeSurfaces(scene,sources,checkSurface);
                        reset=surfaceCache.phase==1;
                        if(checkSurface||reset)std::fprintf(stderr,"RTXPT surface input: sequence=%llu phase=%u built=%u reused=%u dirty=%u valid=%u dynamic=%zu static=%zu single=%u\n",
                            static_cast<unsigned long long>(sequence),surfaceCache.phase,surfaceCache.built,surfaceCache.reused,surfaceCache.cleared,surfaceCache.valid,
                            size_t(sources.dynamicCount),sources.records.size()-sources.dynamicCount,unsigned(singlePass));
                    }else surfaceCache.Invalidate();
                    if(reset)command->clearBufferUInt(localReplaySamples,0);
                    else if(checkSurface||internalTiming.lighting){
                        static constexpr std::array<uint32_t,RTR_REPLAY_PREFIX/4> zero{};
                        command->writeBuffer(localReplaySamples,zero.data(),sizeof(zero));
                    }
                    if(useSurface){
                        const auto* view=constants.words.data()+16;
                        const bool moved=checkSurface&&!reset&&!std::equal(surfaceView.begin(),surfaceView.end(),view);
                        std::copy_n(view,surfaceView.size(),surfaceView.begin());
                        const uint32_t header[]={surfaceCache.active,surfaceCache.phase,surfaceCache.generation,RTR_SURFACE_MAGIC|uint32_t(moved),
                            std::bit_cast<uint32_t>(surfaceCache.base[0]),std::bit_cast<uint32_t>(surfaceCache.base[1]),std::bit_cast<uint32_t>(surfaceCache.base[2]),0};
                        const uint64_t surfaceHeader=RTR_SURFACE_HEADER(sampleBytes);
                         if(checkSurface)std::fprintf(stderr,"RTXPT surface layout: sequence=%llu header=%llu bytes=%llu moved=%u camera=%.7g,%.7g,%.7g forward=%.7g,%.7g,%.7g pageCapacity=%u\n",
                             (unsigned long long)sequence,(unsigned long long)surfaceHeader,(unsigned long long)bytes,unsigned(moved),view[16],view[17],view[18],view[2],view[6],view[10],RTR_SURFACE_LIGHTS);
                        command->writeBuffer(localReplaySamples,header,sizeof(header),surfaceHeader);
                        if(chain){
                             replayCheck.trace.Add({18,width,height,chainOffset,unsigned(bytes),unsigned(surfaceHeader),header[0],header[1],header[2],header[3],header[4],header[5],header[6],unsigned(surfaceCache.upload&&surfaceCache.active),unsigned(reset),RTR_SURFACE_LIGHTS});
                            replayCheck.trace.End(surfaceCache.phase,surfaceCache.generation,surfaceCache.active,unsigned(surfaceCache.upload),unsigned(surfaceHeader),unsigned(normalBytes),surfaceCache.traceMoving);
                        }
                        if(surfaceCache.upload&&surfaceCache.active){
                            command->writeBuffer(localReplaySamples,surfaceCache.atlas.data(),surfaceCache.atlas.size()*4,surfaceHeader+RTR_SURFACE_HEADER_BYTES);
                            command->writeBuffer(localReplaySamples,surfaceCache.coefficients.data(),sizeof(surfaceCache.coefficients),surfaceHeader+RTR_SURFACE_HEADER_BYTES+RTR_SURFACE_ENTRIES*4);
                        }
                    }else if(replayStatic){
                        struct DynamicBounds {
                            std::array<uint32_t,4> header{};
                            std::array<std::array<float,4>,128> limits{};
                        } bounds;
                        static_assert(sizeof(bounds)==RTR_DYNAMIC_HEADER_BYTES);
                        for(const auto& light:sources.records){
                            if(!(uint32_t(light.identity[3])&1u))continue;
                            if(bounds.header[0]>=64){bounds.header[0]=65;break;}
                            const uint32_t index=bounds.header[0]++;
                            for(unsigned a=0;a<3;++a){
                                // Both support metrics are bounded by this axis interval.
                                const float pad=light.extent[a]+light.direction[3]*1.00001f+.01f;
                                bounds.limits[2*index][a]=light.position[a]-pad;
                                bounds.limits[2*index+1][a]=light.position[a]+pad;
                            }
                        }
                        command->writeBuffer(localReplaySamples,&bounds,sizeof(bounds),payloadEnd);
                    }
                    for(unsigned i=singlePass?1u:0u;i<2;++i){
                        if(!replayConstants[i]){
                            nvrhi::BufferDesc cb;cb.byteSize=sizeof(Constants);cb.isConstantBuffer=true;
                            cb.debugName=i?"Local replay parameters":"Local capture parameters";
                            cb.initialState=nvrhi::ResourceStates::ConstantBuffer;cb.keepInitialState=true;
                            replayConstants[i]=device->createBuffer(cb);
                            if(!replayConstants[i])throw std::runtime_error("Cannot allocate replay parameters");
                        }
                        Constants params=constants;
                        const uint32_t flags=words[75]|(i?RTR_REPLAY_READ:RTR_REPLAY_CAPTURE)|
                            (replayValidate?RTR_REPLAY_CHECK:0u)|(replayStatic?RTR_REPLAY_STATIC:0u)|
                            (replayReference?RTR_REPLAY_REFERENCE:0u)|(useSurface?RTR_SURFACE_CACHE:0u)|(chain?RTR_SURFACE_CHAIN:0u);
                        std::memcpy(&params.words[75],&flags,sizeof(flags));
                        command->writeBuffer(replayConstants[i],&params,sizeof(params));
                    }
                }
            }
        }
        command->writeBuffer(constantBuffer,&constants,sizeof(constants));
        RtrGpuProfile::End(command,uploadScope);
        cpuPhase.reset();
        cpuPhase.emplace(RtrDiagnostics::LightingFrameBindings,1,0,2);
        nvrhi::BindingSetDesc bindings;bindings.bindings={nvrhi::BindingSetItem::ConstantBuffer(0,constantBuffer),
            nvrhi::BindingSetItem::RayTracingAccelStruct(0,tlas),nvrhi::BindingSetItem::StructuredBuffer_SRV(1,scene->GetInstanceBuffer()),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(2,scene->GetGeometryBuffer()),nvrhi::BindingSetItem::StructuredBuffer_SRV(3,scene->GetMaterialBuffer()),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(4,sources.sourceBuffer),nvrhi::BindingSetItem::StructuredBuffer_SRV(5,sources.treeBuffer),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(6,instances),nvrhi::BindingSetItem::StructuredBuffer_SRV(7,baselineCoordinates),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(8,geometryBaselines),nvrhi::BindingSetItem::RawBuffer_SRV(9,application),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(10,lookup),nvrhi::BindingSetItem::StructuredBuffer_SRV(11,analytic),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(12,surfaceMaterials),nvrhi::BindingSetItem::Sampler(0,sampler),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(13,surfaceIndices),
            nvrhi::BindingSetItem::Texture_UAV(0,direct?direct:dummyColor),nvrhi::BindingSetItem::Texture_UAV(1,indirect?indirect:dummyColor),
            nvrhi::BindingSetItem::Texture_UAV(2,geometry?geometry:dummyColor),nvrhi::BindingSetItem::Texture_UAV(3,identity?identity:dummyIdentity),nvrhi::BindingSetItem::RawBuffer_UAV(4,work),
            nvrhi::BindingSetItem::Texture_UAV(12,directionalSpecular?directionalSpecular:dummyColor)};
        for(uint32_t i=0;i<8;++i){if(!textureSamplers[i])throw std::runtime_error("Adapter texture sampler is not configured");bindings.bindings.push_back(nvrhi::BindingSetItem::Sampler(i+1,textureSamplers[i]));}
        nvrhi::BindingSetDesc penumbraBindings;
        if(sunPenumbra){
            penumbraBindings=bindings;
            penumbraBindings.bindings.push_back(nvrhi::BindingSetItem::Texture_SRV(14,sunEvidence));
            penumbraBindings.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(14,sunPenumbra));
            penumbraBindings.bindings.push_back(nvrhi::BindingSetItem::StructuredBuffer_SRV(15,contourNodes));
        }
        bindings.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(13,sunEvidence?sunEvidence:dummyColor));
        nvrhi::BindingSetDesc fluxBindings;
        if(runDirectionalFlux||runFiniteFlux)fluxBindings=bindings;
        nvrhi::IBindingSet* dielectricBinding=nullptr;
        nvrhi::IBindingSet* classifyBinding=nullptr;
        nvrhi::IBindingSet* refineBinding=nullptr;
        nvrhi::BindingSetHandle probeBinding;
        if(dielectricRadiance){
            if(dielectricRefinement){
                nvrhi::BindingSetDesc classify;
                classify.bindings={nvrhi::BindingSetItem::ConstantBuffer(0,constantBuffer),
                    nvrhi::BindingSetItem::Texture_SRV(18,dielectricDetailMask),
                    nvrhi::BindingSetItem::Texture_SRV(CoarseDielectricSrv,dielectricRadiance),
                    nvrhi::BindingSetItem::Texture_UAV(RefinementUav,dielectricRefinement),
                    nvrhi::BindingSetItem::RawBuffer_UAV(RefinementJobsUav,dielectricRefinementJobs),
                    nvrhi::BindingSetItem::RawBuffer_UAV(RefinementDispatchUav,dielectricRefinementDispatch)};
                classifyBinding=dielectricClassifyBindings.Get(device,classify,dielectricClassifyLayout);
                auto refine=bindings;
                refine.bindings.push_back(nvrhi::BindingSetItem::Texture_SRV(DielectricSkySrv,mappedSky?dielectricSky.Get():fallbackSky));
                refine.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(RefinementUav,dielectricRefinement));
                refine.bindings.push_back(nvrhi::BindingSetItem::RawBuffer_SRV(RefinementJobsSrv,dielectricRefinementJobs));
                refineBinding=dielectricRefineBindings.Get(device,refine,dielectricRefineLayout);
            }
            bindings.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(DielectricUav,dielectricRadiance));
            bindings.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(20,dielectricDetailMask?dielectricDetailMask:dummyColor));
            bindings.bindings.push_back(nvrhi::BindingSetItem::Texture_SRV(DielectricSkySrv,mappedSky?dielectricSky.Get():fallbackSky));
            if(probeFrame){
                auto* trace=dielectricProbe.Allocate(device);
                bindings.bindings.push_back(nvrhi::BindingSetItem::RawBuffer_UAV(RtrDielectricProbe::UavSlot,trace));
                probeBinding=device->createBindingSet(bindings,dielectricProbe.layout);
                if(!probeBinding)throw std::runtime_error("Could not allocate dielectric probe bindings");
                dielectricBinding=probeBinding.Get();
                bindings.bindings.pop_back();
            }else dielectricBinding=dielectricDispatchBindings.Get(device,bindings,dielectricLayout);
            bindings.bindings.pop_back();
            bindings.bindings.pop_back();
            bindings.bindings.pop_back();
        }
        auto dispatchDielectric=[&]{
            nvrhi::ComputeState state;state.pipeline=probeFrame?dielectricProbe.pipeline:dielectricPipelines[singleOpticalChannelGroup];
            state.bindings={dielectricBinding,scene->GetDescriptorTable()};
            {
                RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingDielectricRecord,1,0,2);
                if(probeFrame)dielectricProbe.Begin(command);
                const auto scope=RtrGpuProfile::Begin(command,"DielectricRadiance",-1);
                command->setComputeState(state);command->dispatch((width+7)/8,(height+7)/8);
                RtrGpuProfile::End(command,scope);
                if(probeFrame)dielectricProbe.End(command);
            }
            if(refineBinding){
                RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingRefinementRecord,1,0,2);
                const auto refineScope=RtrGpuProfile::Begin(command,"DielectricRefinement",-1);
                // Only issue child timestamps on frames that already own the parent query.
                auto refinementStage=[&](const char* name){return refineScope.queue<0?RtrGpuProfile::Token{}:
                    RtrGpuProfile::Begin(command,name,static_cast<int>(refineScope.serial));};
                const uint32_t headers=(width*height+3)/4;
                nvrhi::ComputeState classify;classify.pipeline=dielectricClassifyPipeline;classify.bindings={classifyBinding};
                auto stage=refinementStage("DielectricClassify");
                command->setComputeState(classify);
                command->dispatch(std::min((headers+63)/64,1024u),(headers+65535)/65536);
                RtrGpuProfile::End(command,stage);
                // Descriptor tables stay bound across the three dispatches. Explicitly order
                // writes to the tile counts and admission flags even when the backend caches bindings.
                stage=refinementStage("DielectricQuota");
                command->setBufferState(dielectricRefinementJobs,nvrhi::ResourceStates::UnorderedAccess);
                classify.pipeline=dielectricQuotaPipeline;command->setComputeState(classify);command->dispatch(1,1,1);
                RtrGpuProfile::End(command,stage);
                stage=refinementStage("DielectricAllocation");
                command->setBufferState(dielectricRefinementJobs,nvrhi::ResourceStates::UnorderedAccess);
                command->setTextureState(dielectricRefinement,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
                classify.pipeline=dielectricAllocationPipeline;command->setComputeState(classify);
                command->dispatch(std::min((headers+63)/64,1024u),(headers+65535)/65536);
                RtrGpuProfile::End(command,stage);
                stage=refinementStage("DielectricTraceJobs");
                state.pipeline=dielectricRefinePipelines[singleOpticalChannelGroup];state.bindings={refineBinding,scene->GetDescriptorTable()};
                state.indirectParams=dielectricRefinementDispatch;
                command->setComputeState(state);
                command->dispatchIndirect(0);
                RtrGpuProfile::End(command,stage);
                RtrGpuProfile::End(command,refineScope);
            }
        };
        auto rememberSignals=[&]{
            if(retain){retainedConstants=constants;retainedReconstruction=reconstruction.requested;retainedInputGeneration=inputGeneration;
                retainedAnalyticGeneration=analyticGeneration;
                retainedSourceGeneration=sources.work[1];retainedMetadata=metadataUploads;retainedSignals=true;}
            lastGeometryGeneration=geometryGeneration;
        };
        if(!runMain){
            cpuPhase.reset();
            dispatchDielectric();rememberSignals();++executedFrames;return;
        }
        if(reconstruction.requested)reconstruction.Bind(command,bindings,constants.words.data(),sequence);
        auto binding=dispatchBindings.Get(device,bindings,reconstruction.requested?reconstruction.layout:layout);
        cpuPhase.reset();
        cpuPhase.emplace(RtrDiagnostics::LightingMainRecord,1,0,2);
        if(workStatisticsEnabled)command->clearBufferUInt(work,0);
        nvrhi::ComputeState state;state.pipeline=pipeline;state.bindings={binding,scene->GetDescriptorTable()};
        bool timedFrame=false;
        const char* dispatchName=replayWork?(singlePass?"WorldSurfaceLighting":"DiagnosticLocalReplayCapture"):"NativeLightingDispatch";
        auto replayBinding=[&](unsigned index)->nvrhi::IBindingSet*{
            auto desc=bindings;
            desc.bindings[0]=nvrhi::BindingSetItem::ConstantBuffer(0,replayConstants[index]);
            for(auto& item:desc.bindings)if(item.slot==4&&item.type==nvrhi::ResourceType::RawBuffer_UAV)
                item=nvrhi::BindingSetItem::RawBuffer_UAV(4,replayWork);
            if(timedFrame)desc=internalTiming.Bindings(desc,replayWork);
            return replayBindings[index+(timedFrame?2:0)].Get(device,desc,timedFrame?internalTiming.lightingLayout:layout);
        };
        if(selectedSparseDirect){
            auto& h=visibilityHistory;const auto cb=h.Record(constants.words.data(),words[75],sequence);
            command->writeBuffer(h.constants,&cb,sizeof(cb));
            state.pipeline=selectedSparseDirect;state.bindings.push_back(h.bindings[h.readIndex].value);
            dispatchName=cb.historyAvailable?"SparseDirectHistoryReadable":"SparseDirectHistoryCold";
        }
        const auto dispatchScope=RtrGpuProfile::Begin(command,dispatchName,-1,0,selectedSparseDirect?visibilityHistory.generation:0);
        if(selectedSparseDirect){
            command->setComputeState(state);command->dispatch((width+7)/8,(height+7)/8);
        }else if(UseReceiverSignalsPipeline()){
            state.pipeline=receiverSignalsPipeline;command->setComputeState(state);command->dispatch((width+7)/8,(height+7)/8);
        }else if(UseDirectionalLightingPipeline(sources,lightCount)){
            state.pipeline=directionalLightingPipeline;command->setComputeState(state);command->dispatch((width+7)/8,(height+7)/8);
        }else{if(reconstruction.requested)state.pipeline=lightCount<=1
                ?(sources.SingleGroup()?reconstruction.sparseOnlySingleGroupPipeline:sources.PairGroups()?reconstruction.sparseOnlyPairGroupPipeline:sources.SmallGroups()?reconstruction.sparseOnlySmallGroupPipeline:reconstruction.sparseOnlyPipeline)
                :(sources.SingleGroup()?reconstruction.singleGroupPipeline:sources.PairGroups()?reconstruction.pairGroupPipeline:sources.SmallGroups()?reconstruction.smallGroupPipeline:reconstruction.pipeline);
            else state.pipeline=lightCount<=1
                ?(sources.SingleGroup()?sparseOnlySingleGroupPipeline:sources.PairGroups()?sparseOnlyPairGroupPipeline:sources.SmallGroups()?sparseOnlySmallGroupPipeline:sparseOnlyPipeline)
                :(sources.SingleGroup()?singleGroupPipeline:sources.PairGroups()?pairGroupPipeline:sources.SmallGroups()?smallGroupPipeline:pipeline);
            if(workStatisticsEnabled&&sources.VisibleMax()){
                const unsigned variant=sources.SingleGroup()?1+(lightCount<=1?2:0):sources.PairGroups()?6+(lightCount<=1?1:0):sources.SmallGroups()?4+(lightCount<=1?1:0):(lightCount<=1?2:0);
                state.pipeline=reconstruction.requested?reconstruction.countedMaxPipelines[variant]:countedMaxPipelines[variant];
            }
            const bool directOnly=!workStatisticsEnabled&&UseDirectPipeline(sources.VisibleMax());
            if(!workStatisticsEnabled){
                const unsigned variant=sources.SingleGroup()?1+(lightCount<=1?2:0):sources.PairGroups()?6+(lightCount<=1?1:0):sources.SmallGroups()?4+(lightCount<=1?1:0):(lightCount<=1?2:0);
                const unsigned maxVariant=variant+(sources.dynamicCount==sources.records.size()?8:0);
                state.pipeline=reconstruction.requested
                    ?(sources.VisibleMax()?reconstruction.maxPipelines[maxVariant]:reconstruction.uninstrumentedPipelines[variant])
                    :(sources.VisibleMax()?maxPipelines[maxVariant]:(directOnly?directPipelines:uninstrumentedPipelines)[variant]);
                if(sources.VisibleMax()){
                    nvrhi::BindingSetDesc history;
                    history.bindings={nvrhi::BindingSetItem::Texture_SRV(0,sourceHistory[sourceHistoryRead]),
                        nvrhi::BindingSetItem::Texture_UAV(0,sourceHistory[1-sourceHistoryRead])};
                    state.bindings.push_back(sourceHistoryBindings[sourceHistoryRead].Get(device,history,sourceHistoryLayout));
                }
            }
            if(sources.ChannelExecutor()){
                const unsigned variant=sources.SingleGroup()?1+(lightCount<=1?2:0):sources.PairGroups()?6+(lightCount<=1?1:0):sources.SmallGroups()?4+(lightCount<=1?1:0):(lightCount<=1?2:0);
                state.pipeline=directOnly?directChannelPipelines[variant]
                    :(reconstruction.requested?reconstruction.channelMaxPipelines:channelMaxPipelines)[(workStatisticsEnabled?8:0)+variant];
            }
            const bool singleDirect=!useApertureField&&sunPenumbra&&sources.SingleGroup()&&sources.ChannelExecutor()
                &&state.pipeline==directChannelPipelines[1];
            const bool queued=singleDirect&&(mask&1u)&&lightReceivers&&lightShade[0].pipeline;
            if(singleDirect&&internalTiming.lighting&&internalTiming.Begin(command,sequence)){
                timedFrame=true;
                if(!queued){
                    state.pipeline=internalTiming.lighting;
                    if(!replayWork)state.bindings[0]=timedLightingBindings.Get(device,internalTiming.Bindings(bindings),internalTiming.lightingLayout);
                }
            }
            if(replayWork){
                if(!singleDirect||queued)throw std::logic_error("Replay requires single-group direct lighting");
                state.bindings[0]=replayBinding(singlePass?1u:0u);
            }
            if(queued)RecordLightingQueue(device,command,scene->GetDescriptorTable(),bindings,timedFrame,int(dispatchScope.slot));
            else if(useApertureField)apertureField.Record(command,state,width,height,constants.words.data(),{0,apertureMaterialRevision,sources.work[1],0,publication,
                (uint64_t(words[58])<<32)|words[71],uint64_t(words[75]&~16u),inputGeneration});
            else{command->setComputeState(state);command->dispatch((width+7)/8,(height+7)/8);}}
         RtrGpuProfile::End(command,dispatchScope);
         if(replayWork&&!singlePass){
             // Compare the same inputs in one command list; never consume a
             // previous frame's samples or reuse this result on later frames.
             // The two dispatches access the same raw UAV. Force an explicit
             // state transition so captured records are visible to the reader.
             command->setBufferState(localReplaySamples,nvrhi::ResourceStates::CopySource);
             command->commitBarriers();
             command->setBufferState(localReplaySamples,nvrhi::ResourceStates::UnorderedAccess);
             command->commitBarriers();
             state.bindings[0]=replayBinding(1);
             const auto replayScope=RtrGpuProfile::Begin(command,"DiagnosticLocalReplayRead",-1);
             command->setComputeState(state);command->dispatch((width+7)/8,(height+7)/8);
             RtrGpuProfile::End(command,replayScope);
              if(replayValidate)replayCheck.Record(device,command,replayWork,sequence,width*height,replayReference,timedFrame,useSurface?surfaceCache.phase:0,chainOffset);
         }
         cpuPhase.reset();
        bool finestFluxGuideReady=false;
        if(runDirectionalFlux){
            RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingDirectionalFluxRecord,1,0,2);
            finestFluxGuideReady=directionalFlux.Dispatch(device,command,scene->GetDescriptorTable(),fluxBindings,constants.words.data(),&directionalMedia,width,height,
                materialIndependentDiffuse);
        }
        if(sunPenumbra){
            RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingPenumbraRecord,1,0,2);
            const auto scope=RtrGpuProfile::Begin(command,"DirectionalEdgePenumbra",-1);
            if(grassOwners&&grassShade&&sources.SingleGroup()&&sources.ChannelExecutor()&&!useApertureField&&(!timedFrame||timedGrassShade)){
                const auto classifyTime=RtrGpuProfile::Begin(command,"DirectionalEdgeQueueClassify",int(scope.slot));
                command->clearBufferUInt(grassCount,0);
                auto classify=penumbraBindings;
                classify.bindings.push_back(nvrhi::BindingSetItem::StructuredBuffer_UAV(21,grassOwners));
                classify.bindings.push_back(nvrhi::BindingSetItem::RawBuffer_UAV(22,grassCount));
                nvrhi::ComputeState stage;stage.pipeline=grassClassify;
                stage.bindings={grassClassifyBindings.Get(device,classify,grassClassifyLayout),scene->GetDescriptorTable()};
                command->setComputeState(stage);command->dispatch((width+7)/8,(height+7)/8);
                RtrGpuProfile::End(command,classifyTime);
                const auto argsTime=RtrGpuProfile::Begin(command,"DirectionalEdgeQueueArgs",int(scope.slot));
                nvrhi::BindingSetDesc args;args.bindings={nvrhi::BindingSetItem::RawBuffer_SRV(22,grassCount),nvrhi::BindingSetItem::RawBuffer_UAV(23,grassDispatch)};
                stage.pipeline=grassArgsPipeline;stage.bindings={grassArgsBindings.Get(device,args,grassArgsLayout)};
                command->setComputeState(stage);command->dispatch(1,1,1);
                RtrGpuProfile::End(command,argsTime);
                const auto shadeTime=RtrGpuProfile::Begin(command,"DirectionalEdgeQueueShade",int(scope.slot));
                auto shade=penumbraBindings;
                shade.bindings.push_back(nvrhi::BindingSetItem::StructuredBuffer_SRV(21,grassOwners));
                shade.bindings.push_back(nvrhi::BindingSetItem::RawBuffer_SRV(22,grassCount));
                stage.pipeline=timedFrame?timedGrassShade:grassShade;
                 stage.bindings={timedFrame?timedGrassShadeBindings.Get(device,internalTiming.Bindings(shade,replayWork),timedGrassShadeLayout)
                    :grassShadeBindings.Get(device,shade,grassShadeLayout),scene->GetDescriptorTable()};
                stage.indirectParams=grassDispatch;
                command->setComputeState(stage);command->dispatchIndirect(0);
                RtrGpuProfile::End(command,shadeTime);
            }else{
            auto edgeBindings=penumbraDispatchBindings.Get(device,penumbraBindings,penumbraLayout);
            nvrhi::ComputeState edge;
            edge.pipeline=singleGroupPenumbraPipeline&&sources.SingleGroup()&&sources.ChannelExecutor()
                ?singleGroupPenumbraPipeline:penumbraPipeline;
            edge.bindings={edgeBindings,scene->GetDescriptorTable()};
            if(timedFrame){
                edge.pipeline=internalTiming.edge;
                 edge.bindings[0]=timedEdgeBindings.Get(device,internalTiming.Bindings(penumbraBindings,replayWork),internalTiming.edgeLayout);
            }
            if(useApertureField&&apertureField.pending){
                edge.pipeline=apertureContourPipeline;
                edge.bindings.push_back(apertureField.contourBindings[apertureField.read].value);
            }
            command->setComputeState(edge);command->dispatch((width+7)/8,(height+7)/8);
            }
            RtrGpuProfile::End(command,scope);
             if(timedFrame)internalTiming.End(command,replayWork);
        }
        if(dielectricBinding)dispatchDielectric();
        if(seeded)sourceHistoryRead=1-sourceHistoryRead;
        if(reconstruction.requested){
            RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingReconstructionRecord,1,0,2);
            reconstruction.Evaluate(device,command,indirect,constants.words.data(),sequence);
        }
        if(runFiniteFlux){
            RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingFiniteFluxRecord,1,0,2);
            directionalFlux.Dispatch(device,command,scene->GetDescriptorTable(),fluxBindings,constants.words.data(),
                nullptr,width,height,materialIndependentDiffuse,reconstruction.requested?reconstruction.result.Get():indirect.Get(),finestFluxGuideReady);
        }
        rememberSignals();
        RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingEncodeRecord,1,0,2);
        EncodeOutputs(device,command);++executedFrames;
    }
};
