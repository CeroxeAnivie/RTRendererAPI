// Direct-only history. Four two-bit observations: 0 unknown, 1 clear, 2 blocked.
// RGB, material response, coverage metadata and specular are never reprojected.
cbuffer RtrVisibilityFrame : register(b0,space4) {
    row_major float4x4 previousWorldToClip;
    float2 previousJitterNdc;
    uint historyAvailable,historySequence;
    float4 sweptMin[4],sweptMax[4]; // world space, count in sweptMin[0].w
};
Texture2D<uint4> t_VisibilityHistory : register(t0,space4);
RWTexture2D<uint4> u_VisibilityHistory : register(u0,space4);
static uint rtrHistoryEntry=0,rtrObserved=0,rtrReused=0;
static bool rtrCacheableShadow=false;

void RtrBeginVisibility(uint2 pixel,RtrReceiver r)
{
    // Rotate a full refresh through every 2x2 footprint. The remaining lanes
    // may use evidence only if the previous observation hasn't aged out.
    uint phase=(pixel.x&1u)|((pixel.y&1u)<<1);
    if((r.coverageTraits&4u)==0 || historyAvailable==0 || phase==(historySequence&3u))return;
    float4 clip=mul(previousWorldToClip,float4(r.position,1));
    if(!(clip.w>0))return;
    float2 p=((clip.xy/clip.w-previousJitterNdc)*float2(.5,-.5)+.5)*float2(g.grid.xy)-.5;
    if(!all(p>=0)||!all(p<=float2(g.grid.xy-1u)))return;
    int2 center=int2(floor(p+.5));
    uint4 anchor=t_VisibilityHistory.Load(int3(center,0));
    uint3 identity=uint3(r.instance,r.geometry,r.primitive);
    uint observations=anchor.w&255u;
    uint age=(historySequence-(anchor.w>>26))&63u;
    if(any(anchor.xyz!=identity)||observations==0||age>3u)return;
    // A static triangle maps barycentrics to a unique world position. Keep
    // the original sample location, not the reprojected one, to bound drift.
    float2 bary=float2((anchor.w>>8)&511u,(anchor.w>>17)&511u)/511.;
    if(any(abs(bary-r.barycentrics)>.04))return;
    if(any(abs(p-float2(center))>.002)){
        // On motion require four witnesses on this same primitive. Disagreeing
        // directions are refreshed independently; no interpolation across edges.
        int2 base=int2(floor(p));
        if(any(base+1>=int2(g.grid.xy)))return;
        [unroll]for(int i=0;i<4;++i){
            int2 q=base+int2(i&1,i>>1);
            if(all(q==center))continue;
            uint4 tap=t_VisibilityHistory.Load(int3(q,0));
            if(any(tap.xyz!=identity)||((historySequence-(tap.w>>26))&63u)>3u)return;
            observations&=tap.w;
        }
    }
    rtrHistoryEntry=(anchor.w&~255u)|observations;
}

bool RtrVisibilityPathChanged(float3 origin,float3 direction,float reach)
{
    uint count=uint(sweptMin[0].w);
    if(count==0)return false;
    // A witness may have come from an adjacent sample on this triangle. Pad
    // the swept caster bounds by the short history's receiver footprint as well
    // as the geometric origin bias; test the actual finite sky segment.
    float3 pad=4*(abs(rtrReceiverDx)+abs(rtrReceiverDy))+g.gi.z;
    bool3 parallel=abs(direction)<1e-20;
    float3 inv=rcp(select(parallel,float3(1,1,1),direction));
    [loop]for(uint i=0;i<count;i++){
        float3 lo=sweptMin[i].xyz-pad-origin,hi=sweptMax[i].xyz+pad-origin;
        if(any(parallel&((lo>0)|(hi<0))))continue;
        float3 a=lo*inv,b=hi*inv;
        float3 lower=select(parallel,float3(0,0,0),min(a,b));
        float3 upper=select(parallel,reach.xxx,max(a,b));
        if(max(0,max(lower.x,max(lower.y,lower.z)))<=min(reach,min(upper.x,min(upper.y,upper.z))))return true;
    }
    return false;
}
bool RtrReadVisibility(uint slot,float3 origin,float3 direction,float reach,out float3 visibility)
{
    uint code=(rtrHistoryEntry>>(2*slot))&3u;
    [branch]if(code!=0&&RtrVisibilityPathChanged(origin,direction,reach))code=0;
    visibility=(code==1u)?1.:0.;
    rtrReused|=code<<(2*slot);
    return code!=0;
}
void RtrRecordVisibility(uint slot,float3 visibility)
{
    if(rtrCacheableShadow){
        uint code=all(visibility==1)?1u:(all(visibility==0)?2u:0u);
        rtrObserved|=code<<(2*slot);
    }
}
void RtrPublishVisibility(uint2 pixel,RtrReceiver r)
{
    uint4 entry=0;
    if((r.coverageTraits&4u)!=0 && (rtrObserved|rtrReused)!=0){
        uint2 bary=uint2(round(saturate(r.barycentrics)*511));
        // Keep only samples from one measurement location/time. Never lend
        // an inherited timestamp or position to a newly measured direction.
        uint payload=rtrReused!=0?((rtrHistoryEntry&~255u)|rtrReused)
            :((historySequence<<26)|(bary.y<<17)|(bary.x<<8)|rtrObserved);
        entry=uint4(r.instance,r.geometry,r.primitive,payload);
    }
    u_VisibilityHistory[pixel]=entry;
}
