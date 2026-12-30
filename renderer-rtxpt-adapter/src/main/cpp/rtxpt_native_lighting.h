#pragma once
#include "rtxpt_receiver_geometry_row.h"
#include "rtxpt_scene_delta.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <functional>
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
#include "rtxpt_world_fault_trace.h"
#include "rtxpt_internal_gpu_timing.h"
#include "rtxpt_native_rr.h"
#include "rtxpt_visibility_history.h"
#include "rtxpt_direct_regions.h"
#include "rtxpt_visible_surface.h"
#include "rtxpt_world_shading.h"
#include "rtxpt_resource_reclaimer.h"
#include "rtxpt_directional_flux.h"
#include "rtxpt_contour_caster_index.h"
#include "rtxpt_dielectric_probe.h"
#include "rtxpt_aperture_field.h"
#include "RtrLightingBudget.h"
#include "rtxpt_lighting_budget_trace.h"

// Independent execution resources. The caller supplies the existing scene/AS,
// descriptor table and command list; this object never owns a second RT scene.
class RtrNativeLightingPass {
public:
    static constexpr uint32_t AbiVersion=1;
    static constexpr unsigned DielectricSignal=6;
    static constexpr uint32_t DielectricMask=1u<<DielectricSignal,LegacySignalMask=DielectricMask-1;
    static constexpr uint32_t RefinementMask=DielectricMask<<1;
    static constexpr uint32_t ContourMask=1u<<8;
    static constexpr uint32_t DirectRefinementMask=1u<<9,ReliefDepthUav=25;
    static constexpr uint32_t DirectDispatchMask=LegacySignalMask|ContourMask|DirectRefinementMask;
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
    uint64_t regionalMetadataRevision=0;
    // Eligibility only. The regional journal owns the sole publication proof.
    bool retainedSignals=false;
    bool materialIndependentDiffuse=false;
    uint64_t inputGeneration=0;
    uint64_t geometryGeneration=0,lastGeometryGeneration=0;
    uint64_t analyticGeneration=0;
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
    nvrhi::TextureHandle directRefinement,reliefDepth;
    nvrhi::BufferHandle directRefinementConstants;
    nvrhi::BindingLayoutHandle directClassifyLayout,directRefineLayout;
    nvrhi::ComputePipelineHandle directClassifyPipeline,directQuotaPipeline,directAllocatePipeline;
    std::array<nvrhi::ComputePipelineHandle,2> directRefinePipelines;
    RtrCachedBindings directClassifyBindings,directRefineBindings;
    bool singleDirectGroup=false;
    bool emptyHostChannelGroup=false;
    rtr::lightingBudget::DirectPlan directPlan;
    RtrLightingBudgetTrace directBudgetTrace;
    uint32_t directJobs=0;
    // Scratch queue and indirect arguments are consumed before the next atlas starts.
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
    uint64_t auditFirstFlux=~uint64_t(0);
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
    RtrVisibleSurface visibleSurface;
    RtrWorldShading worldShading;
    bool preparedWorld=false;
    rtr::direct::Regions<Constants> directRegions;
    rtr::direct::Derivatives<Constants> opticalProof,edgeProof;
    uint64_t opticalRevision=0;
    std::array<nvrhi::ComputePipelineHandle,8> surfaceDirectSum,surfaceDirectChannel;
    nvrhi::ComputePipelineHandle surfaceDirectional,selectedSurface;
    std::array<bool,17> unavailableSurfaceVariants{};
    nvrhi::TextureHandle indirectBase;
    bool regionalDirect=false;
    const char* regionalFallback="not-prepared";
    const char* surfaceStatus="not-prepared";
    unsigned directTraceCount=0;
    unsigned directFinishTraceCount=0,directPublishTraceCount=0;
    void TraceDirectPublish(uint64_t frame,const char* route,bool ok,const char* reason){
        if(rtr::direct::TraceNext(directPublishTraceCount,frame))std::fprintf(stderr,
            "RTR_DIRECT_PUBLISH frame=%llu route=%s ok=%u reason=%s revision=%llu attributes=%llu\n",
            (unsigned long long)frame,route,unsigned(ok),reason,(unsigned long long)sceneRevision,(unsigned long long)publication);
    }
    void FinishDirect(uint64_t frame,bool ok,const char* why){
        const auto recorded=directRegions.recorded;
        directRegions.Finish(frame,ok,why);
        if(!directRegions.Tracking())retainedSignals=false;
        if(frame&&active&&rtr::direct::TraceNext(directFinishTraceCount,frame))std::fprintf(stderr,
            "RTR_DIRECT_FINISH frame=%llu lighting_frame=%llu recorded=%llu accepted=%llu status=%s reason=%s\n",
            (unsigned long long)frame,(unsigned long long)sequence,(unsigned long long)recorded,(unsigned long long)directRegions.accepted,
            !ok?"revoked":!recorded?"not-recorded":recorded==frame?"accepted":"revoked",
            !ok?why:!recorded?directRegions.invalidation:recorded==frame?"owner-complete":"record-sequence");
    }
    void TraceDirect(const char* route,const char* reason,uint32_t writes=0,unsigned dispatches=0,
            uint64_t groups=0,unsigned indirectDispatches=0,bool bound=false,const rtr::direct::Plan* rects=nullptr){
        if(!rtr::direct::TraceNext(directTraceCount,sequence))return;
        char rectangles[256]="-";
        if(rects&&rects->count){
            size_t pos=0;
            for(unsigned i=0;i<rects->count&&pos<sizeof(rectangles);++i){
                const auto& r=rects->regions[i];
                const int n=std::snprintf(rectangles+pos,sizeof(rectangles)-pos,"%s%u,%u,%u,%u",i?";":"",r.x,r.y,r.right,r.bottom);
                if(n<0)break;
                pos+=size_t(n);
            }
        }
        const auto total=uint64_t((width+7)/8)*((height+7)/8);
        std::fprintf(stderr,"RTR_DIRECT_RECORD frame=%llu grid=%ux%u regional=%u reason=%s dispatches=%u groups=%llu total=%llu writes=%u surface=%u bound=%u generation=%llu route=%s rects=%s indirect_dispatches=%u groups_known=%u surface_status=%s requested_writes=%u revision=%llu region_recorded=%u\n",
            (unsigned long long)sequence,width,height,unsigned(regionalDirect),reason,dispatches,(unsigned long long)groups,(unsigned long long)total,writes,
            unsigned(visibleSurface.available(sequence,width,height)),unsigned(bound),(unsigned long long)visibleSurface.generation(),
            route,rectangles,indirectDispatches,unsigned(!indirectDispatches),surfaceStatus,mask,(unsigned long long)sceneRevision,
            unsigned(directRegions.recorded!=0));
    }
    nvrhi::ComputePipelineHandle sparseDirectional,selectedSparseDirect;
    std::array<nvrhi::ComputePipelineHandle,8> sparseDirectSum,sparseDirectChannel;
    bool sparseDirectUnavailable=false;
    bool UseDirectPipeline(bool maximum) const{
        uint32_t samples;std::memcpy(&samples,&constants.words[43],4);
        return !reconstruction.requested&&!maximum&&(!(mask&2u)||samples==0);
    }
    bool UseReceiverSignalsPipeline() const{
        return !(mask&1u)&&UseDirectPipeline(false)&&!workStatisticsEnabled;
    }
    bool UseDirectionalLightingPipeline(const RtrSparseLighting& sources,uint32_t analyticCount) const{
        // Slot zero in the analytic table is metadata, not a source.
        return !emptyHostChannelGroup&&analyticCount<=1&&sources.records.empty()&&UseDirectPipeline(false)&&
            !workStatisticsEnabled;
    }
    bool RunMainLighting() const{return (mask&LegacySignalMask)||reconstruction.requested||workStatisticsEnabled;}
    std::array<nvrhi::ComputePipelineHandle,16> maxPipelines;
    std::array<nvrhi::ComputePipelineHandle,8> countedMaxPipelines;
    std::array<nvrhi::ComputePipelineHandle,16> channelMaxPipelines;
    std::unordered_map<std::string,InstanceAttributes> instanceAttributes;
    // The lean managed TLAS exposes traversal roles as hardware masks. Keep
    // only exceptions; ordinary instances are not dielectric boundaries.
    static constexpr uint32_t DefaultTraversalRoles=7u, MediumTraversalRole=32u;
    static constexpr uint32_t SecondarySurfaceTraversalRole=8u, SecondarySurfaceAttributeRole=128u;
    static constexpr uint32_t AllTraversalRoles=DefaultTraversalRoles|MediumTraversalRole|SecondarySurfaceTraversalRole;
    // Display-only geometry is addressable for layer-pool recovery but never
    // masks a shadow/secondary ray or duplicates a closed dielectric boundary.
    static constexpr uint32_t DisplayTraversalRole=16u,DisplayAttributeRole=256u;
    static constexpr uint32_t AllAttributeTraversalRoles=DefaultTraversalRoles|MediumTraversalRole|SecondarySurfaceAttributeRole|DisplayAttributeRole;
    std::unordered_map<std::string,uint32_t> traversalRoles;
    std::unordered_set<std::string> traversalMaskChanges;
    size_t mediumTraversalCount=0;
    bool roleMaskTraversal=false;
    std::unordered_map<std::string,std::vector<float>> meshBaselines; // two floats per corner
    std::unordered_map<std::string,std::vector<uint32_t>> meshColors;
    std::function<bool(const std::string&)> geometryTransmits;
    std::function<std::shared_ptr<const rtr::upstream::AuthoredMeshInputs>(const donut::engine::MeshInfo&)> mediumInputs;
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
        const auto invalidate=[&]{apertureField.Invalidate();visibilityHistory.VertexChanged(name);};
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
        if(!surfaceUploadRuns.empty()){++metadataUploads;if(regionalDirect)++regionalMetadataRevision;}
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
        uint32_t w=integer(40,1,16384),h=integer(41,1,16384),outputs=integer(42,1,DirectRefinementMask|ContourMask|RefinementMask|DielectricMask|LegacySignalMask),samples=integer(43,0,8);
        if((outputs&DirectRefinementMask)&&((outputs&5)!=5||samples))throw std::invalid_argument("Direct refinement requires direct gain, normal/distance and zero GI samples");
        if((outputs&ContourMask)&&(!(outputs&1)||(outputs&32)))throw std::invalid_argument("Combined shadow contours require direct gain and replace directional penumbra");
        const bool separateAlbedo=parameters.size()>=99&&integer(98,0,1)!=0;
        if(separateAlbedo&&(!(outputs&2)||(samples&&!(outputs&4))))
            throw std::invalid_argument("Material-independent diffuse requires INDIRECT_DIFFUSE and a receiver guide for bounce samples");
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
        // The display footprint belongs to the sampling lattice, not to the
        // optional refinement atlas. Account for it even with atlas jobs off.
        if(parameters.size()>=98 && parameters[96]>=w && parameters[97]>=h &&
                parameters[96]<=16384 && parameters[97]<=16384){
            prepared.opticalViewport[0]=integer(96,1,16384);
            prepared.opticalViewport[1]=integer(97,1,16384);
        }
        if(outputs&(ContourMask|RefinementMask|DirectRefinementMask)){
            const uint32_t vw=integer(96,0,16384),vh=integer(97,0,16384);
            if(vw>=w&&vh>=h&&vw<=4*w&&vh<=4*h&&(vw>w||vh>h)){
                const uint32_t rays=((vw+w-1)/w)*((vh+h-1)/h);
                const uint32_t atlasTexels=w*h-(w*h+3)/4;
                if(!atlasTexels||atlasTexels<rays)outputs&=~DirectRefinementMask;
                // Bound work independently of the number of discontinuities and the display size.
                const uint32_t jobs=std::min({atlasTexels/rays,vw*vh/(32*rays),16384u});
                if((outputs&RefinementMask)&&jobs)prepared.opticalViewport={vw,vh,jobs,std::min(atlasTexels-jobs*rays,131072u)};
            }else outputs&=~DirectRefinementMask;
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
        retireBindings(directClassifyBindings);retireBindings(directRefineBindings);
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
    void PrepareChannelPenumbra(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,nvrhi::IBindingLayout* bindless){
        if(!sunPenumbra||singleGroupPenumbraPipeline)return;
        nvrhi::ComputePipelineDesc pso;
        pso.bindingLayouts={penumbraLayout,bindless};
        pso.CS=factory.CreateShader("app/ProcessingPasses/RtrSingleGroupPenumbra.hlsl","main",nullptr,nvrhi::ShaderType::Compute);
        if(!pso.CS)throw std::runtime_error("Missing single-group penumbra shader");
        singleGroupPenumbraPipeline=CreateLightingPipeline(device,pso,"sun-penumbra-single-group",0);
        if(!singleGroupPenumbraPipeline)throw std::runtime_error("Could not prepare single-group penumbra");
    }
    void PrewarmDirectChannelMaximum(nvrhi::IDevice* device, donut::engine::ShaderFactory& factory,
            nvrhi::IBindingLayout* bindless,bool authoritative) {
        if (!RtrSparseLighting::ChannelExecutorEnabled()) return;
        // The neutral startup frame has no sources or media. Prepare the selected
        // plan's first-use passes on the warmup owner, before its cache checkpoint.
        PrepareChannelPenumbra(device,factory,bindless);
        if(indirect&&dielectricRadiance&&constants.words[43]==0)
            directionalFlux.Prepare(device,factory,layout,bindless);
        // Warm the single-group variants for scenes with and without analytic lights.
        // Prepare selects larger capacities when the published scene requires them.
        if(SparseDirectEligible(authoritative,false)&&!sparseDirectUnavailable){
            try{
                PrepareSparseDirectPipeline(device,factory,bindless,0,true,false);
                for(unsigned variant:{1u,3u})PrepareSparseDirectPipeline(device,factory,bindless,variant,false,true);
                return;
            }catch(const std::runtime_error& error){DenseVisibilityFallback(error);}
        }
        // Aperture fields belong to VISIBLE_GROUP_MAX, not CHANNEL_MAX.
        // The first eligible frame prepares both field passes and its contour reader.
        for (unsigned variant : {1u, 3u})
            PrepareChannelMaximum(device, factory, bindless, variant, true, 0);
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

    void PrepareSurfaceDirect(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,
            nvrhi::IBindingLayout* bindless,const RtrSparseLighting& sources,unsigned analyticCount){
        const bool directional=UseDirectionalLightingPipeline(sources,analyticCount);
        const bool channel=emptyHostChannelGroup||sources.ChannelExecutor();
        const unsigned group=sources.SingleGroup()?1:sources.PairGroups()?6:sources.SmallGroups()?4:0;
        const unsigned variant=group+((analyticCount>1||(channel&&group==1))?0u:group<4?2u:1u);
        auto& unavailable=unavailableSurfaceVariants[directional?16u:(channel?8u:0u)+variant];
        if(unavailable)return;
        auto& target=directional?surfaceDirectional:(channel?surfaceDirectChannel:surfaceDirectSum)[variant];
        if(target){selectedSurface=target;return;}
        try{
            const std::vector<donut::engine::ShaderMacro> macros{
                {"RTR_LIGHT_GROUP_CAPACITY",group==1?"1":group==6?"2":group==4?"4":"32"},
                {"RTR_ANALYTIC_LIGHTS",variant==group?"1":"0"},{"RTR_WORK_STATISTICS","0"},
                {"RTR_MAX_COMPOSITION",channel?"2":"0"}};
            nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={layout,bindless,visibleSurface.layout(device)};
            pso.CS=factory.CreateShader(directional?"app/ProcessingPasses/RtrNativeSurfaceDirectionalLighting.hlsl"
                :"app/ProcessingPasses/RtrNativeSurfaceDirectLighting.hlsl","main",directional?nullptr:&macros,nvrhi::ShaderType::Compute);
            target=CreateLightingPipeline(device,pso,directional?"surface-directional":channel?"surface-channel":"surface-sum",variant);
            if(!target)throw std::runtime_error("Visible-surface direct pipeline unavailable");
        }catch(const std::runtime_error& error){
            unavailable=true;
            std::fprintf(stderr,"Surface hints unavailable, using the ordinary direct pass: %s\n",error.what());
            return;
        }
        selectedSurface=target;
    }
    struct RegionalPipelines {
        nvrhi::ComputePipelineHandle pipeline[2][17]; // no hint / hint, sum+channel+directional
        bool unavailable[2][17]{};
    };
    std::unique_ptr<RegionalPipelines> regionalPipelines;
    nvrhi::IComputePipeline* RegionalPipeline(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,
            nvrhi::IBindingLayout* bindless,const RtrSparseLighting& sources,unsigned analyticCount,bool hinted){
        if(!regionalPipelines)regionalPipelines=std::make_unique<RegionalPipelines>();
        const bool directional=UseDirectionalLightingPipeline(sources,analyticCount);
        const bool channel=emptyHostChannelGroup||sources.ChannelExecutor();
        const unsigned group=sources.SingleGroup()?1:sources.PairGroups()?6:sources.SmallGroups()?4:0;
        const bool analytic=analyticCount>1||(channel&&group==1);
        const unsigned variant=group+(analytic?0u:group<4?2u:1u);
        const unsigned slot=directional?16u:(channel?8u:0u)+variant;
        auto& cache=*regionalPipelines;
        if(cache.unavailable[hinted][slot])return nullptr;
        auto& p=cache.pipeline[hinted][slot];
        if(p)return p.Get();
        try{
            std::vector<donut::engine::ShaderMacro> macros;
            if(!directional)macros={{"RTR_LIGHT_GROUP_CAPACITY",group==1?"1":group==6?"2":group==4?"4":"32"},
                {"RTR_ANALYTIC_LIGHTS",analytic?"1":"0"},{"RTR_WORK_STATISTICS","0"},{"RTR_MAX_COMPOSITION",channel?"2":"0"}};
            macros.push_back({"RTR_REGIONAL_SURFACE",hinted?"1":"0"});
            nvrhi::ComputePipelineDesc desc;desc.bindingLayouts={layout,bindless};
            if(hinted)desc.bindingLayouts.push_back(visibleSurface.layout(device));
            desc.CS=factory.CreateShader(directional?"app/ProcessingPasses/RtrRegionalDirectionalLighting.hlsl":
                "app/ProcessingPasses/RtrRegionalDirectLighting.hlsl","main",&macros,nvrhi::ShaderType::Compute);
            if(desc.CS)p=CreateLightingPipeline(device,desc,"regional-direct",slot+(hinted?17u:0u));
        }catch(const std::runtime_error&){ /* ordinary PSO remains authoritative */ }
        if(!p)cache.unavailable[hinted][slot]=true;
        return p.Get();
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
            const RtrSparseLighting* sources,uint32_t analyticCount,bool authoritativeVisibility,bool hasGeometry,bool world=false){
        dielectricProbe.Poll();
        internalTiming.Poll();
        directBudgetTrace.DrainReady();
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
            desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(ReliefDepthUav));
            desc.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(13));
            auto preparedLayout=device->createBindingLayout(desc);
            if(!preparedLayout)throw std::runtime_error("Could not prepare native-lighting bindings");
            nvrhi::BufferDesc cb;cb.byteSize=sizeof(Constants);cb.isConstantBuffer=true;cb.debugName="Native lighting parameters";
            cb.initialState=nvrhi::ResourceStates::ConstantBuffer;cb.keepInitialState=true;constantBuffer=device->createBuffer(cb);
            application=Buffer(device,4,0,"Native lighting application data",true);
            lookup=Buffer(device,sizeof(baselineLookup),sizeof(float2),"Native lighting baseline lookup");
            // First 48 bytes remain the public counters. Eight packed half-open
            // rectangles in the tail are used only by the regional coverage PSO.
            nvrhi::BufferDesc counter;counter.byteSize=48+8*8;counter.canHaveRawViews=counter.canHaveUAVs=true;
            counter.debugName="Native lighting work counters";counter.initialState=nvrhi::ResourceStates::UnorderedAccess;counter.keepInitialState=true;work=device->createBuffer(counter);
            auto td=nvrhi::TextureDesc().setWidth(1).setHeight(1).setFormat(nvrhi::Format::RGBA16_FLOAT).setIsUAV(true)
                .setInitialState(nvrhi::ResourceStates::UnorderedAccess).setKeepInitialState(true);
            dummyColor=device->createTexture(td);td.format=nvrhi::Format::RGBA32_UINT;dummyIdentity=device->createTexture(td);
            if(!constantBuffer||!application||!lookup||!work||!dummyColor||!dummyIdentity)
                throw std::runtime_error("Could not allocate native-lighting common resources");
            layout=preparedLayout;
        }
        const auto* integers=reinterpret_cast<const uint32_t*>(constants.words.data());
        if(world){
            width=integers[40];height=integers[41];mask=integers[42];
            retainedSignals=false;
            preparedWorld=true;
            return;
        }
        const bool extentChanged=preparedWorld||width!=integers[40]||height!=integers[41];
        preparedWorld=false;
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
        if(extentChanged||((mask^integers[42])&DirectRefinementMask)){
            nvrhi::TextureHandle next,depth;
            if(integers[42]&DirectRefinementMask){
                auto desc=direct->getDesc();desc.format=nvrhi::Format::RGBA32_FLOAT;
                desc.debugName="Display centre direct gain and receiver distance";next=device->createTexture(desc);
                desc.format=nvrhi::Format::R32_FLOAT;desc.debugName="Direct receiver geometric normal and relief";depth=device->createTexture(desc);
                if(!next||!depth)throw std::runtime_error("Could not allocate relief refinement signals");
            }
            if(directRefinement)Retire(device,{}, {directRefinement,reliefDepth});
            directRefinement=std::move(next);reliefDepth=std::move(depth);
        }
        directPlan={};directJobs=0;
        if(directRefinement){
            const uint32_t w=integers[40],h=integers[41],vw=constants.opticalViewport[0],vh=constants.opticalViewport[1];
            directPlan=rtr::lightingBudget::PlanDirect(w,h,vw,vh);directJobs=directPlan.capacity;
            if(!directRefinementConstants){
                auto desc=constantBuffer->getDesc();desc.debugName="Direct refinement parameters";
                directRefinementConstants=device->createBuffer(desc);
                if(!directRefinementConstants)throw std::runtime_error("Could not allocate direct refinement parameters");
            }
        }
        const uint32_t tiles=(integers[40]*integers[41]+255)/256;
        const uint32_t dielectricWords=4+constants.opticalViewport[2]+constants.opticalViewport[3]+2*tiles;
        // Four dispatch/control words, jobs, then sixteen priority counts per
        // 256-cell tile and one terminal row of counts.
        const uint32_t directWords=directRefinement?rtr::lightingBudget::ControlWords+directJobs
                +rtr::lightingBudget::PriorityBins*(tiles+1):0;
        const uint32_t refinementWords=std::max(dielectricWords,directWords);
        if((dielectricRefinement||directRefinement)&&refinementCapacity<refinementWords){
            nvrhi::BufferDesc desc;desc.byteSize=size_t(refinementWords)*sizeof(uint32_t);
            desc.canHaveUAVs=true;desc.canHaveRawViews=true;
            desc.initialState=nvrhi::ResourceStates::UnorderedAccess;desc.keepInitialState=true;
            desc.debugName="Dielectric refinement job queue";
            auto next=device->createBuffer(desc);
            if(!next)throw std::runtime_error("Could not allocate dielectric refinement jobs");
            if(dielectricRefinementJobs)Retire(device,{dielectricRefinementJobs});
            dielectricRefinementJobs=std::move(next);refinementCapacity=refinementWords;
        }
        if((dielectricRefinement||directRefinement)&&!dielectricRefinementDispatch){
            nvrhi::BufferDesc desc;desc.byteSize=sizeof(nvrhi::DispatchIndirectArguments);
            desc.canHaveUAVs=true;desc.canHaveRawViews=true;desc.isDrawIndirectArgs=true;
            desc.initialState=nvrhi::ResourceStates::IndirectArgument;desc.keepInitialState=true;
            desc.debugName="Dielectric refinement indirect dispatch";
            dielectricRefinementDispatch=device->createBuffer(desc);
            if(!dielectricRefinementDispatch)throw std::runtime_error("Could not allocate dielectric refinement dispatch arguments");
        }
        if(extentChanged||mask!=integers[42]){retainedSignals=false;directRegions.Invalidate(extentChanged?"render-extent":"signal-mask");}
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
        if((dielectricRefinement||directRefinement)&&!dielectricClassifyLayout){
            nvrhi::BindingLayoutDesc classify;classify.visibility=nvrhi::ShaderType::Compute;
            classify.bindings={nvrhi::BindingLayoutItem::ConstantBuffer(0),nvrhi::BindingLayoutItem::Texture_SRV(CoarseDielectricSrv),
                nvrhi::BindingLayoutItem::Texture_SRV(18),
                nvrhi::BindingLayoutItem::Texture_UAV(RefinementUav),nvrhi::BindingLayoutItem::RawBuffer_UAV(RefinementJobsUav),
                nvrhi::BindingLayoutItem::RawBuffer_UAV(RefinementDispatchUav)};
            auto classifyLayout=device->createBindingLayout(classify);
            if(!classifyLayout)throw std::runtime_error("Could not prepare refinement classifier");
            dielectricQuotaPipeline=createOpticalPipeline(classifyLayout,"4","refinement-quota",false,false);
            dielectricAllocationPipeline=createOpticalPipeline(classifyLayout,"5","refinement-allocation",false,false);
            dielectricClassifyLayout=classifyLayout;
        }
        if(dielectricRefinement&&!dielectricClassifyPipeline){
            auto refine=*dielectricLayout->getDesc();
            refine.bindings.erase(std::remove_if(refine.bindings.begin(),refine.bindings.end(),[](const auto& item){
                return (item.slot==DielectricUav||item.slot==20)&&item.type==nvrhi::ResourceType::Texture_UAV;
            }),refine.bindings.end());
            refine.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(RefinementUav));
            refine.bindings.push_back(nvrhi::BindingLayoutItem::RawBuffer_SRV(RefinementJobsSrv));
            auto refineLayout=device->createBindingLayout(refine);
            if(!refineLayout)throw std::runtime_error("Could not prepare dielectric refinement bindings");
            dielectricRefineLayout=refineLayout;
            dielectricClassifyPipeline=createOpticalPipeline(dielectricClassifyLayout,"2","dielectric-classify",false,false);
        }
        // Host-response direct lighting already handles an empty sparse header (count == 0).
        // Keep the same pair of PSOs across warmup, the first emitter and its removal.
        emptyHostChannelGroup=sources&&sources->records.empty()&&analyticCount<=1&&
            (mask&1u)&&constants.words[67]>=2&&UseDirectPipeline(false)&&!workStatisticsEnabled&&
            !SparseVisibilityOpted()&&RtrSparseLighting::ChannelExecutorEnabled();
        singleDirectGroup=emptyHostChannelGroup||(sources&&sources->SingleGroup()&&sources->ChannelExecutor());
        if(directRefinement){
            auto prepare=[&](nvrhi::IBindingLayout* passLayout,const char* pass,const char* name,bool trace){
                nvrhi::ComputePipelineDesc pso;pso.bindingLayouts={passLayout};
                if(trace)pso.bindingLayouts.push_back(bindlessLayout);
                std::vector<donut::engine::ShaderMacro> macros{{"RTR_RELIEF_PASS",pass}};
                pso.CS=factory.CreateShader("app/ProcessingPasses/RtrDirectRefinement.hlsl","main",&macros,nvrhi::ShaderType::Compute);
                auto result=CreateLightingPipeline(device,pso,name);
                if(!result)throw std::runtime_error(std::string("Could not prepare ")+name);
                return result;
            };
            if(!directClassifyPipeline){
                auto classify=*dielectricClassifyLayout->getDesc();
                classify.bindings.push_back(nvrhi::BindingLayoutItem::Texture_SRV(19));
                classify.bindings.push_back(nvrhi::BindingLayoutItem::Texture_SRV(20));
                directClassifyLayout=device->createBindingLayout(classify);
                auto refine=*layout->getDesc();
                refine.bindings.push_back(nvrhi::BindingLayoutItem::Texture_UAV(RefinementUav));
                refine.bindings.push_back(nvrhi::BindingLayoutItem::RawBuffer_SRV(RefinementJobsSrv));
                directRefineLayout=device->createBindingLayout(refine);
                if(!directClassifyLayout||!directRefineLayout)throw std::runtime_error("Could not prepare direct refinement bindings");
                directQuotaPipeline=prepare(directClassifyLayout,"3","direct-quota",false);
                directAllocatePipeline=prepare(directClassifyLayout,"4","direct-allocate",false);
                directClassifyPipeline=prepare(directClassifyLayout,"0","direct-classify",false);
            }
            auto& shade=directRefinePipelines[singleDirectGroup];
            if(!shade)shade=prepare(directRefineLayout,singleDirectGroup?"2":"1","direct-refine",true);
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
        if(sunPenumbra&&!singleDirectGroup&&!penumbraPipeline){
            nvrhi::ComputePipelineDesc pso;
            pso.bindingLayouts={penumbraLayout,bindlessLayout};
            pso.CS=factory.CreateShader("app/ProcessingPasses/RtrSunPenumbra.hlsl","main",nullptr,nvrhi::ShaderType::Compute);
            if(!pso.CS)throw std::runtime_error("Directional shadow penumbra shader unavailable");
            penumbraPipeline=CreateLightingPipeline(device,pso,"sun-penumbra",0);
            if(!penumbraPipeline)throw std::runtime_error("Could not prepare directional shadow penumbra");
        }
        if(sunPenumbra&&singleDirectGroup)
            PrepareChannelPenumbra(device,factory,bindlessLayout);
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
        selectedSurface=nullptr;
        const char* standardFallback=!hasGeometry?"empty-scene":!sources?"missing-source-state":!(mask&1u)?"no-direct-signal":
            !UseDirectPipeline(sources->VisibleMax())?"non-direct-pipeline":workStatisticsEnabled?"work-statistics":
            useApertureField?"aperture-field":opted?"sparse-visibility-opted":internalTiming.lighting?"internal-timing":
            LightingQueueRequested()?"queue-requested":nullptr;
        const bool standardDirect=!standardFallback;
        regionalDirect=rtr::direct::Enabled()&&standardDirect&&authoritativeVisibility&&integers[43]==0;
        regionalFallback=standardFallback?standardFallback:!authoritativeVisibility?"non-authoritative-visibility":
            integers[43]!=0?"indirect-ray-dependencies":!regionalDirect?"regional-opt-out":nullptr;
        if(indirectBase&&(!regionalDirect||!indirect||extentChanged)){
            Retire(device,{}, {indirectBase});indirectBase=nullptr;
        }
        if(!regionalDirect)directRegions.Invalidate(regionalFallback);
        surfaceStatus=standardFallback?standardFallback:visibleSurface.InputStatus(sequence,width,height);
        // One ordered writer owns the draw table; non-authoritative or
        // asynchronous queues use their existing complete traversal instead.
        if(standardDirect&&authoritativeVisibility&&visibleSurface.available(sequence,width,height)){
            PrepareSurfaceDirect(device,factory,bindlessLayout,*sources,analyticCount);
            if(!selectedSurface)surfaceStatus="surface-pipeline-unavailable";
        }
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
        const bool channelMaximum=emptyHostChannelGroup||(sources&&sources->ChannelExecutor());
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
                // SingleGroupLighting is direct CHANNEL_MAX only. Sum (including GI)
                // uses NativeLighting's capacity-one variants just like larger groups.
                pso.CS=factory.CreateShader("app/ProcessingPasses/RtrNativeLighting.hlsl","main",&macros,nvrhi::ShaderType::Compute);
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
            pso.CS=factory.CreateShader(directOnly?directShader:"app/ProcessingPasses/RtrNativeLighting.hlsl","main",&macros,nvrhi::ShaderType::Compute);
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
    std::array<nvrhi::TextureHandle,DielectricSignal+4> Outputs()const{
        return {compactEncoding?compactDirect:direct,compactEncoding?compactIndirect:(reconstruction.requested&&reconstruction.valid?reconstruction.result:indirect),geometry,identity,directionalSpecular,(mask&32)?sunPenumbra:nvrhi::TextureHandle{},dielectricRadiance,dielectricRefinement,(mask&ContourMask)?sunPenumbra:nvrhi::TextureHandle{},directRefinement};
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
        const uint32_t attributes=uint32_t(value.rolesVisibility.x);
        const uint32_t roles=attributes==DisplayAttributeRole?DisplayTraversalRole:(attributes&(DefaultTraversalRoles|MediumTraversalRole))|
            ((attributes&SecondarySurfaceAttributeRole)?SecondarySurfaceTraversalRole:0u);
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
            std::vector<dm::box3> parts;
            if(managed&&mediumInputs){
                const auto& mesh=*instance->GetMesh();
                const auto source=mediumInputs(mesh);
                if(source&&source->canonicalIndices.count==mesh.totalIndices)
                    parts=rtr::optical::DirectionalTriangleBoxes(*source,local,pose,epsilon);
            }
            directionalMedia.Set(name,rtr::optical::TransformDirectionalMediumBounds(local,pose,epsilon),std::move(parts));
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
        // Pose/BVH publications can restage identical dense rows. Those do
        // not invalidate regional evidence; new/moved slots already appear
        // in instanceUploadIndices or in the authored topology generation.
        if(regionalDirect&&(!instanceUploadIndices.empty()||!upload.empty()||materialsChanged||lookupDirty||
            applicationDirty||!applicationDirtyRanges.empty()))++regionalMetadataRevision;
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
            UploadPublications(device,command);dirtyInstances.clear();dirtyVertexAttributes.clear();
            if(changed){++metadataUploads;if(regionalDirect)++regionalMetadataRevision;}return;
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
        if(regionalDirect)++regionalMetadataRevision;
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
        ++opticalRevision;
    }
#if defined(_MSC_VER)
    // Keep this command recorder out of the large SDK host Render function.
    __declspec(noinline)
#endif
    void SetDielectricSky(std::vector<float> sky){
        // Previously submitted bindings keep the old image alive until completion.
        ++opticalRevision;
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
    template<class AnalyticRecords> void Dispatch(nvrhi::IDevice* device,donut::engine::ShaderFactory& factory,nvrhi::IBindingLayout* bindless,
            nvrhi::ICommandList* command,const std::shared_ptr<donut::engine::Scene>& scene,
            const RtrSceneRowChanges& rows,bool managed,nvrhi::rt::IAccelStruct* tlas,RtrSparseLighting& sources,nvrhi::ISampler* sampler,nvrhi::IBuffer* analytic,
            uint32_t lightCount,uint32_t lightRoot,uint32_t treeBase,nvrhi::ITexture* fallbackSky,
            const AnalyticRecords& analyticRecords,const RtrWorldVisibility* worldVisibility=nullptr,
            const RtrWorldShadingTarget* worldTarget=nullptr,const std::function<void()>& recordWorldVisibility={}){
        const bool world=worldVisibility&&worldTarget&&bool(recordWorldVisibility);
        std::optional<RtrWorldFault::Frame> traceFrame;
        if(RtrWorldFault::Level())traceFrame.emplace(sequence,sceneRevision);
        RTR_WORLD_LOG("dispatch","world=%d visibility=%d target=%d callback=%d grid=%ux%u lights=%u root=%u treeBase=%u managed=%d command=%p",
            int(world),int(worldVisibility!=nullptr),int(worldTarget!=nullptr),int(bool(recordWorldVisibility)),
            unsigned(width),unsigned(height),lightCount,lightRoot,treeBase,int(managed),static_cast<void*>(command));
        if((worldVisibility||worldTarget||recordWorldVisibility)&&!world)
            throw std::invalid_argument("Incomplete native world pipeline inputs");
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
            if(regionalDirect)++regionalMetadataRevision;
            attributeWork[3]+=surfaceDirty.size()*sizeof(rtr::upstream::SurfaceMaterialRow);
            surfaceDirty.clear();
        }
        UploadAttributes(device,command,scene,rows);UploadSurfaceRuns(device,command);sources.Upload(device,command,factory);
        // Resolve names after resident instance rows are final, never persist scene GPU slots across frames.
        if((indirect||world)&&directionalFlux.triangles.ResolveVolumes([&](const std::string& name){
            const auto found=instanceSlots.find(name);
            if(found==instanceSlots.end()||!(TraversalRoles(name)&MediumTraversalRole))
                throw std::invalid_argument("Optical triangle emitter medium is not resident in the traced scene: "+name);
            return found->second;
        }))++opticalRevision;
        if(world||(mask&DielectricMask)){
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
        if(!world&&runMain&&sourceHistoryClear){for(auto& texture:sourceHistory)command->clearTextureUInt(texture,nvrhi::AllSubresources,0);sourceHistoryClear=false;}
        const bool seeded=!world&&runMain&&sourceHistoryActive&&!workStatisticsEnabled;
        auto* words=reinterpret_cast<uint32_t*>(constants.words.data());words[72]=uint32_t(applicationData.size());words[73]=uint32_t(publication);words[74]=uint32_t(publication>>32);
        const bool mappedSky=(world||dielectricRadiance)&&dielectricSky;
        words[75]=(workStatisticsEnabled?1:0)|((specialRoleCount||!alphaMeshes.empty())?2:0)|(instanceCandidates?4:0)|(seeded?8:0)|((maskedScalarCandidates||surfaceCandidateCount)?32:0)
            |(geometryGeneration!=lastGeometryGeneration?16:0)|(roleMaskTraversal?64:0)|(mappedSky?DielectricSkyFlag:0)
            |((world||materialIndependentDiffuse)&&words[43]?0x08000000u:0u);
        words[76]=uint32_t(timeNanos);words[77]=uint32_t(uint64_t(timeNanos)>>32);
        if(!scrollingNormals.empty()){
            constexpr int64_t nanosPerSecond=1000000000;
            auto seconds=timeNanos/nanosPerSecond, nanos=timeNanos%nanosPerSecond;
            if(nanos<0){--seconds;nanos+=nanosPerSecond;}
            words[78]=uint32_t(seconds)&65535u;constants.words[79]=float(nanos)*1e-9f;
        }
        words[39]=lightCount;words[51]=lightRoot;words[59]=treeBase;
        const bool worldFlux=world&&(mask&2u)&&mediumTraversalCount;
        const bool runDirectionalFlux=(worldFlux||(indirect&&mediumTraversalCount&&directionalFlux.Prepared()))&&(constants.words[47]>0||constants.words[55]>0);
        if(runDirectionalFlux)SyncDirectionalBounds(scene,rows,managed,constants.words[58]);
        else directionalBoundsSynchronized=false;
        if(sunPenumbra&&!world)SyncContourIndex(device,command,scene,rows,managed&&(mask&ContourMask)&&
            constants.opticalViewport[0]>=width&&constants.opticalViewport[1]>=height&&
            (constants.opticalViewport[0]>width||constants.opticalViewport[1]>height)&&
            (constants.words[47]>0||constants.words[55]>0)&&scene->GetSceneGraph()->GetSkinnedMeshInstances().empty());
        else contourSynchronized=false;
        const bool probeFrame=!world&&dielectricRadiance&&dielectricProbe.Select(sequence,sceneRevision,width,height,constants.words.data(),timeNanos);
        const bool runFiniteFlux=(worldFlux||(indirect&&mediumTraversalCount&&directionalFlux.Prepared()))&&!directionalFlux.triangles.Empty();
        if(!world&&materialIndependentDiffuse&&reconstruction.requested)
            throw std::logic_error("Material-independent diffuse output requires reconstruction NONE");
        // Publication always gets a fresh lease. Only the managed owner's
        // unencoded textures can survive. Their dependency keys are separate.
        const bool retain=!world&&regionalDirect&&runMain&&managed&&roleMaskTraversal&&!seeded
            &&!reconstruction.requested&&!probeFrame&&!selectedSparseDirect&&!workStatisticsEnabled;
        const bool previousEligible=retainedSignals;
        retainedSignals=false;
        if(world){
            constants.opticalViewport[0]=worldVisibility->width;
            constants.opticalViewport[1]=worldVisibility->height;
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
            nvrhi::BindingSetItem::Texture_UAV(0,!world&&direct?direct:dummyColor),nvrhi::BindingSetItem::Texture_UAV(1,!world&&indirect?indirect:dummyColor),
            nvrhi::BindingSetItem::Texture_UAV(2,!world&&geometry?geometry:dummyColor),nvrhi::BindingSetItem::Texture_UAV(3,!world&&identity?identity:dummyIdentity),nvrhi::BindingSetItem::RawBuffer_UAV(4,work),
            nvrhi::BindingSetItem::Texture_UAV(12,!world&&directionalSpecular?directionalSpecular:dummyColor)};
        for(uint32_t i=0;i<8;++i){if(!textureSamplers[i])throw std::runtime_error("Adapter texture sampler is not configured");bindings.bindings.push_back(nvrhi::BindingSetItem::Sampler(i+1,textureSamplers[i]));}
        bindings.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(ReliefDepthUav,!world&&reliefDepth?reliefDepth:dummyColor));
        if(world){
            cpuPhase.reset();
            const auto visibilityTime=RtrGpuProfile::Begin(command,"WorldVisibility",-1);
            RTR_WORLD_LOG("visibility.parent","edge=begin gpuSession=%llu event=%llu queue=%d slot=%u",
                RtrWorldFault::U64(visibilityTime.session),RtrWorldFault::U64(visibilityTime.serial),visibilityTime.queue,visibilityTime.slot);
            recordWorldVisibility();
            RtrGpuProfile::End(command,visibilityTime);
            RTR_WORLD_LOG("visibility.parent","edge=recorded event=%llu visibilitySeq=%llu visibilityRev=%llu",
                RtrWorldFault::U64(visibilityTime.serial),RtrWorldFault::U64(worldVisibility->sequence),RtrWorldFault::U64(worldVisibility->revision));
            if(worldVisibility->sequence!=sequence||worldVisibility->revision!=sceneRevision)
                throw std::invalid_argument("Native world visibility does not belong to current scene revision");
            bindings.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(13,dummyColor));
            std::function<void(nvrhi::IBindingLayout*,nvrhi::IBindingSet*,nvrhi::ITexture*,nvrhi::IBuffer*,bool)> flux;
            if(runDirectionalFlux||runFiniteFlux)flux=[&](nvrhi::IBindingLayout* inputLayout,nvrhi::IBindingSet* input,nvrhi::ITexture* output,nvrhi::IBuffer* audit,bool omitDirectional){
                if(audit){
                    if(auditFirstFlux==~uint64_t(0))auditFirstFlux=sequence;
                    const auto rows=directionalMedia.Rows();
                    const bool snapshot=(sequence-auditFirstFlux)%32==0;
                    std::fprintf(stderr,"WORLD_MEDIUM seq=%llu rev=%llu media=%llu rows=%zu roles=%zu complete=%u directional=%u finite=%u snapshot=%u\n",
                        (unsigned long long)sequence,(unsigned long long)sceneRevision,(unsigned long long)directionalMedia.Revision(),
                        rows.size(),mediumTraversalCount,unsigned(directionalBoundsSynchronized&&rows.size()==mediumTraversalCount),
                        unsigned(runDirectionalFlux),unsigned(runFiniteFlux),unsigned(snapshot));
                    if(snapshot)for(const auto& row:rows){
                        const auto slot=instanceSlots.find(*row.name);
                        const auto a=row.bounds.m_mins,b=row.bounds.m_maxs;
                        std::fprintf(stderr,"WORLD_MEDIUM_ROW seq=%llu slot=%u lo=%.9g,%.9g,%.9g hi=%.9g,%.9g,%.9g parts=%zu\n",
                            (unsigned long long)sequence,slot==instanceSlots.end()?0xffffffffu:slot->second,a.x,a.y,a.z,b.x,b.y,b.z,row.parts.size());
                    }
                }
                directionalFlux.PrepareWorld(device,factory,layout,bindless,inputLayout,audit!=nullptr);
                auto fluxBindings=bindings;
                if(audit)for(auto& item:fluxBindings.bindings)if(item.slot==4&&item.type==nvrhi::ResourceType::RawBuffer_UAV)
                    item=nvrhi::BindingSetItem::RawBuffer_UAV(4,audit);
                for(auto& item:fluxBindings.bindings)if(item.slot==1&&item.type==nvrhi::ResourceType::Texture_UAV){
                    item=nvrhi::BindingSetItem::Texture_UAV(1,output);break;
                }
                const bool guide=runDirectionalFlux&&!omitDirectional&&directionalFlux.Dispatch(device,command,scene->GetDescriptorTable(),
                    fluxBindings,constants.words.data(),&directionalMedia,width,height,true,nullptr,false,
                    worldVisibility->width,worldVisibility->height,0,input,audit!=nullptr,
                    directionalBoundsSynchronized&&directionalMedia.Rows().size()==mediumTraversalCount);
                if(runFiniteFlux)directionalFlux.Dispatch(device,command,scene->GetDescriptorTable(),fluxBindings,
                    constants.words.data(),nullptr,width,height,true,output,guide,worldVisibility->width,worldVisibility->height,0,input,audit!=nullptr);
            };
            worldShading.Record(device,factory,command,layout,dispatchBindings.Get(device,bindings,layout),bindless,
                scene->GetDescriptorTable(),*worldVisibility,*worldTarget,width,height,sequence,
                mappedSky?dielectricSky.Get():fallbackSky,flux,bindings,compactResponseEncoding&&!(mask&2u),
                lightCount<=1&&sources.SingleGroup()&&(sources.records.empty()||sources.ChannelExecutor()),
                (words[42]&DielectricMask)!=0);
            ++executedFrames;
            return;
        }
        nvrhi::BindingSetDesc penumbraBindings;
        if(sunPenumbra){
            penumbraBindings=bindings;
            penumbraBindings.bindings.push_back(nvrhi::BindingSetItem::Texture_SRV(14,sunEvidence));
            penumbraBindings.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(14,sunPenumbra));
            penumbraBindings.bindings.push_back(nvrhi::BindingSetItem::StructuredBuffer_SRV(15,contourNodes));
        }
        bindings.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(13,sunEvidence?sunEvidence:dummyColor));
        nvrhi::IBindingSet *directClassify=nullptr,*directShade=nullptr;
        if(directRefinement){
            auto parameters=constants;parameters.opticalViewport[2]=directJobs;parameters.opticalViewport[3]=directPlan.optionalJobs;
            command->writeBuffer(directRefinementConstants,&parameters,sizeof(parameters));
            nvrhi::BindingSetDesc classify;
            classify.bindings={nvrhi::BindingSetItem::ConstantBuffer(0,directRefinementConstants),
                nvrhi::BindingSetItem::Texture_SRV(CoarseDielectricSrv,direct),nvrhi::BindingSetItem::Texture_SRV(18,reliefDepth),
                nvrhi::BindingSetItem::Texture_SRV(19,geometry),
                nvrhi::BindingSetItem::Texture_SRV(20,(mask&ContourMask)?sunPenumbra:dummyColor),
                nvrhi::BindingSetItem::Texture_UAV(RefinementUav,directRefinement),
                nvrhi::BindingSetItem::RawBuffer_UAV(RefinementJobsUav,dielectricRefinementJobs),
                nvrhi::BindingSetItem::RawBuffer_UAV(RefinementDispatchUav,dielectricRefinementDispatch)};
            directClassify=directClassifyBindings.Get(device,classify,directClassifyLayout);
            auto shade=bindings;
            shade.bindings.push_back(nvrhi::BindingSetItem::Texture_UAV(RefinementUav,directRefinement));
            shade.bindings.push_back(nvrhi::BindingSetItem::RawBuffer_SRV(RefinementJobsSrv,dielectricRefinementJobs));
            directShade=directRefineBindings.Get(device,shade,directRefineLayout);
        }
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
            retainedSignals=retain&&directRegions.recorded!=0;
            lastGeometryGeneration=geometryGeneration;
        };
        if(!runMain){
            cpuPhase.reset();
            dispatchDielectric();TraceDirect("no-direct","optical-only");rememberSignals();++executedFrames;return;
        }
        if(reconstruction.requested)reconstruction.Bind(command,bindings,constants.words.data(),sequence);
        auto binding=dispatchBindings.Get(device,bindings,reconstruction.requested?reconstruction.layout:layout);
        cpuPhase.reset();
        cpuPhase.emplace(RtrDiagnostics::LightingMainRecord,1,0,2);
        if(workStatisticsEnabled)command->clearBufferUInt(work,0);
        nvrhi::ComputeState state;state.pipeline=pipeline;state.bindings={binding,scene->GetDescriptorTable()};
        // The direct evaluator writes gain, receiver planes, specular, sun
        // evidence and relief eligibility together. Downstream passes always
        // read that coherent set. Flux can replace/add to the indirect plane,
        // so never reuse its output as the next pass's initial accumulator.
        rtr::direct::Plan update;
        const bool flux=runFiniteFlux||runDirectionalFlux;
        if(regionalDirect&&flux&&!indirectBase){
            auto desc=indirect->getDesc();desc.debugName="Uncomposited direct-pass indirect opacity";
            indirectBase=device->createTexture(desc);
            directRegions.Invalidate(indirectBase?"indirect-base-allocated":"indirect-base-allocation-failed");
        }
        if(regionalDirect&&(!flux||indirectBase)&&!probeFrame&&managed&&roleMaskTraversal){
            const uint32_t policy=(sources.ChannelExecutor()||emptyHostChannelGroup?1u:0u)
                |(UseDirectionalLightingPipeline(sources,lightCount)?2u:0u)|(selectedSurface?4u:0u)
                |(materialIndependentDiffuse?8u:0u)|(compactEncoding?16u:0u)|(compactResponseEncoding?32u:0u)
                |(flux?64u:0u)|(sources.SingleGroup()?128u:sources.PairGroups()?256u:sources.SmallGroups()?512u:0u);
            auto blockerLights=[&](const rtr::direct::Box& blocker,const auto& include){
                // Only on a bounded blocker edit. Unfiltered center and
                // near-field aperture ray segments fit inside the finite support
                // AABB (including the endpoint envelope), with ray-origin bias.
                constexpr size_t maxBlockerLights=16;
                if(sources.records.size()+lightCount>maxBlockerLights+1)return false;
                const double bias=std::max(.003,double(constants.words[58])*2);
                for(const auto& light:sources.records){
                    if(light.identity[0]==0)continue;
                    const auto support=rtr::direct::FiniteSupport(light);
                    const auto flags=uint32_t(light.identity[3]);
                    const double extra=(flags&16u)?double(light.cone[0])+.005:0.;
                    auto path=rtr::direct::Expand(support,extra+bias);
                    if(!path.Valid() || (rtr::direct::Overlaps(path,blocker)&&!include(support)))return false;
                }
                for(size_t i=1;i<analyticRecords.size();++i){
                    const auto& light=analyticRecords[i];
                    if(light.coneShadow.z==0)continue;
                    if(light.positionType.w==0)return false;
                    const auto support=rtr::direct::AnalyticSupport(light);
                    const auto path=rtr::direct::Expand(support,bias);
                    if(!path.Valid() || (rtr::direct::Overlaps(path,blocker)&&!include(support)))return false;
                }
                return true;
            };
            auto key=rtr::direct::Regions<Constants>::Key{constants,geometryGeneration,apertureMaterialRevision,regionalMetadataRevision,
                analyticGeneration,sources.work[1],selectedSurface?visibleSurface.generation():0,policy};
            key.rasterGeneration=selectedSurface?visibleSurface.OwnerRevision():0;
            key.settingsGeneration=(uint64_t(directJobs)<<32)|uint32_t(directPlan.optionalJobs);
            update=directRegions.Begin(sequence,key,width,height,mask,sources.directChanges,
                unsigned(sources.records.size()),lightCount,!scrollingNormals.empty(),blockerLights);
        }else{
            const auto* why=regionalFallback?regionalFallback:flux&&!indirectBase?"indirect-base-allocation-failed":
                probeFrame?"dielectric-probe":!managed?"unmanaged-scene":"no-role-mask-traversal";
            directRegions.Invalidate(why);update=rtr::direct::Plan::Full(why);
        }
        const bool refreshCoverage=!update.full&&constants.words[71]>=2;
        bool keepEdges=false,keepOptics=false;
        if(retain&&directRegions.recorded){
            static const bool enabled=[] {const char* v=std::getenv("RTR_RTXPT_DISABLE_SIGNAL_REUSE");return !v||std::strcmp(v,"1")!=0;}();
            const bool eligible=enabled&&previousEligible;
            const bool animated=!scrollingNormals.empty();
            const uint32_t variant=unsigned(runDirectionalFlux)|(unsigned(runFiniteFlux)<<1)|
                (unsigned(singleOpticalChannelGroup)<<2)|(unsigned(materialIndependentDiffuse)<<3);
            keepOptics=opticalProof.Begin(update,constants,opticalRevision,directionalMedia.Revision(),variant,animated,eligible);
            auto edge=constants;
            // Screen contours and gain refinement do not consume dielectric
            // exterior radiance, camera volume rows or the optical sky map.
            edge.cameraSlots={};edge.exteriorMedium={};edge.words[90]=edge.words[91]=edge.words[95]=0;
            edge.opticalViewport[2]=directJobs;edge.opticalViewport[3]=directPlan.optionalJobs;
            keepEdges=edgeProof.Begin(update,edge,contourUploadRevision,0,
                unsigned(singleDirectGroup)|(unsigned(contourIndexActive)<<1),animated,eligible);
            if(keepEdges&&keepOptics&&!refreshCoverage){
                cpuPhase.reset();TraceDirect("retained-signals","unchanged");rememberSignals();
                RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingEncodeRecord,1,0,2);
                EncodeOutputs(device,command);++executedFrames;return;
            }
        }
        const auto totalGroups=uint64_t((width+7)/8)*((height+7)/8);
        const char* directRoute="retained-regional";
        unsigned dispatches=0,indirectDispatches=0;
        uint64_t groups=0;
        uint32_t directWrites=0;
        bool surfaceBound=false;
        const rtr::direct::Plan* directRects=nullptr;
        // Writes describe the direct-stage UAV mask, not later flux/optical/encode work.
        auto recordDense=[&](const char* route,uint32_t writes){
            directRoute=route;dispatches=1;groups=totalGroups;directWrites=writes;
        };
        // Variant and binding are part of candidate admission. Resolve them before restoring
        // any retained UAV, so a failure executes only the dense core once.
        auto bindDirectSurface=[&](const RtrGpuProfile::Token& parent){
            if(selectedSurface){
                RtrGpuProfile::Stage timing(command,parent,"DirectSurfaceBinding");
                if(auto* surface=visibleSurface.binding(device,command)){
                    const auto& live=scene->GetSceneGraph()->GetMeshInstances();
                    const bool traceOwners=directBudgetTrace.Enabled(sequence);
                    if(traceOwners)command->clearBufferUInt(work,0);
                    visibleSurface.BindOwners(command,traceOwners,[&](uint64_t id,auto& row){
                        auto name="i"+std::to_string(id);
                        auto slot=instanceSlots.find(name);
                        if(slot==instanceSlots.end()||slot->second>=live.size())return;
                        const auto& instance=live[slot->second];
                        if(!instance||instance->GetNode()->GetName()!=name||instance->GetInstanceIndex()!=slot->second)return;
                        const auto& mesh=instance->GetMesh();
                        if(!mesh||mesh->geometries.size()!=1||!mesh->geometries.front())return;
                        const auto a=instanceAttributes.find(name);
                        if(a==instanceAttributes.end()||a->second.surfaceVisibility.w!=1||
                                !(uint32_t(a->second.rolesVisibility.x)&1u)||a->second.rolesVisibility.y!=1)return;
                        row={slot->second,uint32_t(mesh->geometries.front()->numIndices/3)};
                    });
                    state.pipeline=selectedSurface;state.bindings.push_back(surface);surfaceBound=true;
                    surfaceStatus=visibleSurface.BindingStatus();
                }else{
                    // Do not combine a failed import with retained partial data.
                    surfaceStatus=visibleSurface.BindingStatus();
                    directRegions.Invalidate("surface-binding");update=rtr::direct::Plan::Full("surface-binding");
                }
            }
        };
        auto dispatchDirect=[&](const RtrGpuProfile::Token& parent){
            const bool plannedDense=update.full;
            nvrhi::IComputePipeline* localPipeline=nullptr;
            if(!update.full&&(update.count||refreshCoverage)){
                localPipeline=RegionalPipeline(device,factory,bindless,sources,lightCount,selectedSurface!=nullptr);
                if(!localPipeline)update=rtr::direct::Plan::Full("regional-pipeline-unavailable");
            }
            if(update.full||update.count||refreshCoverage)bindDirectSurface(parent);
            if(update.full){keepEdges=false;keepOptics=false;}
            if(!update.full&&flux&&!keepOptics){
                RtrGpuProfile::Stage timing(command,parent,"DirectRestoreIndirectBase");
                command->copyTexture(indirect,nvrhi::TextureSlice(),indirectBase,nvrhi::TextureSlice());
            }
            if(!update.full&&!update.count&&!refreshCoverage)return;
            if(update.full){
                RtrGpuProfile::Stage timing(command,parent,surfaceBound?"DirectSurfaceFull":
                    state.pipeline==directionalLightingPipeline?"DirectDirectionalFull":reconstruction.requested?"DirectReconstructionFull":"DirectRayFull");
                if(!plannedDense&&reliefDepth)command->clearTextureFloat(reliefDepth,nvrhi::AllSubresources,nvrhi::Color(-1.f));
                command->setComputeState(state);command->dispatch((width+7)/8,(height+7)/8);
                recordDense(surfaceBound?"surface-full":state.pipeline==directionalLightingPipeline?"directional-full":
                    reconstruction.requested?"reconstruction-full":"ray-full",mask&DirectDispatchMask);return;}
            // Patch a local CB only. NVRHI orders each copy before its dispatch;
            // the last restore also preserves the dielectric sky's true RGB.
            auto local=constants;
            state.pipeline=localPipeline;
            for(unsigned i=0;i<update.count;++i){
                const auto rect=update.regions[i];
                RtrGpuProfile::Stage timing(command,parent,surfaceBound?"DirectSurfaceRegion":"DirectRayRegion",i);
                std::memcpy(&local.words[90],&rect.writes,4);
                const uint32_t offset=(rect.x*8)|((rect.y*8)<<16);
                std::memcpy(&local.words[91],&offset,4);
                command->writeBuffer(constantBuffer,&local,sizeof(local));
                // A second rectangle reuses the same descriptor table, so the
                // backend need not walk its resource list a second time.
                command->setBufferState(constantBuffer,nvrhi::ResourceStates::ConstantBuffer);
                command->commitBarriers();
                command->setComputeState(state);
                command->dispatch(rect.right-rect.x,rect.bottom-rect.y);
                groups+=uint64_t(rect.right-rect.x)*(rect.bottom-rect.y);
            }
            directRoute=surfaceBound?"surface-regions":"ray-regions";
            dispatches=update.count;directWrites=update.writes&DirectDispatchMask;directRects=&update;
            if(refreshCoverage){
                RtrGpuProfile::Stage timing(command,parent,surfaceBound?"DirectSurfaceCurrentOnly":"DirectRayCurrentOnly");
                std::array<uint32_t,16> skip{};
                for(unsigned i=0;i<update.count;i++){
                    const auto& r=update.regions[i];
                    skip[2*i]=r.x|(r.y<<16);skip[2*i+1]=r.right|(r.bottom<<16);
                }
                if(update.count)command->writeBuffer(work,skip.data(),update.count*8,48);
                // Recompute the current-only direct response, not a second
                // primary plane or the additive indirect/flux accumulator.
                const uint32_t refresh=mask&(1u|16u|32u|256u);
                const uint32_t control=0x80000000u|(update.count<<16)|refresh;
                std::memcpy(&local.words[90],&control,4);local.words[91]=0;
                command->writeBuffer(constantBuffer,&local,sizeof(local));
                command->setBufferState(constantBuffer,nvrhi::ResourceStates::ConstantBuffer);
                command->setBufferState(work,nvrhi::ResourceStates::UnorderedAccess);
                command->setTextureState(direct,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
                command->commitBarriers();command->setComputeState(state);
                command->dispatch((width+7)/8,(height+7)/8);
                ++dispatches;groups+=totalGroups;directWrites|=refresh;
                directRoute=surfaceBound?"surface-regions+current":"ray-regions+current";
            }
            command->writeBuffer(constantBuffer,&constants,sizeof(constants));
            command->setBufferState(constantBuffer,nvrhi::ResourceStates::ConstantBuffer);
            command->commitBarriers();
        };
        bool timedFrame=false;
        const char* dispatchName="NativeLightingDispatch";
        if(selectedSparseDirect){
            auto& h=visibilityHistory;const auto cb=h.Record(constants.words.data(),words[75],sequence);
            command->writeBuffer(h.constants,&cb,sizeof(cb));
            state.pipeline=selectedSparseDirect;state.bindings.push_back(h.bindings[h.readIndex].value);
            dispatchName=cb.historyAvailable?"SparseDirectHistoryReadable":"SparseDirectHistoryCold";
        }
        const auto dispatchScope=RtrGpuProfile::Begin(command,dispatchName,-1,0,selectedSparseDirect?visibilityHistory.generation:0);
        if(reliefDepth&&update.full){
            RtrGpuProfile::Stage timing(command,dispatchScope,"DirectClearRelief");
            command->clearTextureFloat(reliefDepth,nvrhi::AllSubresources,nvrhi::Color(-1.f));
        }
        if(selectedSparseDirect){
            RtrGpuProfile::Stage timing(command,dispatchScope,"DirectSparseHistory");
            command->setComputeState(state);command->dispatch((width+7)/8,(height+7)/8);
            recordDense("sparse-history",mask&DirectDispatchMask);
        }else if(UseReceiverSignalsPipeline()){
            RtrGpuProfile::Stage timing(command,dispatchScope,"DirectReceiverSignals");
            state.pipeline=receiverSignalsPipeline;command->setComputeState(state);command->dispatch((width+7)/8,(height+7)/8);
            recordDense("receiver-signals",mask&14u);
        }else if(UseDirectionalLightingPipeline(sources,lightCount)){
            state.pipeline=directionalLightingPipeline;dispatchDirect(dispatchScope);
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
            if(emptyHostChannelGroup||sources.ChannelExecutor()){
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
                    state.bindings[0]=timedLightingBindings.Get(device,internalTiming.Bindings(bindings),internalTiming.lightingLayout);
                }
            }
            if(queued){
                RecordLightingQueue(device,command,scene->GetDescriptorTable(),bindings,timedFrame,int(dispatchScope.serial));
                directRoute="lighting-queue";dispatches=2+LightingBins;indirectDispatches=LightingBins;
                groups=uint64_t((width+21)/22)*((height+21)/22)+1;directWrites=mask&DirectDispatchMask;
            }else if(useApertureField){
                RtrGpuProfile::Stage timing(command,dispatchScope,"DirectApertureField");
                apertureField.Record(command,state,width,height,constants.words.data(),{0,apertureMaterialRevision,sources.work[1],0,publication,
                    (uint64_t(words[58])<<32)|words[71],uint64_t(words[75]&~16u),inputGeneration});
                directRoute="aperture-field";dispatches=2;
                groups=totalGroups+uint64_t(RtrApertureField::Cells(width))*RtrApertureField::Cells(height);directWrites=mask&DirectDispatchMask;
            }
            else dispatchDirect(dispatchScope);}
         RtrGpuProfile::End(command,dispatchScope);
        TraceDirect(directRoute,update.reason,directWrites,dispatches,groups,indirectDispatches,surfaceBound,directRects);
         cpuPhase.reset();
        if(flux&&directRegions.recorded&&(update.full||(update.writes&2u)))
            command->copyTexture(indirectBase,nvrhi::TextureSlice(),indirect,nvrhi::TextureSlice());
        bool finestFluxGuideReady=false;
        const bool auditFlux=runDirectionalFlux&&!keepOptics&&!workStatisticsEnabled&&!internalTiming.lighting&&
            directBudgetTrace.Enabled(sequence)&&directBudgetTrace.FluxWork();
        if(runDirectionalFlux&&!keepOptics){
            RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingDirectionalFluxRecord,1,0,2);
            // Never infer misses from raster hints, partial writes or a previous frame.
            static const bool missTrial=[] {const char* v=std::getenv("RTR_RTXPT_FLUX_MISS");return v&&std::strcmp(v,"1")==0;}();
            const bool missProof=missTrial&&identity&&(directWrites&8u)&&!surfaceBound&&update.full&&!seeded&&
                    !selectedSparseDirect&&!reconstruction.requested&&!internalTiming.lighting&&!workStatisticsEnabled&&
                    UseDirectPipeline(sources.VisibleMax())&&std::strcmp(directRoute,"ray-full")==0;
            if(missProof)command->setTextureState(identity,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
            if(auditFlux&&!surfaceBound)command->clearBufferUInt(work,0);
            if(auditFlux)command->setBufferState(work,nvrhi::ResourceStates::UnorderedAccess);
            finestFluxGuideReady=directionalFlux.Dispatch(device,command,scene->GetDescriptorTable(),fluxBindings,constants.words.data(),&directionalMedia,width,height,
                materialIndependentDiffuse,nullptr,false,constants.opticalViewport[0],constants.opticalViewport[1],
                uint32_t(auditFlux)|(uint32_t(missProof)<<1));
        }
        if(sunPenumbra&&!keepEdges){
            RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingPenumbraRecord,1,0,2);
            const auto scope=RtrGpuProfile::Begin(command,"DirectionalEdgePenumbra",-1);
            if(grassOwners&&grassShade&&sources.SingleGroup()&&sources.ChannelExecutor()&&!useApertureField&&(!timedFrame||timedGrassShade)){
                const auto classifyTime=RtrGpuProfile::Begin(command,"DirectionalEdgeQueueClassify",int(scope.serial));
                command->clearBufferUInt(grassCount,0);
                auto classify=penumbraBindings;
                classify.bindings.push_back(nvrhi::BindingSetItem::StructuredBuffer_UAV(21,grassOwners));
                classify.bindings.push_back(nvrhi::BindingSetItem::RawBuffer_UAV(22,grassCount));
                nvrhi::ComputeState stage;stage.pipeline=grassClassify;
                stage.bindings={grassClassifyBindings.Get(device,classify,grassClassifyLayout),scene->GetDescriptorTable()};
                command->setComputeState(stage);command->dispatch((width+7)/8,(height+7)/8);
                RtrGpuProfile::End(command,classifyTime);
                const auto argsTime=RtrGpuProfile::Begin(command,"DirectionalEdgeQueueArgs",int(scope.serial));
                nvrhi::BindingSetDesc args;args.bindings={nvrhi::BindingSetItem::RawBuffer_SRV(22,grassCount),nvrhi::BindingSetItem::RawBuffer_UAV(23,grassDispatch)};
                stage.pipeline=grassArgsPipeline;stage.bindings={grassArgsBindings.Get(device,args,grassArgsLayout)};
                command->setComputeState(stage);command->dispatch(1,1,1);
                RtrGpuProfile::End(command,argsTime);
                const auto shadeTime=RtrGpuProfile::Begin(command,"DirectionalEdgeQueueShade",int(scope.serial));
                auto shade=penumbraBindings;
                shade.bindings.push_back(nvrhi::BindingSetItem::StructuredBuffer_SRV(21,grassOwners));
                shade.bindings.push_back(nvrhi::BindingSetItem::RawBuffer_SRV(22,grassCount));
                stage.pipeline=timedFrame?timedGrassShade:grassShade;
                  stage.bindings={timedFrame?timedGrassShadeBindings.Get(device,internalTiming.Bindings(shade),timedGrassShadeLayout)
                    :grassShadeBindings.Get(device,shade,grassShadeLayout),scene->GetDescriptorTable()};
                stage.indirectParams=grassDispatch;
                command->setComputeState(stage);command->dispatchIndirect(0);
                RtrGpuProfile::End(command,shadeTime);
            }else{
            auto edgeBindings=penumbraDispatchBindings.Get(device,penumbraBindings,penumbraLayout);
            nvrhi::ComputeState edge;
            edge.pipeline=singleDirectGroup
                ?singleGroupPenumbraPipeline:penumbraPipeline;
            edge.bindings={edgeBindings,scene->GetDescriptorTable()};
            if(timedFrame){
                edge.pipeline=internalTiming.edge;
                  edge.bindings[0]=timedEdgeBindings.Get(device,internalTiming.Bindings(penumbraBindings),internalTiming.edgeLayout);
            }
            if(useApertureField&&apertureField.pending){
                edge.pipeline=apertureContourPipeline;
                edge.bindings.push_back(apertureField.contourBindings[apertureField.read].value);
            }
            command->setComputeState(edge);command->dispatch((width+7)/8,(height+7)/8);
            }
            RtrGpuProfile::End(command,scope);
              if(timedFrame)internalTiming.End(command);
        }
        if(directShade&&!keepEdges){
            const auto scope=RtrGpuProfile::Begin(command,"DirectGainRefinement",-1);
            const uint32_t headers=(width*height+3)/4;
            const uint32_t x=std::min((headers+63)/64,1024u),y=(headers+65535)/65536;
            nvrhi::ComputeState stage;stage.bindings={directClassify};stage.pipeline=directClassifyPipeline;
            {
                RtrGpuProfile::Stage timing(command,scope,"DirectGainClassify");
                command->setComputeState(stage);command->dispatch(x,y,1);
            }{
                RtrGpuProfile::Stage timing(command,scope,"DirectGainQuota");
                command->setBufferState(dielectricRefinementJobs,nvrhi::ResourceStates::UnorderedAccess);
                stage.pipeline=directQuotaPipeline;command->setComputeState(stage);command->dispatch(1,1,1);
            }{
                RtrGpuProfile::Stage timing(command,scope,"DirectGainAllocate");
                command->setBufferState(dielectricRefinementJobs,nvrhi::ResourceStates::UnorderedAccess);
                command->setTextureState(directRefinement,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
                stage.pipeline=directAllocatePipeline;command->setComputeState(stage);command->dispatch(x,y,1);
            }{
                RtrGpuProfile::Stage timing(command,scope,"DirectGainShadeIndirect");
                command->setTextureState(directRefinement,nvrhi::AllSubresources,nvrhi::ResourceStates::UnorderedAccess);
                stage.pipeline=directRefinePipelines[singleDirectGroup];stage.bindings={directShade,scene->GetDescriptorTable()};
                stage.indirectParams=dielectricRefinementDispatch;command->setComputeState(stage);command->dispatchIndirect(0);
            }
            RtrGpuProfile::End(command,scope);
        }
        if(directBudgetTrace.Enabled(sequence)&&(surfaceBound||(directShade&&!keepEdges)||(auditFlux&&finestFluxGuideReady)))
            directBudgetTrace.Capture(device,command,directShade&&!keepEdges?dielectricRefinementJobs.Get():nullptr,
                    sequence,width*height,((width*height+3)/4+63)/64,directPlan,work.Get(),surfaceBound,auditFlux&&finestFluxGuideReady);
        if(dielectricBinding&&!keepOptics)dispatchDielectric();
        if(seeded)sourceHistoryRead=1-sourceHistoryRead;
        if(reconstruction.requested){
            RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingReconstructionRecord,1,0,2);
            reconstruction.Evaluate(device,command,indirect,constants.words.data(),sequence);
        }
        if(runFiniteFlux&&!keepOptics){
            RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingFiniteFluxRecord,1,0,2);
            directionalFlux.Dispatch(device,command,scene->GetDescriptorTable(),fluxBindings,constants.words.data(),
                nullptr,width,height,materialIndependentDiffuse,reconstruction.requested?reconstruction.result.Get():indirect.Get(),finestFluxGuideReady);
        }
        rememberSignals();
        RtrDiagnostics::Scope cpu(RtrDiagnostics::LightingEncodeRecord,1,0,2);
        EncodeOutputs(device,command);++executedFrames;
    }
};
