// Reuse finite-emitter irradiance only on a matching, locally smooth plane.
#include "RtrApertureGrid.h"
static const uint RtrApertureStep=RTR_APERTURE_STEP;
static float2 rtrAperturePixel;
#if RTR_APERTURE_BUILD
RWTexture2DArray<float4> u_ApertureField : register(u0,space4);
Texture2DArray<float4> t_PreviousAperture : register(t0,space4);
cbuffer RtrApertureView : register(b0,space4){row_major float4x4 previousClip;float2 previousJitter;uint canReuse,phase;float4 sweptLo[4],sweptHi[4];};
static float3 pathLo,pathHi;
// Hard and finite-source responses share the centre query, but each has an
// independent channel-maximum. A soft winner must not prune a hard winner.
static float3 rtrHardWinner,rtrHardTap;
static float4 rtrApertureSources[RTR_APERTURE_LIGHT_BUCKETS];
#else
Texture2DArray<float4> t_ApertureField : register(t0,space4);
static bool rtrUseMeasuredCenter=false;
#ifdef RTR_CONTOUR_GAIN_ONLY
Texture2D<float4> t_ReceiverLighting : register(t1,space4);
#else
RWTexture2D<float4> u_ReceiverLighting : register(u1,space4);
static float4 rtrReceiverLighting;
#endif
#endif
uint RtrAperturePlane(RtrReceiver r,out float offset){
    float3 n=r.geometricNormal,an=abs(n);uint a=an.x>=an.y&&an.x>=an.z?0:an.y>=an.z?1:2;
    offset=r.position[a];
    return (r.coverageTraits&RtrPointEdgeReceiver)!=0&&an[a]>.99999&&dot(an,1.0.xxx)-an[a]<1e-5&&
        dot(r.normal,n)>.99999?1u+2*a+uint(n[a]>0):0u;
}
#if !RTR_APERTURE_BUILD
// Evaluate attenuation and the high-frequency centre ray at the actual receiver.
// Only interpolate the finite emitter integral. Four witnesses must name this
// emitter, face and hard visibility; never bridge a cutout, tint or contact edge
// just because the sum of several lights looks smooth.
bool RtrReadSourceAperture(RtrReceiver r,uint slot,float3 center,out float3 visibility){
    visibility=0;
    float offset;uint face=RtrAperturePlane(r,offset);
    if(!face||!(all(center==0)||all(center==1)))return false;
    float2 pos=(rtrAperturePixel-RtrApertureStep/2)/RtrApertureStep;
    int2 base=int2(floor(pos)),extent=int2((g.grid.xy+RtrApertureStep-1)/RtrApertureStep);
    if(any(base<0)||any(base+1>=extent))return false;
    float2 f=frac(pos);float3 lo=1,hi=0,twist=0;
    float tag=float(slot+1)*(center.x==0?-1:1);
    [unroll]for(uint j=0;j<4;j++){
        uint2 corner=uint2(j&1,j>>1);int2 p=base+int2(corner);
        float4 plane=t_ApertureField.Load(int4(p,0,0));
        if(plane.x!=face||abs(plane.y-offset)>.0001||plane.w==0)return false;
        float4 tap=t_ApertureField.Load(int4(p,RTR_APERTURE_METADATA_LAYERS+slot%RTR_APERTURE_LIGHT_BUCKETS,0));
        if(tap.w!=tag)return false;
        float2 w=select(corner!=0,f,1-f);visibility+=tap.rgb*w.x*w.y;
        lo=min(lo,tap.rgb);hi=max(hi,tap.rgb);twist+=(j==0||j==3)?tap.rgb:-tap.rgb;
    }
    return all(hi-lo<=.035)&&all(abs(twist)<=.012);
}
bool RtrReadAperture(RtrReceiver r,out float3 softField,out float3 hardField,out bool smooth,out bool covered,out int edge,out float score){
    edge=0;score=0;
    softField=hardField=0;smooth=covered=false;float offset;uint key=RtrAperturePlane(r,offset);if(!key)return false;
    float2 samplePos=(float2(rtrAperturePixel)-float(RtrApertureStep/2))/RtrApertureStep;
    int2 base=int2(floor(samplePos)),size=int2((g.grid.xy+RtrApertureStep-1)/RtrApertureStep);float2 f=frac(samplePos);
    float weight=0;int coverage=-1;float3 softMin=1e20,softMax=-1e20,twist=0;bool ordinary=true,sameEdge=true;uint matches=0;
    [unroll]for(uint j=0;j<4;j++){
        uint2 high=uint2(j&1,j>>1);int2 q=clamp(base+int2(high),0,size-1);
        float4 normal=t_ApertureField.Load(int4(q,0,0));if(uint(normal.x)!=key||abs(normal.y-offset)>1e-4)continue;
        float2 w=select(high!=0,f,1-f);float tap=w.x*w.y;
        int c=int(normal.z);if(coverage>=0&&coverage!=c)return false;coverage=c;
        float4 hardTap=t_ApertureField.Load(int4(q,1,0)),softTap=t_ApertureField.Load(int4(q,2,0));
        if(matches==0)edge=int(hardTap.w);else sameEdge=sameEdge&&(edge==int(hardTap.w));score+=softTap.w*tap;
        float3 soft=softTap.xyz;
        ordinary=ordinary&&normal.w!=0;matches++;softMin=min(softMin,soft);softMax=max(softMax,soft);
        twist+=(j==0||j==3)?soft:-soft;
        softField+=soft*tap;hardField+=hardTap.xyz*tap;weight+=tap;
    }
    // Temporal eligibility is not spatial validity. A freshly shaded masked
    // anchor is usable in this frame, but must not replace the centre ray.
    if(weight<.25||(!ordinary&&matches!=4))return false;covered=coverage!=0;softField/=weight;hardField/=weight;
    // A hard centre ray jumps at an occluder silhouette even when the finite
    // source integral is smooth. Judge the quantity being reconstructed, not
    // the difference between two physically different visibility functions.
    smooth=ordinary&&matches==4&&all(softMax-softMin<.075+.10*softField)&&all(abs(twist)<.03+.04*softField);
    if(!sameEdge)edge=0;score/=weight;
    return true;
}
#endif
