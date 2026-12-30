// Opt-in coverage hierarchy and reconstruction metadata. Default opacity output
// and the existing physical transmission path do not use this hierarchy.
// Unresolved describes the analytic centre, not the completed ray integral.
// Keep it sticky across all lights for conservative traversal and cache guards.
#include "RtrLightingEvidence.hlsli"
static bool rtrComplexCoverage=false,rtrUnresolvedCoverage=false,rtrMovingCoverage=false;
static bool rtrOpaqueReceiver=false;
static bool rtrSolidMaskHit=false;
static bool rtrCoverageFiltering=false;
static bool rtrGrassMaskReceiver=false;
static float rtrKnownCoverage=0;
static float3 rtrReceiverDx=0,rtrReceiverDy=0;
bool RtrCoverageEnabled(){return g.style.limits.w>=2;}
#ifdef RTR_WORLD_RECEIVER
float3 RtrWorldCameraRay(float2 displayPosition);
#ifdef RTR_BATCH_NATIVE
// Only an unfiltered, finite, local point segment without coverage side
// effects may use the opaque shortcut. A footprint or aperture remains an
// integral, even when its centre is known to be blocked.
bool RtrWorldPointSegment(float distance,bool filtering,bool aperture){
    return distance>0&&isfinite(distance)&&!filtering&&!aperture&&
        !rtrCoverageFiltering&&!rtrComplexCoverage&&!rtrUnresolvedCoverage&&!rtrMovingCoverage;
}
#endif
#endif
float3 RtrCameraDirection(float2 pixel){
#ifdef RTR_WORLD_RECEIVER
    return RtrWorldCameraRay(pixel*float2(g.opticalViewport.xy)/float2(g.grid.xy));
#else
#ifdef RTR_DISPLAY_RECEIVER
    float2 ndc=RtrLightingGridToNdc(pixel,float2(g.opticalViewport.xy))+g.farJitter.yz;
#else
    float2 ndc=RtrLightingGridToNdc(pixel,float2(g.grid.xy))+g.farJitter.yz;
#endif
    float4 a=mul(g.inverseClip,float4(ndc,g.cameraNear.w,1)),b=mul(g.inverseClip,float4(ndc,g.farJitter.x,1));
    return RtrNormalize(mul((float3x3)g.cameraToWorld,b.xyz/b.w-a.xyz/a.w));
#endif
}
float3 RtrWorldBarycentrics(float3 p,float3 a,float3 b,float3 c){
    float3 u=b-a,v=c-a,w=p-a;float uu=dot(u,u),uv=dot(u,v),vv=dot(v,v),wu=dot(w,u),wv=dot(w,v);
    float d=uu*vv-uv*uv;if(abs(d)<1e-25)return -1e20;
    float y=(vv*wu-uv*wv)/d,z=(uu*wv-uv*wu)/d;return float3(1-y-z,y,z);
}
float3 RtrCoverageNeighbor(RayDesc ray,float3 offset,float lightDistance,float3 worldHit,float3 normal){
    float3 direction=lightDistance>0?RtrNormalize(ray.Direction*lightDistance-offset):ray.Direction;
    float denominator=dot(direction,normal);
    if(abs(denominator)<1e-7)return worldHit+offset*1e5;
    return ray.Origin+offset+direction*(dot(worldHit-ray.Origin-offset,normal)/denominator);
}
float4 RtrCoverageLevel(int textureIndex,float2 uv,uint policy,float lod){
#ifdef RTR_WORLD_INDEXED_SAMPLERS
    return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_Policies[NonUniformResourceIndex(policy&3u)],uv,lod);
#else
    switch(policy&3){
        case 0:return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_TexturePolicy0,uv,lod);
        case 1:return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_TexturePolicy1,uv,lod);
        case 2:return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_TexturePolicy2,uv,lod);
        default:return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_TexturePolicy3,uv,lod);
    }
