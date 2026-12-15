// Receiver outputs without hemispherical GI. The optional indirect plane is
// initialized here for independent transport passes (e.g. dielectric flux).
#define RTR_DIRECT_ONLY 1
#define RTR_NATIVE_LIGHTING_LIBRARY
#include "RtrNativeLighting.hlsl"

#ifdef RTR_DIAGNOSTIC_LOCAL_REPLAY
// Never export the error as radiance. The last word group is a nonzero
// per-pixel tag plus the primary hit, so empty records cannot pass as black.
void RtrCheckReplay(uint2 pixel,bool valid,RtrReceiver receiver,float4 direct){
    uint at=RtrLocalReplayAddress(pixel);
    uint4 tag=uint4(1u+pixel.x+pixel.y*g.grid.x,valid?uint3(receiver.instance,receiver.geometry,receiver.primitive):uint3(~0u,~0u,~0u));
    bool surface=(g.publication.w&RTR_SURFACE_CACHE)!=0;
    bool chain=surface&&(g.publication.w&RTR_SURFACE_CHAIN)!=0;
    uint chainAt=RtrSurfaceHeader()+RTR_SURFACE_HEADER_BYTES+4u*RTR_SURFACE_ENTRIES+
        RTR_SURFACE_LIGHTS*RTR_SURFACE_COEFF_BYTES+RTR_SURFACE_CHAIN_STRIDE*(pixel.x+pixel.y*g.grid.x);
    // Saturation is a capture error, never silently interpret a wrapped value.
    uint packedWork=min(rtrChainLocal.x,4095u)|(min(rtrChainLocal.y,1023u)<<12)|(min(rtrChainLocal.z,1023u)<<22);
    if(surface)tag.x^=u_Work.Load(RtrSurfaceHeader()+4)*0x9e3779b9u;
    float4 spec=valid&&(g.grid.z&16u)?float4(rtrDirectionalSpecular,receiver.opacity):0;
    float4 sun=valid&&(g.grid.z&(32u|256u))&&rtrSunClass!=0?float4(receiver.distance*rtrSunClass,receiver.geometricNormal):0;
    uint4 edge=valid?uint4(rtrLocalKey,asuint(rtrLocalSide),rtrLitHint,asuint(rtrLitScore)):0;
    const uint base=RTR_REPLAY_TOTALS;
    if(g.publication.w&RTR_REPLAY_CAPTURE){
        if(chain){
            u_Work.Store4(chainAt,uint4(0u,0u,packedWork,0u));
            u_Work.Store4(chainAt+16,uint4(asuint(rtrCheckedLocal),uint(rtrCheckedSupport)));
            u_Work.Store4(chainAt+32,uint4(asuint(rtrCheckedDynamic),tag.x));
            u_Work.Store4(chainAt+48,edge);
            u_Work.Store4(chainAt+64,rtrFirstAmbiguity);
        }
        if(surface){
            u_Work.Store4(at,uint4(asuint(rtrCheckedLocal),uint(rtrCheckedSupport)));
            u_Work.Store4(at+16,uint4(asuint(rtrCheckedDynamic),0));
            u_Work.Store4(at+32,rtrFirstAmbiguity);
        }
        u_Work.Store4(at+48,asuint(direct));u_Work.Store4(at+64,asuint(spec));
        u_Work.Store4(at+80,asuint(sun));u_Work.Store4(at+96,edge);u_Work.Store4(at+112,tag);
        u_Work.InterlockedAdd(base,1u);
        return;
    }
    u_Work.InterlockedAdd(base+4,1u);
    if(g.publication.w&RTR_SURFACE_CACHE){
        u_Work.InterlockedAdd(RTR_SURFACE_STATS+4*rtrReason,1u);
        if(rtrFreshBake)u_Work.InterlockedAdd(base+8,1u);
        if(rtrSurfaceLive)u_Work.InterlockedAdd(base+52,1u);
        if(rtrReplayHit&&rtrSurfaceLive)u_Work.InterlockedAdd(base+60,1u);
    }
    if(rtrReplayHit)u_Work.InterlockedAdd(base+12,1u);
    uint4 previous=u_Work.Load4(at+112);
    if(chain){
        uint key=(rtrFaceKey&0xfffffu)|(rtrReason<<20)|(uint(valid)<<24);
        u_Work.Store2(chainAt,uint2(key,rtrFaceCode));u_Work.Store(chainAt+12,packedWork);
        u_Work.Store4(chainAt+80,uint4(asuint(rtrCheckedLocal),uint(rtrCheckedSupport)));
        u_Work.Store4(chainAt+96,uint4(asuint(rtrCheckedDynamic),tag.x));
        u_Work.Store4(chainAt+112,edge);
        u_Work.Store4(chainAt+128,rtrFirstAmbiguity);
        u_Work.Store4(chainAt+144,valid?uint4(asuint(receiver.position),receiver.coverageTraits):0);
        u_Work.Store4(chainAt+160,valid?uint4(asuint(receiver.geometricNormal),asuint(receiver.opacity)):0);
        u_Work.Store4(chainAt+176,uint4(tag.yzw,valid?asuint(receiver.transmission):0u));
    }
    if(previous.x!=tag.x){u_Work.InterlockedAdd(base+16,1u);return;}
    if(any(previous.yzw!=tag.yzw)){u_Work.InterlockedAdd(base+20,1u);return;}
    u_Work.InterlockedAdd(base+24,1u);
    uint4 before=u_Work.Load4(at+48),oldSpec=u_Work.Load4(at+64),oldSun=u_Work.Load4(at+80),oldEdge=u_Work.Load4(at+96);
    if(surface){
        uint4 a=u_Work.Load4(at),b=u_Work.Load4(at+16);
        if(rtrProbeLit){
            uint expected=2*((rtrFaceCode>>RTR_SURFACE_SOURCE_SHIFT)&RTR_SURFACE_SOURCE_MASK);
            float score=dot(rtrProbeLocal,float3(.2126,.7152,.0722));
            bool one=(rtrFaceCode&0x20000000u)!=0;
            bool same=all(a.xyz==asuint(rtrProbeLocal));
            bool hint=oldEdge.z==expected&&oldEdge.w==asuint(score);
            // Read reference evidence here only, after the candidate has finished.
            uint4 origin=u_Work.Load4(at+32);
            if(origin.x==5u)u_Work.InterlockedAdd(RTR_SURFACE_EDGE+32,1u);
            else RtrSurfaceProbe(26u+min(origin.x,4u));
            if(origin.y==expected&&origin.w==1u&&oldEdge.x==RTR_AMBIGUOUS_LIGHT&&oldEdge.y==1u)
                RtrSurfaceProbe(31u);
            uint seen;
            u_Work.InterlockedCompareExchange(RTR_SURFACE_TRACE+20,0u,1u,seen);
            if(!seen){
                u_Work.Store2(RTR_SURFACE_TRACE+24,pixel);
                u_Work.Store4(RTR_SURFACE_TRACE+224,origin);
                u_Work.Store4(RTR_SURFACE_TRACE+240,uint4(asuint(receiver.position),rtrFaceKey));
                u_Work.Store4(RTR_SURFACE_EDGE,oldEdge);
                u_Work.Store4(RTR_SURFACE_EDGE+16,uint4(asuint(rtrProbeLocal),rtrFaceCode));
            }
            RtrSurfaceProbe(same?11u:12u);
            RtrSurfaceProbe(hint?13u:14u);
            RtrSurfaceProbe(oldEdge.x==expected?15u:(oldEdge.x==RTR_AMBIGUOUS_LIGHT?16u:17u));
            RtrSurfaceProbe(oldEdge.y==0?18u:(oldEdge.y==1?19u:20u));
            if(one)RtrSurfaceProbe(same&&hint&&oldEdge.x==expected&&oldEdge.y==1?21u:22u);
            else if(rtrFaceCode&0x10000000u)RtrSurfaceProbe(same&&hint&&oldEdge.x==RTR_AMBIGUOUS_LIGHT&&oldEdge.y==0?23u:24u);
            else RtrSurfaceProbe(25);
        }
        uint4 x=uint4(asuint(rtrCheckedLocal),uint(rtrCheckedSupport)),y=uint4(asuint(rtrCheckedDynamic),0);
        uint diff=uint(any(a.xyz!=x.xyz))|uint(a.w!=x.w)*2u|uint(any(b!=y))*4u|
            uint(any(before!=asuint(direct)))*8u|uint(any(oldEdge!=edge))*16u|
            uint(any(oldSpec!=asuint(spec)))*32u|uint(any(oldSun!=asuint(sun)))*64u;
        if(chain&&diff)u_Work.Store(chainAt,(rtrFaceKey&0xfffffu)|(rtrReason<<20)|(uint(valid)<<24)|(diff<<25));
        if(diff&1u)u_Work.InterlockedAdd(RTR_SURFACE_TRACE+8,1u);
        if(diff&2u)u_Work.InterlockedAdd(RTR_SURFACE_TRACE+12,1u);
        if(diff&4u)u_Work.InterlockedAdd(RTR_SURFACE_TRACE+16,1u);
        if(diff||rtrReason>=13){
            uint record=RTR_SURFACE_TRACE+(diff?32u:256u),prior;
            u_Work.InterlockedCompareExchange(record,0u,1u,prior);
            if(!prior){
                u_Work.Store3(record+4,uint3(pixel,diff));
                u_Work.Store4(record+16,uint4(rtrReason,rtrFaceKey,rtrFaceCode,receiver.coverageTraits));
                u_Work.Store4(record+32,uint4(asuint(receiver.position),receiver.instance));
                u_Work.Store4(record+48,uint4(asuint(receiver.geometricNormal),receiver.primitive));
                u_Work.Store4(record+64,a);u_Work.Store4(record+80,x);
                u_Work.Store4(record+96,b);u_Work.Store4(record+112,y);
                u_Work.Store4(record+128,oldEdge);u_Work.Store4(record+144,edge);
                u_Work.Store4(record+160,before);u_Work.Store4(record+176,asuint(direct));
            }
        }
    }
    if(any(before.xyz!=asuint(direct.xyz)))u_Work.InterlockedAdd(base+28,1u);
    if(before.w!=asuint(direct.w))u_Work.InterlockedAdd(base+32,1u);
    if(any(oldSpec!=asuint(spec)))u_Work.InterlockedAdd(base+36,1u);
    if(any(oldSun!=asuint(sun)))u_Work.InterlockedAdd(base+40,1u);
    if(any(oldEdge!=edge))u_Work.InterlockedAdd(base+44,1u);
    if(!all(isfinite(direct))||!all(isfinite(spec))||!all(isfinite(sun))||!isfinite(asfloat(edge.w))||
       !all(isfinite(asfloat(before)))||!all(isfinite(asfloat(oldSpec)))||!all(isfinite(asfloat(oldSun)))||!isfinite(asfloat(oldEdge.w)))
        u_Work.InterlockedAdd(base+48,1u);
}
#endif

