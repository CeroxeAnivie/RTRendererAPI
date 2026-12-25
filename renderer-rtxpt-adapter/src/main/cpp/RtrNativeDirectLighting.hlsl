// Receiver outputs without hemispherical GI. The optional indirect plane is
// initialized here for independent transport passes (e.g. dielectric flux).
#define RTR_DIRECT_ONLY 1
#define RTR_NATIVE_LIGHTING_LIBRARY
#ifdef RTR_PHOTON_X
#ifndef RTR_PHOTON_CELL_CAPACITY
#define RTR_PHOTON_CELL_CAPACITY 4096
#endif
#ifndef RTR_PHOTON_TRACE_WIDTH
#define RTR_PHOTON_TRACE_WIDTH 854
#endif
#define RTR_PHOTON_RESERVED_ROWS ((RTR_PHOTON_WIDTH*RTR_PHOTON_HEIGHT*RTR_PHOTON_CELL_CAPACITY+RTR_PHOTON_TRACE_WIDTH-1)/RTR_PHOTON_TRACE_WIDTH)
#endif
#include "RtrNativeLighting.hlsl"

#ifdef RTR_VISIBLE_SURFACE_INPUT
// Adapter ABI: actual RT grid, top-left, RGBA32_FLOAT. R holds the camera-ray
// distance; optional GBA hold a world geometric normal (zero if unspecified).
// Zero/invalid R means no hint. Depth alone never establishes surface identity.
Texture2D<float4> t_VisibleSurface : register(t0,space5);
#endif