#endif
}
bool RtrCoverageQuad(GeometryData geometry,RtrGeometryAttributes mapping,uint primitive,
        float3 p0,float3 p1,float3 p2,float2 t0,float2 t1,float2 t2,
        float3 b,float3 dx,float3 dy,ByteAddressBuffer vertices,ByteAddressBuffer indexBuffer,float3 vertexAlpha){
    uint partner=primitive^1;if(partner>=mapping.triangles)return false;
    if((mapping.surfaceSelector&RtrMixedSurfaceBit)!=0&&RtrSurfaceIndex(mapping,partner)!=RtrSurfaceIndex(mapping,primitive))return false;
    uint3 q=indexBuffer.Load3(geometry.indexOffset+partner*12);int opposite=-1,unique=0;uint matched=0;
    const float3 positions[3]={p0,p1,p2};const float2 texcoords[3]={t0,t1,t2};
    float3 pn=0;float2 tn=0;
    [unroll]for(int j=0;j<3;j++){
        int index=-1;float3 p=RtrPosition(vertices,geometry,q[j]);float2 uv=RtrUv(vertices,geometry,q[j]);
        [unroll]for(int i=0;i<3;i++)if(all(p==positions[i])){
            if(index>=0 || any(uv!=texcoords[i]))return false;index=i;}
        // Position alone is insufficient: UV and opacity seams are real boundaries.
        float alpha=RtrVertexColor(t_Baselines[mapping.offset+partner*3+j].color).a;
        if(alpha!=vertexAlpha.x)return false;
        if(index<0){pn=p;tn=uv;unique++;}else matched|=1u<<index;
    }
    if(countbits(matched)!=2||unique!=1)return false;opposite=firstbitlow((~matched)&7u);int s0=(opposite+1)%3,s1=(opposite+2)%3;
    float3 a=positions[s0],c=positions[s1],o=positions[opposite];
    float scale=max(length(a-o),length(c-o));
    if(scale<1e-6||length(pn+o-a-c)>1e-5*scale)return false;
    if(length(tn+texcoords[opposite]-texcoords[s0]-texcoords[s1])>1e-5)return false;
    [unroll]for(int corner=0;corner<4;corner++){
        float3 v=b+dx*(corner<2?-.5:.5)+dy*((corner&1)==0?-.5:.5);
        if(all(v>=1e-5))continue;
        float3 adjacent=v;adjacent[opposite]=-v[opposite];adjacent[s0]+=v[opposite];adjacent[s1]+=v[opposite];
        if(any(adjacent<1e-5))return false;
    }
    return true;
}
#include "RtrMaskFootprint.hlsli"
// -1 keeps the ordinary candidate, [0,1] is proven footprint coverage, and
// 2 requests correlated real-ray fallback. No mean-alpha multiplication.
float RtrCandidateCoverage(RayDesc ray,float hitDistance,float lightDistance,RtrInstance roles,
        InstanceData instance,GeometryData geometry,RtrGeometryAttributes mapping,MaterialConstants material,
        uint primitive,float2 attributes){
    bool masked=material.domain==MaterialDomain_AlphaTested||material.domain==MaterialDomain_TransmissiveAlphaTested;
    if(!masked||(material.flags&MaterialFlags_UseBaseOrDiffuseTexture)==0)return -1;
    ByteAddressBuffer indices=t_Buffers[NonUniformResourceIndex(geometry.indexBufferIndex)];
    ByteAddressBuffer vertices=t_Buffers[NonUniformResourceIndex(geometry.vertexBufferIndex)];
    uint3 tri=indices.Load3(geometry.indexOffset+primitive*12);float3 bary=float3(1-attributes.x-attributes.y,attributes);
    float3 local0=RtrPosition(vertices,geometry,tri.x),local1=RtrPosition(vertices,geometry,tri.y),local2=RtrPosition(vertices,geometry,tri.z);
    float3 p0=mul(instance.transform,float4(local0,1));
    float3 p1=mul(instance.transform,float4(local1,1));
    float3 p2=mul(instance.transform,float4(local2,1));
    float3 normal=RtrNormalize(cross(p1-p0,p2-p0)),worldHit=ray.Origin+ray.Direction*hitDistance;
    float3 bx=RtrWorldBarycentrics(RtrCoverageNeighbor(ray,rtrReceiverDx,lightDistance,worldHit,normal),p0,p1,p2);
    float3 by=RtrWorldBarycentrics(RtrCoverageNeighbor(ray,rtrReceiverDy,lightDistance,worldHit,normal),p0,p1,p2);
    float2 t0=RtrUv(vertices,geometry,tri.x),t1=RtrUv(vertices,geometry,tri.y),t2=RtrUv(vertices,geometry,tri.z);
    float2 uv=t0*bary.x+t1*bary.y+t2*bary.z;
    float2 du=t0*bx.x+t1*bx.y+t2*bx.z-uv,dv=t0*by.x+t1*by.y+t2*by.z-uv;
    uint width,height,levels;t_Textures[NonUniformResourceIndex(material.baseOrDiffuseTextureIndex)].GetDimensions(0,width,height,levels);
    float2 size=float2(width,height),dx=du*size,dy=dv*size,extent=.5*(abs(dx)+abs(dy));
    int2 lo=int2(floor(uv*size-extent)),hi=int2(floor(uv*size+extent));
    float span=max(length(dx),length(dy));
    bool pointMask=(mapping.basePolicy&4u)!=0&&material.domain==MaterialDomain_AlphaTested
        &&(material.flags&MaterialFlags_UseOpacityTexture)==0;
    int2 texelRange=hi-lo;
    bool grassStrip=rtrGrassMaskReceiver && lightDistance>0 && (all(texelRange==int2(2,0)) || all(texelRange==int2(0,2)));
    bool resolved=pointMask&&(all(texelRange<=1)||grassStrip);
    RtrPhoton(64,float3(lo,span));
    RtrPhoton(65,float3(hi,resolved));
    RtrPhoton(66,float3(frac(uv*size),pointMask));
    if(span<=1.25&&(!resolved||all(hi==lo)))return -1;
    rtrComplexCoverage=true;
    bool mipAvailable=levels>=2&&material.domain==MaterialDomain_AlphaTested
        &&(material.flags&MaterialFlags_UseOpacityTexture)==0;
#ifndef RTR_PHOTON_X
    // Neither integrator can use this material and footprint. In particular,
    // a transmissive alpha mask still needs the original correlated queries.
    if(!resolved&&!mipAvailable)return 2;
#endif
    float3 vertexAlpha=float3(RtrVertexColor(t_Baselines[mapping.offset+primitive*3].color).a,
        RtrVertexColor(t_Baselines[mapping.offset+primitive*3+1].color).a,RtrVertexColor(t_Baselines[mapping.offset+primitive*3+2].color).a);
    bool interior=all(bary>.5*(abs(bx-bary)+abs(by-bary))+1e-5);
    float materialAlpha=mapping.maskedOpacity*roles.surfaceVisibility.x;
    float minimumAlpha=materialAlpha*min(vertexAlpha.x,min(vertexAlpha.y,vertexAlpha.z));
    bool uniformAlpha=all(vertexAlpha==vertexAlpha.x);
    bool exactMask=resolved&&minimumAlpha>0&&uniformAlpha;
    bool mipMask=mipAvailable&&!(minimumAlpha<material.alphaCutoff);
    // If neither integration is valid, the adjacent triangle cannot change
    // the correlated-ray fallback. Do not fetch its indices, positions or UVs.
#ifndef RTR_PHOTON_X
    if(!exactMask&&!mipMask)return 2;
#endif
    if(!interior&&minimumAlpha>=material.alphaCutoff&&uniformAlpha)
        interior=RtrCoverageQuad(geometry,mapping,primitive,local0,local1,local2,t0,t1,t2,
            bary,bx-bary,by-bary,vertices,indices,vertexAlpha);
    RtrPhoton(67,float3(interior,minimumAlpha,material.alphaCutoff));
    if(exactMask&&interior)
        return RtrMaskResolvedCoverage(material.baseOrDiffuseTextureIndex,mapping.basePolicy,size,uv,dx,dy,lo,hi,material.alphaCutoff/minimumAlpha);
    if(!interior||!mipMask)return 2;
    float lod=clamp(log2(span),0,float(levels-1)),low=floor(lod);
    float4 coverage=RtrCoverageLevel(material.baseOrDiffuseTextureIndex,uv,mapping.basePolicy,low);
    if(lod-low>=.001&&low<float(levels-1))coverage=lerp(coverage,RtrCoverageLevel(material.baseOrDiffuseTextureIndex,uv,mapping.basePolicy,low+1),frac(lod));
    if(coverage.g<.999||coverage.b<.999)return 2;
    return coverage.r<=.001?0:coverage.r>=.999?1:coverage.r;
}
void RtrPrepareCoverageAt(RtrReceiver receiver,float2 center,float2 pixelStep){
    rtrOpaqueReceiver=(receiver.coverageTraits&RtrPointEdgeReceiver)!=0;
    rtrSolidMaskHit=(receiver.coverageTraits&RtrSolidMaskHit)!=0;
    rtrComplexCoverage=false;rtrUnresolvedCoverage=false;rtrMovingCoverage=false;rtrReceiverDx=0;rtrReceiverDy=0;
    rtrCoverageFiltering=RtrCoverageEnabled();
    float3 n=abs(receiver.geometricNormal);
    rtrGrassMaskReceiver=(receiver.coverageTraits&RtrCoverageTexturedMask)!=0 && n.y<1e-5 && all(abs(n.xz-.70710678)<1e-5);
    if(!rtrCoverageFiltering)return;
    RTR_TIME_BEGIN(diff,rtrTimingLane)
    float3 delta=receiver.position-g.cameraNear.xyz;float plane=dot(delta,receiver.geometricNormal);
    float3 normal=receiver.geometricNormal;
#if !defined(RTR_DISPLAY_RECEIVER)
    if(all(g.opticalViewport.xy>=g.grid.xy)&&any(g.opticalViewport.xy>g.grid.xy)){
        // Coarse taps integrate a whole lattice cell. Its edges sit half a
        // step on either side, not at the next centre. Keep the ordinary
        // one-sided 1x footprint and do not extrapolate through a horizon.
        float3 ax=RtrCameraDirection(center-float2(.5*pixelStep.x,0));
        float3 bx=RtrCameraDirection(center+float2(.5*pixelStep.x,0));
        float3 ay=RtrCameraDirection(center-float2(0,.5*pixelStep.y));
        float3 by=RtrCameraDirection(center+float2(0,.5*pixelStep.y));
        float na=dot(ax,normal),nb=dot(bx,normal);
        if(na*plane>0&&nb*plane>0&&min(abs(na),abs(nb))>1e-6)
            rtrReceiverDx=(bx*na-ax*nb)*(plane/(na*nb));
        else{
            float3 edge=RtrCameraDirection(center+float2(pixelStep.x,0));float d=dot(edge,normal);
            if(abs(d)>1e-6)rtrReceiverDx=edge*(plane/d)-delta;
        }
        na=dot(ay,normal);nb=dot(by,normal);
        if(na*plane>0&&nb*plane>0&&min(abs(na),abs(nb))>1e-6)
            rtrReceiverDy=(by*na-ay*nb)*(plane/(na*nb));
        else{
            float3 edge=RtrCameraDirection(center+float2(0,pixelStep.y));float d=dot(edge,normal);
            if(abs(d)>1e-6)rtrReceiverDy=edge*(plane/d)-delta;
        }
    }else
#endif
    {
        float3 dx=RtrCameraDirection(center+float2(pixelStep.x,0)),dy=RtrCameraDirection(center+float2(0,pixelStep.y));
        float nx=dot(dx,normal),ny=dot(dy,normal);
        rtrReceiverDx=abs(nx)>1e-6?dx*(plane/nx)-delta:0;rtrReceiverDy=abs(ny)>1e-6?dy*(plane/ny)-delta:0;
    }
    RTR_TIME_END(diff,RTR_DETAIL(CoverageDiff))
    // Even an opaque receiver needs its footprint for subsequent shadow casters.
    rtrMovingCoverage=(receiver.coverageTraits&RtrCoverageMoving)!=0;
    if((receiver.coverageTraits&RtrCoverageTexturedMask)==0)return;
    RTR_TIME_BEGIN(receiverMask,rtrTimingLane)
    InstanceData instance=t_Instances[receiver.instance];uint index=instance.firstGeometryIndex+receiver.geometry;
    RtrInstance data=t_InstanceAttributes[receiver.instance];
    GeometryData geometry=t_Geometry[index];RtrGeometryAttributes mapping=t_GeometryBaselines[index];
    MaterialConstants material=RtrMaterial(geometry,receiver.primitive,mapping);
    RayDesc ray;ray.Origin=g.cameraNear.xyz;ray.Direction=RtrNormalize(delta);ray.TMin=.001;ray.TMax=receiver.distance;
    RtrCandidateCoverage(ray,receiver.distance,0,data,instance,geometry,mapping,material,receiver.primitive,receiver.barycentrics);
    RTR_TIME_END(receiverMask,RTR_DETAIL(CoverageReceiverMask))
}
void RtrPrepareCoverage(RtrReceiver receiver,uint2 pixel){RtrPrepareCoverageAt(receiver,float2(pixel)+.5,1);}
float RtrDirectAlpha(bool valid,float opacity){
    if(!valid)return 0;
    if(!RtrCoverageEnabled())return opacity;
    // The caster needed correlated rays, but their lighting is now measured.
    // Keep it for a solid point this frame regardless of caster visit order.
    // A passing mask texel never certifies its neighbours or reusable coverage.
    if(rtrUnresolvedCoverage)return RtrDirectEvidenceAlpha(
        rtrOpaqueReceiver||rtrSolidMaskHit?RtrEvidenceCurrentOnly:RtrEvidenceUnresolved);
    return RtrDirectEvidenceAlpha(rtrComplexCoverage?RtrEvidenceIntegrated:
        (rtrMovingCoverage?RtrEvidenceCurrentOnly:RtrEvidenceOrdinary));
}
