// Isolated replacement for the sun contour pass, never shipped. Each channel is
// a 3x3 bit mask. Default: a uniform footprint (bit 4 samples the coarse ray).
// Set both DISPLAY dimensions to test the actual display rays. In that mode bit
// (3*y+x) indexes a pixel relative to the first display pixel owned by the cell.
// The capture harness must use ceiling(viewport/3) as its coarse extent.
#define RTR_NATIVE_LIGHTING_LIBRARY
#define RTR_WORK_STATISTICS 0
#include "RtrNativeLighting.hlsl"

Texture2D<float4> t_Evidence : register(t14);
RWTexture2D<float4> u_Masks : register(u14);

uint4 InspectRay(RayDesc ray){
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE|RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
    query.TraceRayInline(t_Scene,0,RtrQueryMask(2),ray);
    bool visited=false,rejected=false,opaque=false,tinted=false;
    while(query.Proceed()){
        uint i=query.CandidateInstanceIndex(),prim=query.CandidatePrimitiveIndex();
        RtrInstance attr=t_InstanceAttributes[i];uint flags=uint(attr.rolesVisibility.x);
        if(!(flags&2)||(!(flags&16)&&!query.CandidateTriangleFrontFace()))continue;
        if(RtrFullOpaqueCoverage(attr)){opaque=true;continue;}
        visited=true;InstanceData instance=t_Instances[i];uint index=instance.firstGeometryIndex+query.CandidateGeometryIndex();
        GeometryData geo=t_Geometry[index];RtrGeometryAttributes mapping=t_GeometryBaselines[index];
        float ior;uint cutoff;MaterialConstants mat=RtrMaterial(geo,prim,mapping,ior,cutoff);
        float3 transmission;bool solid;
        if(!RtrAcceptCandidateSurface(attr,prim,query.CandidateTriangleBarycentrics(),2,geo,mapping,mat,cutoff,ior,
                ray.Direction,instance.transform,transmission,solid))rejected=true;
        else if(solid)opaque=true;
        else if(any(transmission<.999))tinted=true;
    }
    return uint4(visited,rejected,opaque,tinted);
}

[numthreads(8,8,1)]
void main(uint2 p:SV_DispatchThreadID){
    if(any(p>=g.grid.xy))return;
    float4 evidence=t_Evidence.Load(int3(p,0));float depth=abs(evidence.x);
    float3 normal=(g.grid.z&256)!=0?RtrEdgeNormalDecode(evidence.yz):evidence.yzw;
    float4 source=RtrSunIsPrimary()?g.sun:g.moon;uint4 masks=0;
    if(depth>0&&source.w>0&&dot(normal,source.xyz)>0){
        float plane=dot(normal,RtrCameraDirection(float2(p)+.5))*depth;
#if defined(PROBE_DISPLAY_WIDTH) && defined(PROBE_DISPLAY_HEIGHT)
        uint2 display=uint2(PROBE_DISPLAY_WIDTH,PROBE_DISPLAY_HEIGHT);
        if(any((display+2)/3!=g.grid.xy)){u_Masks[p]=-1;return;}
        // Pixel centers live at (i+.5)/display. A rounded-down or rounded-up
        // viewport is not three equally spaced display rays per coarse texel.
        int2 first=int2(ceil(float2(p)*display/g.grid.xy-.5));
        int2 end=int2(ceil(float2(p+1)*display/g.grid.xy-.5));
#endif
        [loop]for(uint j=0;j<9;j++){
#if defined(PROBE_DISPLAY_WIDTH) && defined(PROBE_DISPLAY_HEIGHT)
            int2 dst=first+int2(j%3,j/3);if(any(dst>=end))continue;
            float2 sub=(float2(dst)+.5)*g.grid.xy/display-float2(p);
#else
            float2 sub=(float2(j%3,j/3)+.5)/3;
#endif
            float3 view=RtrCameraDirection(float2(p)+sub);float den=dot(normal,view);
            if(abs(den)<1e-6||plane/den<=0)continue;
            RayDesc ray;ray.Origin=g.cameraNear.xyz+view*(plane/den)+normal*g.gi.z;
            ray.Direction=source.xyz;ray.TMin=g.gi.z;ray.TMax=1e20;
            masks|=InspectRay(ray)<<j;
        }
    }
    u_Masks[p]=float4(masks);
}
