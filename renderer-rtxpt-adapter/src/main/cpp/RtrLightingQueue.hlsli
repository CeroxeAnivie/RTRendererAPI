// Every pixel keeps its primary hit. The optional queue shades unresolved local
// light in compact bins instead of stalling the entire spatial group on a miss.
static const uint RtrLightQueueBins=4;
static const uint RtrLightQueueWidth=1024;
static const uint RtrLightQueueLanes=32;
#ifdef RTR_LIGHT_QUEUE_ARGS
ByteAddressBuffer t_LightQueueCounts : register(t22);
RWByteAddressBuffer u_LightQueueArgs : register(u23);
[numthreads(RtrLightQueueBins,1,1)]
void main(uint bin:SV_GroupIndex){
    uint groups=(t_LightQueueCounts.Load(bin*4)+RtrLightQueueLanes-1)/RtrLightQueueLanes;
    u_LightQueueArgs.Store3(bin*12,uint3(min(RtrLightQueueWidth,groups),(groups+RtrLightQueueWidth-1)/RtrLightQueueWidth,1));
}
#else
#define RTR_DIRECT_ONLY 1
#define RTR_NATIVE_LIGHTING_LIBRARY
#define RTR_LIGHT_GROUP_CAPACITY 1
#define RTR_ANALYTIC_LIGHTS 1
#define RTR_WORK_STATISTICS 0
#define RTR_MAX_COMPOSITION 2
#define RTR_EXACT_SOLID_SHADOW 1
#define RTR_SHARED_SHADOW_TRAVERSAL 1
#define RTR_ADAPTIVE_VISIBILITY 1
#define RTR_ORDERED_CHANNEL_LIGHTS 1
#define RTR_SHADOW_RECTANGLE 1
#ifdef RTR_LIGHT_QUEUE_CLASSIFY
#define RTR_RECEIVER_LATTICE 1
#endif
#include "RtrNativeLighting.hlsl"
uint RtrLightQueueBin(RtrReceiver r){
    // Do not mix diagonal cutouts with opaque/support-tracking lanes. Separate
    // top faces from side faces so source hemisphere rejection is more coherent.
    return (r.coverageTraits&RtrCoverageTexturedMask)!=0?0:r.normal.y>.5?1:r.normal.y<-.5?2:3;
}
#ifdef RTR_LIGHT_QUEUE_CLASSIFY
RWStructuredBuffer<RtrReceiver> u_LightReceivers : register(u21);
RWStructuredBuffer<uint> u_LightPixels : register(u23);
RWByteAddressBuffer u_LightQueueCounts : register(u22);
void RtrEnqueueReceiver(uint2 pixel,RtrReceiver r){
    uint flat=pixel.x+pixel.y*g.grid.x;
    u_LightReceivers[flat]=r;
    uint myBin=RtrLightQueueBin(r),remaining=WaveActiveBitOr(1u<<myBin);
    [loop]while(remaining){
        uint bin=firstbitlow(remaining);remaining&=remaining-1;
        bool match=myBin==bin;
        uint count=WaveActiveCountBits(match),index=WavePrefixCountBits(match),base=0;
        if(WaveIsFirstLane())u_LightQueueCounts.InterlockedAdd(bin*4,count,base);
        base=WaveReadLaneFirst(base);
        if(match)u_LightPixels[bin*g.grid.x*g.grid.y+base+index]=flat;
    }
}
#include "RtrReceiverLattice.hlsli"
#else
StructuredBuffer<RtrReceiver> t_LightReceivers : register(t21);
StructuredBuffer<uint> t_LightPixels : register(t23);
ByteAddressBuffer t_LightQueueCounts : register(t22);
cbuffer LightQueueBin : register(b1){uint lightQueueBin;};
[numthreads(RtrLightQueueLanes,1,1)]
void main(uint lane:SV_GroupIndex,uint2 group:SV_GroupID){
    uint index=(group.x+group.y*RtrLightQueueWidth)*RtrLightQueueLanes+lane;
    if(index>=t_LightQueueCounts.Load(lightQueueBin*4))return;
    uint flat=t_LightPixels[lightQueueBin*g.grid.x*g.grid.y+index];
    uint2 pixel=uint2(flat%g.grid.x,flat/g.grid.x);
#ifdef RTR_INTERNAL_GPU_TIMING
    RtrTimingSelect(pixel/8,(pixel.x&7)+8*(pixel.y&7));
#endif
    RTR_TIME_BEGIN(frame,rtrTimingLane)
    RtrSetSourcePixel(pixel);
    RtrReceiver r=t_LightReceivers[flat];
    RTR_TIME_BEGIN(coverage,rtrTimingLane)
    RtrPrepareCoverage(r,pixel);
    RTR_TIME_END(coverage,LightingCoverage)
    RTR_TIME_BEGIN(gainTime,rtrTimingLane)
    float3 gain=RtrDirectGain(r);
    RTR_TIME_END(gainTime,LightingGain)
    RTR_TIME_BEGIN(directOut,rtrTimingLane)
    gain=float3(isfinite(gain.x)?clamp(gain.x,0,65504):1,isfinite(gain.y)?clamp(gain.y,0,65504):1,isfinite(gain.z)?clamp(gain.z,0,65504):1);
    u_Direct[pixel]=float4(gain,RtrDirectAlpha(true,r.opacity));
    RTR_TIME_END(directOut,LightingDirectOutput)
    RTR_TIME_BEGIN(specularOut,rtrTimingLane)
    RtrStoreDirectionalSpecular(pixel,true,r.opacity);
    RTR_TIME_END(specularOut,LightingDirectionalSpecularOutput)
    RTR_TIME_BEGIN(evidenceOut,rtrTimingLane)
    RtrStoreSunEvidence(pixel,true,r);
    RTR_TIME_END(evidenceOut,LightingSunEvidence)
    RTR_TIME_END(frame,LightingTotal)
}
#endif
#endif