[numthreads(8,8,1)]
void main(uint2 pixel:SV_DispatchThreadID
#ifdef RTR_INTERNAL_GPU_TIMING
    ,uint2 group:SV_GroupID,uint lane:SV_GroupIndex
#endif
)
{
#ifdef RTR_REGIONAL_DIRECT
    // The regional PSO is bound only with the regional constants. Dense
    // variants do not load this lane or execute an origin-dependent branch.
    uint offset=asuint(g.skyOcclusion.w);
    pixel+=uint2(offset&0xffffu,offset>>16);
    // The original signal mask selects shared shading inputs. This separate
    // value suppresses only stores to planes outside the dependency set.
    const uint writeMask=asuint(g.skyOcclusion.z);
#else
    const uint writeMask=g.grid.z;
#endif
    if(any(pixel>=g.grid.xy))return;
#ifdef RTR_INTERNAL_GPU_TIMING
    RtrTimingSelect(group,lane);
#endif
    RTR_TIME_BEGIN(frame,rtrTimingLane)
    RTR_TIME_BEGIN(clockPair,rtrTimingLane)  RTR_TIME_END(clockPair,LightingClockPair)
    RTR_TIME_BEGIN(camera,rtrTimingLane)
#ifdef RTR_PHOTON_X
#ifndef RTR_PHOTON_WIDTH
#define RTR_PHOTON_WIDTH 1
#define RTR_PHOTON_HEIGHT 1
#endif
    uint2 cell=pixel-uint2(RTR_PHOTON_X,RTR_PHOTON_Y);
    rtrFollowPhoton=all(cell<uint2(RTR_PHOTON_WIDTH,RTR_PHOTON_HEIGHT));
#ifdef RTR_PHOTON_GRID_WIDTH
    rtrFollowPhoton=rtrFollowPhoton&&all(g.grid.xy==uint2(RTR_PHOTON_GRID_WIDTH,RTR_PHOTON_GRID_HEIGHT));
#endif
    rtrPhotonRow=cell.x+cell.y*RTR_PHOTON_WIDTH;
    rtrPhotonCursor=0;rtrPhotonOverflow=0;rtrPhotonSample=0;
    RtrPhoton(1,float3(pixel,1));
    RtrPhoton(130,float3(g.grid.xy,RTR_PHOTON_RESERVED_ROWS));
    RtrPhoton(131,float3(g.grid.z,g.style.moonAndMode.w,g.farJitter.x));
    RtrPhoton(132,float3(g.farJitter.yz,0));
#endif
    RtrSetSourcePixel(pixel);
#ifdef RTR_APERTURE_FIELD
    rtrAperturePixel=pixel;
#endif
    float2 ndc=(float2(pixel)+.5)/float2(g.grid.xy)*float2(2,-2)+float2(-1,1)+g.farJitter.yz;
    float4 nearView=mul(g.inverseClip,float4(ndc,g.cameraNear.w,1)),farView=mul(g.inverseClip,float4(ndc,g.farJitter.x,1));
    float3 direction=RtrNormalize(mul((float3x3)g.cameraToWorld,farView.xyz/farView.w-nearView.xyz/nearView.w));
    RTR_TIME_END(camera,LightingCamera)
    RtrReceiver receiver;
    RTR_TIME_BEGIN(trace,rtrTimingLane)
#ifdef RTR_VISIBLE_SURFACE_INPUT
    bool valid=RtrTrace(g.cameraNear.xyz,direction,1e20,1,receiver,false,t_VisibleSurface.Load(int3(pixel,0)));
#else
    bool valid=RtrTrace(g.cameraNear.xyz,direction,1e20,1,receiver);
#endif
    RTR_TIME_END(trace,LightingTrace)
    RtrPhoton(2,direction);
    RtrPhoton(3,float3(receiver.instance,receiver.geometry,receiver.primitive));
    RtrPhoton(4,receiver.position-g.cameraNear.xyz);
    RtrPhoton(5,receiver.normal);
    RtrPhoton(133,receiver.geometricNormal);
    RtrPhoton(134,float3(receiver.uv,receiver.distance));
    RtrPhoton(135,float3(receiver.barycentrics,receiver.coverageTraits));
#ifdef RTR_SPARSE_VISIBILITY
    RtrBeginVisibility(pixel,receiver);
#endif
#ifndef RTR_RECEIVER_SIGNALS_ONLY
    if((writeMask&1)!=0){
        float3 gain=1;
        if(valid){RTR_TIME_BEGIN(coverage,rtrTimingLane) RtrPrepareCoverage(receiver,pixel); RTR_TIME_END(coverage,LightingCoverage) RTR_TIME_BEGIN(gainTime,rtrTimingLane) gain=RtrDirectGain(receiver); RTR_TIME_END(gainTime,LightingGain)}
        RTR_TIME_BEGIN(directOut,rtrTimingLane)
#ifdef RTR_APERTURE_FIELD
        u_ReceiverLighting[pixel]=rtrReceiverLighting;
#endif
        gain=float3(isfinite(gain.x)?clamp(gain.x,0,65504):1,isfinite(gain.y)?clamp(gain.y,0,65504):1,isfinite(gain.z)?clamp(gain.z,0,65504):1);
        RtrPhotonEnd(gain);
#ifdef RTR_PHOTON_X
        // Reserve the photon event rectangle only in the isolated trace binary.
        if(pixel.y>=RTR_PHOTON_RESERVED_ROWS)
#endif
        {
            float4 direct=float4(gain,RtrDirectAlpha(valid,receiver.opacity));
            u_Direct[pixel]=direct;
        }
        RTR_TIME_END(directOut,LightingDirectOutput)
    }
    RTR_TIME_BEGIN(specularOut,rtrTimingLane)
#ifdef RTR_REGIONAL_DIRECT
    if((writeMask&16)!=0)
#endif
        RtrStoreDirectionalSpecular(pixel,valid,receiver.opacity);
    RTR_TIME_END(specularOut,LightingDirectionalSpecularOutput)
    RTR_TIME_BEGIN(evidenceOut,rtrTimingLane)
#ifdef RTR_REGIONAL_DIRECT
    RtrStoreSunEvidence(pixel,valid,receiver,writeMask);
#else
    RtrStoreSunEvidence(pixel,valid,receiver);
#endif
    RTR_TIME_END(evidenceOut,LightingSunEvidence)
#ifdef RTR_SPARSE_VISIBILITY
    RtrPublishVisibility(pixel,receiver);
#endif
#endif
    RTR_TIME_BEGIN(other,rtrTimingLane)
    if((writeMask&2)!=0)u_Indirect[pixel]=float4(0,0,0,valid?receiver.opacity:0);
    if((writeMask&4)!=0)u_Geometry[pixel]=valid?float4(receiver.normal,receiver.distance):0;
    if((writeMask&8)!=0)u_Identity[pixel]=valid?uint4(receiver.instance,receiver.geometry,receiver.primitive,1):uint4(0xffffffff,0xffffffff,0xffffffff,0);
    RTR_TIME_END(other,LightingOtherOutputs) RTR_TIME_END(frame,LightingTotal)
}