[numthreads(8,8,1)]
void main(uint2 pixel:SV_DispatchThreadID
#ifdef RTR_INTERNAL_GPU_TIMING
    ,uint2 group:SV_GroupID,uint lane:SV_GroupIndex
#endif
)
{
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
    rtrPhotonRow=cell.x+cell.y*RTR_PHOTON_WIDTH;
    RtrPhoton(1,float3(pixel,1));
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
    RTR_TIME_BEGIN(trace,rtrTimingLane) bool valid=RtrTrace(g.cameraNear.xyz,direction,1e20,1,receiver); RTR_TIME_END(trace,LightingTrace)
    RtrPhoton(2,direction);
    RtrPhoton(3,float3(receiver.instance,receiver.geometry,receiver.primitive));
    RtrPhoton(4,receiver.position-g.cameraNear.xyz);
    RtrPhoton(5,receiver.normal);
#ifdef RTR_SPARSE_VISIBILITY
    RtrBeginVisibility(pixel,receiver);
#endif
#ifndef RTR_RECEIVER_SIGNALS_ONLY
    if((g.grid.z&1)!=0){
        float3 gain=1;
        if(valid){RTR_TIME_BEGIN(coverage,rtrTimingLane) RtrPrepareCoverage(receiver,pixel); RTR_TIME_END(coverage,LightingCoverage) RTR_TIME_BEGIN(gainTime,rtrTimingLane) gain=RtrDirectGain(receiver); RTR_TIME_END(gainTime,LightingGain)}
        RTR_TIME_BEGIN(directOut,rtrTimingLane)
#ifdef RTR_APERTURE_FIELD
        u_ReceiverLighting[pixel]=rtrReceiverLighting;
#endif
#ifdef RTR_DIAGNOSTIC_LOCAL_REPLAY
        if((g.publication.w&RTR_REPLAY_CHECK)&&!all(isfinite(gain)))
            u_Work.InterlockedAdd(RTR_REPLAY_TOTALS+56,1u);
#endif
        gain=float3(isfinite(gain.x)?clamp(gain.x,0,65504):1,isfinite(gain.y)?clamp(gain.y,0,65504):1,isfinite(gain.z)?clamp(gain.z,0,65504):1);
        RtrPhoton(99,gain);
#ifdef RTR_PHOTON_X
        // Reserve the event row only in the isolated trace binary.
        if(pixel.y>=RTR_PHOTON_WIDTH*RTR_PHOTON_HEIGHT || pixel.x>=800)
#endif
        {
            float4 direct=float4(gain,RtrDirectAlpha(valid,receiver.opacity));
#ifdef RTR_DIAGNOSTIC_LOCAL_REPLAY
            if(g.publication.w&RTR_REPLAY_CHECK){
                RtrCheckReplay(pixel,valid,receiver,direct);
                if(g.publication.w&RTR_REPLAY_CAPTURE)return;
            }
#endif
            u_Direct[pixel]=direct;
        }
        RTR_TIME_END(directOut,LightingDirectOutput)
    }
    RTR_TIME_BEGIN(specularOut,rtrTimingLane) RtrStoreDirectionalSpecular(pixel,valid,receiver.opacity); RTR_TIME_END(specularOut,LightingDirectionalSpecularOutput)
    RTR_TIME_BEGIN(evidenceOut,rtrTimingLane) RtrStoreSunEvidence(pixel,valid,receiver); RTR_TIME_END(evidenceOut,LightingSunEvidence)
#ifdef RTR_SPARSE_VISIBILITY
    RtrPublishVisibility(pixel,receiver);
#endif
#endif
    RTR_TIME_BEGIN(other,rtrTimingLane)
    if((g.grid.z&2)!=0)u_Indirect[pixel]=float4(0,0,0,valid?receiver.opacity:0);
    if((g.grid.z&4)!=0)u_Geometry[pixel]=valid?float4(receiver.normal,receiver.distance):0;
    if((g.grid.z&8)!=0)u_Identity[pixel]=valid?uint4(receiver.instance,receiver.geometry,receiver.primitive,1):uint4(0xffffffff,0xffffffff,0xffffffff,0);
    RTR_TIME_END(other,LightingOtherOutputs) RTR_TIME_END(frame,LightingTotal)
}
