#define RTR_APERTURE_FIELD 1
#define RTR_LIGHT_GROUP_CAPACITY 1
#define RTR_MAX_COMPOSITION 2
#define RTR_WORK_STATISTICS 0
#if !RTR_APERTURE_BUILD
#include "RtrNativeDirectLighting.hlsl"
#else
#define RTR_DIRECT_ONLY 1
#define RTR_NATIVE_LIGHTING_LIBRARY
#include "RtrNativeLighting.hlsl"
groupshared RtrReceiver sharedReceiver;
groupshared uint reused;
bool copyAnchor(uint2 cell,RtrReceiver r,uint key,float offset){
    if(!key||!canReuse||((cell.x+3*cell.y+phase)&7u)==0)return false;
    float4 clip=mul(previousClip,float4(r.position,1));if(!(clip.w>0))return false;
    float2 p=((clip.xy/clip.w-previousJitter)*float2(.5,-.5)+.5)*float2(g.grid.xy)-.5;
    if(!all(p>=0)||!all(p<=float2(g.grid.xy-1)))return false;
    int2 q=clamp(int2(round((p-RtrApertureStep/2)/RtrApertureStep)),0,int2((g.grid.xy+RtrApertureStep-1)/RtrApertureStep)-1);
    float4 face=t_PreviousAperture.Load(int4(q,0,0));if(uint(face.x)!=key||face.w==0||abs(face.y-offset)>.0001)return false;
    float4 anchor=t_PreviousAperture.Load(int4(q,3,0));float3 delta=r.position-anchor.xyz;
    if(dot(delta,delta)>.035*.035)return false;
    float4 lo=t_PreviousAperture.Load(int4(q,4,0)),hi=t_PreviousAperture.Load(int4(q,5,0));
    [loop]for(uint i=0;i<uint(sweptLo[0].w);++i)if(all(hi.xyz>=sweptLo[i].xyz)&&all(lo.xyz<=sweptHi[i].xyz))return false;
    u_ApertureField[uint3(cell,4)]=lo;u_ApertureField[uint3(cell,5)]=hi;
    u_ApertureField[uint3(cell,0)]=face;u_ApertureField[uint3(cell,1)]=t_PreviousAperture.Load(int4(q,1,0));
    u_ApertureField[uint3(cell,2)]=t_PreviousAperture.Load(int4(q,2,0));u_ApertureField[uint3(cell,3)]=anchor;
    [unroll]for(uint k=0;k<RTR_APERTURE_LIGHT_BUCKETS;++k){uint layer=RTR_APERTURE_METADATA_LAYERS+k;
        u_ApertureField[uint3(cell,layer)]=t_PreviousAperture.Load(int4(q,layer,0));}
    return true;
}
[numthreads(32,1,1)]
void main(uint2 cell:SV_GroupID,uint index:SV_GroupIndex){
    if(any(cell>=(g.grid.xy+RtrApertureStep-1)/RtrApertureStep))return;
    uint2 pixel=min(cell*RtrApertureStep+RtrApertureStep/2,g.grid.xy-1);RtrReceiver r;
    if(index==0){RtrTrace(g.cameraNear.xyz,RtrCameraDirection(float2(pixel)+.5),1e20,1,r);sharedReceiver=r;}
    GroupMemoryBarrierWithGroupSync();r=sharedReceiver;
    float offset;uint key=RtrAperturePlane(r,offset);bool covered=false;float3 base=0,soft=0,unused;
    if(index==0)reused=copyAnchor(cell,r,key,offset);GroupMemoryBarrierWithGroupSync();if(reused)return;
    pathLo=pathHi=r.position;
    if(key){
        RtrPrepareCoverage(r,pixel);rtrWatchLocal=true;rtrHardWinner=0;
        RtrSparseLocalWithCoverage(r,soft,unused,covered,true,true,true,true);
        base=rtrHardWinner;
    }
    bool stable=!WaveActiveAnyTrue(rtrMovingCoverage||rtrUnresolvedCoverage);
    float3 lo=WaveActiveMin(pathLo),hi=WaveActiveMax(pathHi);
    if(index!=0)return;
    int edge=rtrLocalKey<RTR_LIT_HINT?rtrLocalSide*int(rtrLocalKey):0;
    if(!edge&&rtrLitHint)edge=int(RTR_LIT_HINT+rtrLitHint);
    u_ApertureField[uint3(cell,0)]=float4(key,offset,covered,stable);
    u_ApertureField[uint3(cell,1)]=float4(base,edge);u_ApertureField[uint3(cell,2)]=float4(soft,rtrLitScore);
    u_ApertureField[uint3(cell,3)]=float4(r.position,r.distance);
    [unroll]for(uint k=0;k<RTR_APERTURE_LIGHT_BUCKETS;++k)
        u_ApertureField[uint3(cell,RTR_APERTURE_METADATA_LAYERS+k)]=rtrApertureSources[k];
    float3 pad=max(.04+2*g.gi.z,4e-7*max(abs(lo),abs(hi)));
    u_ApertureField[uint3(cell,4)]=float4(lo-pad,0);u_ApertureField[uint3(cell,5)]=float4(hi+pad,0);
}
#endif
