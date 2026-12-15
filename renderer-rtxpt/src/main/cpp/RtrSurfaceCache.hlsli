#include "RtrReplayLayout.h"
static bool rtrReplayHit=false,rtrFreshBake=false,rtrSurfaceLive=false;
// One world-space lookup before any regional roots or shadow work. The CPU
// certifies a whole half-face cell and removes dynamic overlaps before upload.
static uint rtrFaceKey=~0u,rtrFaceCode=0,rtrReason=0;
static float3 rtrCheckedLocal,rtrCheckedDynamic;
static bool rtrCheckedSupport;
static bool rtrProbeLit;
static float3 rtrProbeLocal;
void RtrSurfaceProbe(uint index){
    if(g.publication.w&RTR_REPLAY_CHECK)u_Work.InterlockedAdd(RTR_SURFACE_PROBE+4*index,1u);
}
uint RtrSurfaceHeader(){
    return RTR_SURFACE_HEADER((g.publication.w&RTR_REPLAY_CHECK)?RTR_REPLAY_CHECK_SAMPLE*g.grid.x*g.grid.y:0u);
}
bool RtrSurfaceReject(uint reason){rtrReason=reason;return false;}
bool RtrBakedLocal(RtrReceiver r,out float3 local,out bool covered){
    local=0;covered=false;
    if(rtrGrassMaskReceiver)return RtrSurfaceReject(1);
    if(rtrMovingCoverage||(r.coverageTraits&RtrCoverageMoving))return RtrSurfaceReject(2);
    if(rtrComplexCoverage||rtrUnresolvedCoverage||(r.coverageTraits&RtrCoverageTexturedMask))return RtrSurfaceReject(3);
    if(r.transmission!=0){RtrSurfaceProbe(0);return RtrSurfaceReject(4);}
    // The material, instance and all three vertex alphas were checked by
    // RtrPointOpaqueReceiver. Do not classify by interpolated alpha again.
    if(!(r.coverageTraits&RtrPointEdgeReceiver)){
        RtrSurfaceProbe(r.opacity>.9999?1u:(r.opacity>0?2u:3u));
        if(rtrWatchLocal)RtrSurfaceProbe(4);
        return RtrSurfaceReject(4);
    }
    if(any(t_InstanceAttributes[r.instance].surfaceVisibility.yz!=0)){RtrSurfaceProbe(5);return RtrSurfaceReject(4);}
    float3 n=abs(r.geometricNormal);
    if(!any(n==1)||dot(n,1.xxx)!=1||any(r.normal!=r.geometricNormal))return RtrSurfaceReject(5);
    uint k=n.x==1?0u:(n.y==1?1u:2u),u=(k+1)%3,v=(k+2)%3;
    if(!all(isfinite(r.position))||r.position[k]!=round(r.position[k]))return RtrSurfaceReject(6);
    uint header=RtrSurfaceHeader();
    uint4 meta=u_Work.Load4(header);
    if((meta.w&~1u)!=RTR_SURFACE_MAGIC||!meta.y||!meta.z||meta.z>meta.y)return RtrSurfaceReject(7);
    if(!meta.x)return RtrSurfaceReject(8);
    int3 cell=int3(floor(r.position)-asfloat(u_Work.Load3(header+16)));
    if(any(cell<0)||any(cell>=32))return RtrSurfaceReject(9);
    uint face=k*2+uint(r.geometricNormal[k]<0);
    uint q=uint(frac(r.position[u])>=.5)+2u*uint(frac(r.position[v])>=.5);
    uint key=(face*32768u+cell.x+32u*cell.y+1024u*cell.z)*4u+q;
    uint base=header+RTR_SURFACE_HEADER_BYTES;
    uint code=u_Work.Load(base+4*key);
    rtrFaceKey=key;rtrFaceCode=code;
    if(!(code&0x80000000u)){
        if(g.publication.w&RTR_REPLAY_CHECK)u_Work.InterlockedAdd(RTR_SURFACE_TRACE+448+4*min(code,12u),1u);
        return RtrSurfaceReject(10);
    }
    uint coeff=code&RTR_SURFACE_PAGE_MASK;
    if(code&RTR_SURFACE_INTERIOR){
        float2 uv=frac(float2(r.position[u],r.position[v]));
        if(any(uv<RTR_SURFACE_INSET)||any(uv>1-RTR_SURFACE_INSET)){
            if(g.publication.w&RTR_REPLAY_CHECK)u_Work.InterlockedAdd(RTR_SURFACE_EDGE+52,1u);
            return RtrSurfaceReject(3);
        }
    }
    if(coeff>RTR_SURFACE_LIGHTS)return RtrSurfaceReject(11);
    bool multiple=coeff!=0&&(code&RTR_SURFACE_MULTIPLE)!=0;
    bool firstLit=multiple&&(code&RTR_SURFACE_LIT_FIRST)!=0;
    bool firstRear=multiple&&(code&RTR_SURFACE_REAR_FIRST)!=0&&g.style.moonAndMode.w>=2;
    bool noSupport=code==RTR_SURFACE_VOID;
    if(noSupport&&(g.style.moonAndMode.w<2||t_Sources[0].extent.x==0))return RtrSurfaceReject(3);
    bool watchFallback=rtrWatchLocal&&!noSupport&&!firstLit&&!firstRear&&!(code&0x40000000u);
    if(watchFallback&&!coeff){RtrSurfaceProbe(6);return RtrSurfaceReject(12);}
    if(coeff){
        uint at=base+4u*RTR_SURFACE_ENTRIES+(coeff-1)*RTR_SURFACE_COEFF_BYTES;
        float4 center=asfloat(u_Work.Load4(at)),rgb=asfloat(u_Work.Load4(at+16));
        float3 delta=clamp(r.position,center.xyz-.5,center.xyz+.5)-r.position;
        local=rgb.xyz*rgb.w*saturate(1-dot(abs(delta),float3(1,1,1))/center.w);
        if(watchFallback){
            if(g.publication.w&RTR_REPLAY_CHECK){
                rtrProbeLit=true;rtrProbeLocal=local;
                RtrSurfaceProbe((code&0x20000000u)?7u:((code&0x10000000u)?8u:9u));
                if(meta.w&1u)RtrSurfaceProbe(10);
            }
            return RtrSurfaceReject(12);
        }
    }
    if(rtrWatchLocal&&!noSupport){
        if(firstLit||firstRear){
        uint sourceKey=2u*((code>>RTR_SURFACE_SOURCE_SHIFT)&RTR_SURFACE_SOURCE_MASK);
            if(firstRear)rtrLocalKey=RTR_AMBIGUOUS_LIGHT;
            else RtrLocalCandidate(sourceKey);
            RtrLocalVisibility(sourceKey,1.xxx,local);
        }
        rtrLocalKey=RTR_AMBIGUOUS_LIGHT;
    }
    rtrKnownCoverage=0;covered=!noSupport;
    rtrReplayHit=meta.z<meta.y;rtrFreshBake=meta.z==meta.y;
    rtrReason=rtrFreshBake?13u:(coeff?14u:15u);
    if((g.publication.w&RTR_REPLAY_CHECK)&&rtrReplayHit&&(code&RTR_SURFACE_INTERIOR))u_Work.InterlockedAdd(RTR_SURFACE_EDGE+56,1u);
    if((g.publication.w&RTR_REPLAY_CHECK)&&rtrReplayHit&&firstLit&&(code&0x20000000u)){
        u_Work.InterlockedAdd(RTR_SURFACE_EDGE+44,1u);
        if(code&0x40000000u)u_Work.InterlockedAdd(RTR_SURFACE_EDGE+48,1u);
    }
    if(firstRear&&rtrReplayHit&&(g.publication.w&RTR_REPLAY_CHECK))u_Work.InterlockedAdd(RTR_SURFACE_EDGE+40,1u);
    if(noSupport&&rtrReplayHit&&(g.publication.w&RTR_REPLAY_CHECK))u_Work.InterlockedAdd(RTR_SURFACE_EDGE+36,1u);
    if((g.publication.w&RTR_REPLAY_CHECK)&&rtrReplayHit&&(meta.w&1u))
        u_Work.InterlockedAdd(RTR_SURFACE_TRACE+4u*uint(coeff!=0),1u);
    return true;
}
