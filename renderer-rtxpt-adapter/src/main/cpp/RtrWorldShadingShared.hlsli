#ifndef RTR_WORLD_SHADING_SHARED_HLSLI
#define RTR_WORLD_SHADING_SHARED_HLSLI

struct RtrWorldLayer {
    uint4 ids; // native instance, local geometry, primitive, reverse device z
    float2 bary;
    float coverage;
    uint next;
};
#include "RtrWorldParameters.hlsli"
#ifdef RTR_WORLD_TRIAL
uint WorldTrial(){return uint(world.origin.w);}
#endif
Texture2D<uint4> t_WorldIds : register(t0,space5);
Texture2D<float2> t_WorldBary : register(t1,space5);
Texture2D<uint> t_WorldHeads : register(t2,space5);
StructuredBuffer<RtrWorldLayer> t_WorldLayers : register(t3,space5);
StructuredBuffer<uint> t_WorldDrawMask : register(t4,space5);

static const uint RtrWorldNull=0xffffffffu;
static const uint RtrWorldOverflow=0xfffffffeu;
static const uint RtrWorldDirect=1u,RtrWorldIndirect=2u,RtrWorldSpecular=4u;
static const uint RtrWorldCurrent=8u,RtrWorldSupport=16u,RtrWorldOpaque=32u;
// Flags[31:16] are a row-major 4x4 connected footprint, [11:8] its
// representative. Never read bank 1 unless bank 0 advertises it this frame.
static const uint RtrWorldSubset=64u,RtrWorldExtra=128u,RtrWorldJoinedEdge=4096u;
// A solid point on cutout geometry may represent nearby certified points,
// never a continuous footprint, interpolation neighbour or diagonal bridge.
static const uint RtrWorldBaseOnly=8192u;
// Primary header only. Presence belongs to the raster centre, not to the
// joined sheet, the second bank, or a neighbouring interpolation source.
static const uint RtrWorldFluxPresent=16384u;
#ifdef RTR_PAGE_PIPELINE
// One optional third bank slot per 2x2 block of *cells*. Ownership is
// advertised by exactly one primary header, never inferred from the address.
static const uint RtrWorldSpare=32768u;
uint RtrSpareIndex(uint2 cell){return 2*g.grid.x*g.grid.y+(cell.y/2)*((g.grid.x+1)/2)+cell.x/2;}
#endif
bool RtrWorldHasFlux(){return (world.bounceReady.w&4u)!=0;}
struct RtrWorldEvidence {
#ifdef RTR_PAGE_PIPELINE
    uint3 responsePair;
#endif
#ifdef RTR_BATCH_NATIVE
    uint basis;       // optional compact host-light basis, never a colour
#endif
    uint4 ownerFlags;
    float4 direct;    // gain.rgb, edge class/confidence (BaseOnly: texel anchor)
    float4 indirect;  // unit-albedo RGB, validity independent of its value
    float4 specular;  // directional and reflected radiance, not premultiplied
    float4 support;   // normal.xyz, support radius in world units
};
#ifdef RTR_DISPLAY_TILE
// Re-evaluate the host lookup with this fragment's own coordinates. Only
// diffuse compact packets with independently valid support can supply it.
bool RtrRebaseDiffuse(RtrReceiver r,inout RtrWorldEvidence e){
#ifdef RTR_PAGE_PIPELINE
    if((e.responsePair.x&0x80000000u)==0||any(e.specular.rgb!=0)||r.transmission!=0||
       r.scattering!=0||r.diffuseWeight<=0||(e.ownerFlags.w&RtrWorldDirect)==0)return false;
    float3 local=f16tof32(e.responsePair&0x7fffu);
    if((e.responsePair.x&32768u)==0)local=max(r.baseline.x,local);
    float3 loss=f16tof32((e.responsePair>>16)&0x7fffu);
    float3 sky=r.baseline.y*(1-saturate((1-r.baseline.x)*loss));
#else
    if((world.bounceReady.w&32u)==0||(e.basis&0x80000000u)==0||
       (e.ownerFlags.w&RtrWorldDirect)==0||r.scattering!=0||r.diffuseWeight<=0||
       !RtrCompactWorld()||any(e.specular.rgb!=0)||r.transmission!=0)return false;
    float3 local=float3(e.basis&127u,(e.basis>>7)&127u,(e.basis>>14)&127u)/127.;
    if((e.basis&0x40000000u)==0)local=max(r.baseline.x,local);
    float loss=float((e.basis>>21)&511u)/255.5;
    float3 sky=r.baseline.y*(1-saturate((1-r.baseline.x)*loss));
#endif
    float3 base=g.style.moonAndMode.w==4?RtrVertexBaselineResponse(r):RtrHostResponseSampleRgb(r.baseline);
    float3 gain;
    [unroll]for(uint i=0;i<3;i++){
        float value=RtrHostResponseSample(i,float2(local[i],sky[i]));
        gain[i]=base[i]>0?value/base[i]:1;
    }
    if(!all(isfinite(gain)))return false;
    e.direct.rgb=clamp(lerp(1,gain,saturate(r.visibility)*(1-saturate(r.fog))),g.style.limits.x,g.style.limits.y);
    return true;
}
#endif
// Compact mode has no transmitted diffuse plane. Reuse its lanes for the
// encoded gain while keeping all ownership, anchor and support bits lossless.
uint RtrPacketStart(uint index){return index*(RtrCompactWorld()?4u:5u);}
uint RtrPackResponse(float3 gain){
    float3 code=lerp(gain*128,128+log2(max(1.,gain))*(127./log2(255.)),step(1.,gain));
    uint3 rgb=uint3(round(clamp(code,0,255)));
    return rgb.x|(rgb.y<<8)|(rgb.z<<16);
}
float3 RtrUnpackResponse(uint word){
    float3 code=float3(word&255,(word>>8)&255,(word>>16)&255);
    return lerp(code/128.,exp2((code-128)*(log2(255.)/127.)),step(128.,code));
}

uint2 RtrWorldCell(uint2 pixel){return ((2u*pixel+1u)*g.grid.xy)/(2u*world.view.xy);}
uint2 RtrWorldCenter(uint2 cell){return ((2u*cell+1u)*world.view.xy)/(2u*g.grid.xy);}
uint2 RtrWorldCellBegin(uint2 cell){return (2u*cell*world.view.xy+g.grid.xy-1u)/(2u*g.grid.xy);}
uint RtrWorldEvidenceIndex(uint2 cell){return cell.x+g.grid.x*cell.y;}
uint RtrWorldBit(uint2 offset){return 1u<<(offset.x+4*offset.y);}
uint2 RtrWorldOffset(uint lane){return uint2(lane&3u,lane>>2);}
uint RtrWorldLinked(uint mask,uint root){
    uint reached=root&mask;
    [loop]for(uint i=0;i<15;++i){
        uint next=mask&(reached|((reached&0x7777u)<<1)|((reached&0xeeeeu)>>1)|(reached<<4)|(reached>>4));
        if(next==reached)break;
        reached=next;
    }
    return reached;
}
bool RtrWorldSecondBank(){
    return g.grid.x*g.grid.y<=world.view.x*world.view.y/2&&all(world.view.xy<=4*g.grid.xy);
}
float2 RtrWorldLightingPosition(uint2 pixel){return (float2(pixel)+.5)*float2(g.grid.xy)/world.view.xy;}
float4 RtrWorldClip(float3 position){return mul(world.viewProjection,float4(position-world.origin.xyz,1));}
float3 RtrWorldCameraRay(float2 displayPosition){
    float2 ndc=displayPosition/float2(world.view.xy)*float2(2,-2)+float2(-1,1);
    const float3 x=world.viewProjection[0].xyz,w=world.viewProjection[3].xyz;
    const float3 y=world.viewProjection[1].xyz;
    const float3 ray=cross(x-ndc.x*w,y-ndc.y*w);
    return RtrNormalize(dot(ray,w)>=0?ray:-ray);
}

bool RtrWorldIdLess(uint3 a,uint3 b){
    return a.x!=b.x?a.x<b.x:a.y!=b.y?a.y<b.y:a.z<b.z;
}
bool RtrWorldLater(RtrWorldLayer a,RtrWorldLayer b){
    return a.ids.w<b.ids.w||(a.ids.w==b.ids.w&&RtrWorldIdLess(b.ids.xyz,a.ids.xyz));
}
RtrWorldLayer RtrWorldOpaqueLayer(uint2 pixel){
    RtrWorldLayer s=(RtrWorldLayer)0;
    s.ids=t_WorldIds[pixel];s.bary=t_WorldBary[pixel];s.coverage=1;
    return s;
}
bool RtrWorldInverse(uint instance,out float3x4 w){
    w=(float3x4)0;
    float3x3 a=(float3x3)t_Instances[instance].transform;
    float3 i=cross(a[1],a[2]),j=cross(a[2],a[0]),k=cross(a[0],a[1]);
    float det=dot(a[0],i);
    if(!isfinite(det)||abs(det)<=1e-20)return false;
    float3x3 inv=transpose(float3x3(i,j,k))/det;
    w=float3x4(float4(inv[0],0),float4(inv[1],0),float4(inv[2],0));
    return true;
}
bool RtrWorldLoad(RtrWorldLayer layer,float3 direction,out RtrReceiver receiver){
    receiver=(RtrReceiver)0;
#ifdef RTR_WORLD_AUDIT
    AuditSum(2,1);AuditU(7,layer.ids);AuditU(8,uint4(asuint(layer.bary),asuint(layer.coverage),layer.next));
    AuditF(9,float4(direction,0));
    if(layer.ids.x==RtrWorldNull)AuditSum(3,1);
    if(!all(isfinite(layer.bary))||any(layer.bary<-.0001)||layer.bary.x+layer.bary.y>1.0001)AuditSum(4,1);
    if(layer.ids.w>asuint(1.f))AuditSum(5,1);
#endif
    // The producer issues rows directly from the same scene tables. Never
    // treat a background marker, unloaded slot, or malformed interpolation as a hit.
    if(layer.ids.x==RtrWorldNull||!all(isfinite(layer.bary))||any(layer.bary<-.0001)||
            layer.bary.x+layer.bary.y>1.0001||layer.ids.w>asuint(1.0f))return false;
    float3x4 w;
#ifdef RTR_WORLD_AUDIT
    RTR_TIME_BEGIN(invTime,rtrTimingLane)
    bool inverseOK=RtrWorldInverse(layer.ids.x,w);
    RTR_TIME_END(invTime,WorldInverse)
    if(!inverseOK){
#else
    if(!RtrWorldInverse(layer.ids.x,w)){
#endif
#ifdef RTR_WORLD_AUDIT
        AuditSum(6,1);
#endif
        return false;
    }
    // Distance is reconstructed from the same world triangle and native barycentrics.
    // Do not unproject reversed device depth with an unrelated RT clip matrix.
#ifdef RTR_WORLD_AUDIT
    auditPrimary=true;
#endif
    receiver=RtrLoad(layer.ids.x,layer.ids.y,layer.ids.z,layer.bary,g.cameraNear.xyz,direction,0,w,false,true);
#ifdef RTR_WORLD_AUDIT
    auditPrimary=false;
    if(!isfinite(receiver.distance)||receiver.distance<=0)AuditSum(7,1);
    if(!(dot(receiver.position-g.cameraNear.xyz,direction)>0))AuditSum(8,1);
#endif
    return isfinite(receiver.distance)&&receiver.distance>0&&dot(receiver.position-g.cameraNear.xyz,direction)>0;
}

float3 RtrWorldFinite(float3 color,float fallback){
    return float3(isfinite(color.x)?clamp(color.x,0,65504):fallback,
        isfinite(color.y)?clamp(color.y,0,65504):fallback,isfinite(color.z)?clamp(color.z,0,65504):fallback);
}
RtrWorldEvidence RtrWorldEvaluate(RtrReceiver r,uint2 pixel,bool fullPixel,uint retain=0,float3 retainedSignal=float3(0,0,0)){
    // Receiver and caster footprints serve different purposes. Keep a small
    // display footprint for a strict recovery; the regular worker integrates
    // correlated caster coverage over the actual coarse-grid footprint.
    RTR_TIME_BEGIN(worldEval,rtrTimingLane)
    RtrBatchWave(10);
    RTR_TIME_BEGIN(worldCov,rtrTimingLane)
    RtrSetSourcePixel(RtrWorldCell(pixel));
    RtrPrepareCoverageAt(r,RtrWorldLightingPosition(pixel),fullPixel?float2(g.grid.xy)/world.view.xy:float2(1,1));
    RTR_TIME_END(worldCov,WorldCoverage)
#ifdef RTR_WORLD_AUDIT
    ++auditIntegrations;AuditSum(9,1);AuditSum(10,uint(fullPixel));
    AuditDetail(1,uint4(pixel,fullPixel,auditIntegrations));
    AuditF(20,float4(rtrReceiverDx,rtrCoverageFiltering));AuditF(21,float4(rtrReceiverDy,fullPixel));
    if(!rtrCoverageFiltering)AuditSum(11,1);
    if(length(rtrReceiverDx)+length(rtrReceiverDy)==0)AuditSum(12,1);
    AuditWave(192,true);
#endif
#ifdef RTR_WORLD_RECEIVER
    rtrWorldSunConfidence=0;
    rtrWorldPartialShadow=false;
    rtrWorldRefineDirectional=(uint(world.minerals.w)&4u)!=0&&!fullPixel&&dot(r.geometricNormal,r.geometricNormal)>0&&
        max(length(rtrReceiverDx),length(rtrReceiverDy))>g.gi.z;
#ifdef RTR_GRID_BATCH
    // H drops only the extra offset tap on coarse, fully supported cells.
    // The centre footprint, its correlated alpha rays and all point samples
    // keep the original visibility evaluation.
    if((world.bounceReady.w&512u)!=0)rtrWorldRefineDirectional=false;
#endif
#endif
    float3 direct,indirect;
#ifdef RTR_BATCH_NATIVE
    rtrWallAxis=3;rtrWorldDiffuseBasis=0;
#if defined(RTR_PAGE_PIPELINE) && defined(RTR_GRID_BATCH)
    rtrResponsePair=0;
#endif
#endif
    RTR_TIME_BEGIN(worldIntegrator,rtrTimingLane)
#ifdef RTR_WORLD_TRIAL
    // Only a single opaque receiver owns a replay list; layered, submerged
    // and optical paths are always evaluated normally.
    uint listBase=0;
    if((WorldTrial()==13||WorldTrial()==3)&&t_WorldHeads[pixel]==RtrWorldNull&&
            ((g.grid.z&64u)==0||g.cameraMediumSlots.x==0||g.cameraMediumSlots.x==RtrWorldNull)){
        listBase=64+64*(pixel.y*world.view.x+pixel.x);trialList=listBase;trialCount=0;
    }
#endif
#ifdef RTR_WORLD_AUDIT
    auditReceiverQuery=true;
#endif
    RtrEvaluateReceiver(r,direct,indirect,retain,retainedSignal);
#ifdef RTR_WORLD_AUDIT
    auditReceiverQuery=false;
#endif
#ifdef RTR_WORLD_TRIAL
    if(listBase&&WorldTrial()==13){
        u_Work.Store(listBase,trialCount);
        u_Work.Store3(listBase+52,asuint(direct));
    }
    if(listBase&&WorldTrial()==3){
        bool mismatch=any(u_Work.Load3(listBase+52)!=asuint(direct));
        uint n=WaveActiveCountBits(mismatch),longList=WaveActiveCountBits(u_Work.Load(listBase)>12);
        if(WaveIsFirstLane()){uint old;if(n)u_Work.InterlockedAdd(0,n,old);if(longList)u_Work.InterlockedAdd(4,longList,old);}
    }
#endif
    RTR_TIME_END(worldIntegrator,WorldIntegrate)
    RtrWorldEvidence e=(RtrWorldEvidence)0;
#ifdef RTR_GRID_BATCH
    e.basis=rtrWorldDiffuseBasis;
#ifdef RTR_PAGE_PIPELINE
    e.responsePair=rtrResponsePair;
#endif
#endif
    e.ownerFlags=uint4(r.instance,r.geometry,r.primitive,RtrWorldCurrent|
        (((g.grid.z&1u)!=0&&all(isfinite(direct)))?RtrWorldDirect:0u)|
        (((g.grid.z&2u)!=0&&all(isfinite(indirect)))?RtrWorldIndirect:0u)|
        (((g.grid.z&16u)!=0&&all(isfinite(rtrDirectionalSpecular)))?RtrWorldSpecular:0u));
    e.direct=float4(RtrWorldFinite(direct,1),rtrSunClass);
    e.indirect=float4(RtrWorldFinite(indirect,0),0);
    e.specular=float4(RtrWorldFinite(rtrDirectionalSpecular,0),0);
#ifdef RTR_WORLD_RECEIVER
    e.direct.w=2*rtrSunClass+rtrWorldSunConfidence;
#endif
    RTR_TIME_END(worldEval,WorldEvaluate)
#ifdef RTR_WORLD_AUDIT
    AuditU(22,e.ownerFlags);AuditF(23,e.direct);AuditF(24,e.indirect);AuditF(25,e.specular);
    AuditF(26,float4(r.albedo,r.diffuseWeight));AuditF(27,float4(r.roughness,r.metalness,r.scattering,r.reliefDepth));
    if(!all(isfinite(direct))||!all(isfinite(indirect))||!all(isfinite(rtrDirectionalSpecular)))AuditSum(13,1);
#endif
    return e;
}

// The normal slot also transports display-only finish/coat detail. RtrLoad
// bypasses RtrMappedNormal for policy 16; policy 8 still owns real relief.
// Use the resolved per-primitive policy, never the mesh's default policy.
bool RtrWorldLightingNormal(uint flags,uint policy){
    return (flags&MaterialFlags_UseNormalTexture)!=0&&(policy&24u)!=16u;
}
bool RtrWorldLightingMaps(uint flags,uint policy){
    return RtrWorldLightingNormal(flags,policy)||(flags&(MaterialFlags_UseMetalRoughOrSpecularTexture|
        MaterialFlags_UseTransmissionTexture|MaterialFlags_UseOpacityTexture))!=0;
}
// Eligibility is independent of the packet's current validity. Do not extend
// support over alpha-tested geometry, mapped normals, or optical interfaces.
bool RtrWorldCanShare(RtrReceiver r){
    if(r.opacity!=1||r.transmission!=0||r.reliefTexture>=0||r.porosity>=0||
        (r.coverageTraits&RtrPointEdgeReceiver)==0||dot(r.normal,r.geometricNormal)<.99999)return false;
    uint geometry=t_Instances[r.instance].firstGeometryIndex+r.geometry;
    RtrGeometryAttributes mapping=t_GeometryBaselines[geometry];
    MaterialConstants material=RtrMaterial(t_Geometry[geometry],r.primitive,mapping);
    return !RtrWorldLightingMaps(material.flags,mapping.normalPolicy);
}

// The raster winner already proves solid coverage at this sample. Require
// the original alpha, corners, stationary instance and simple material too.
// Mip zero is the exact level used by RtrWorldCoverage and RtrLoad.
bool RtrWorldMaskAnchor(RtrReceiver r,out uint2 anchor,out int textureIndex,out bool linearFilter){
    anchor=0;textureIndex=-1;linearFilter=false;
    if((r.coverageTraits&RtrSolidMaskHit)==0||r.opacity!=1||r.visibility!=1||r.transmission!=0||
        r.reliefTexture>=0||r.porosity>=0||!(dot(r.normal,r.geometricNormal)>.99999)||g.fogControl.z>0)return false;
    RtrInstance inst=t_InstanceAttributes[r.instance];
    if(inst.rolesVisibility.w!=0||inst.surfaceVisibility.x!=1)return false;
    uint gi=t_Instances[r.instance].firstGeometryIndex+r.geometry;
    RtrGeometryAttributes attrs=t_GeometryBaselines[gi];
    if(r.primitive>=attrs.triangles||attrs.maskedOpacity!=1)return false;
    MaterialConstants m=RtrMaterial(t_Geometry[gi],r.primitive,attrs);
    if(m.domain!=MaterialDomain_AlphaTested||m.transmissionFactor!=0||
        RtrWorldLightingMaps(m.flags,attrs.normalPolicy)||
        (m.flags&MaterialFlags_UseBaseOrDiffuseTexture)==0||m.baseOrDiffuseTextureIndex<0)return false;
    textureIndex=m.baseOrDiffuseTextureIndex;linearFilter=(attrs.basePolicy&4)==0;
    uint w,h,levels;t_Textures[NonUniformResourceIndex(textureIndex)].GetDimensions(0,w,h,levels);
    float2 texel=r.uv*float2(w,h)-(linearFilter?.5:0);
    if(!all(isfinite(texel))||any(texel<0)||any(texel>=float2(w,h)-(linearFilter?1:0))||max(w,h)>16384)return false;
    anchor=uint2(texel);return true;
}

bool RtrWorldMaskBridge(RtrReceiver r,uint packed){
    uint2 texel;int textureIndex;bool linearFilter;
    if(!RtrWorldMaskAnchor(r,texel,textureIndex,linearFilter))return false;
    uint2 center=uint2(packed&16383u,(packed>>14)&16383u);
    uint2 lo=min(texel,center),hi=max(texel,center)+uint(linearFilter);
    // A long or wrapped interval is deliberately unresolved. Inspect the
    // entire UV rectangle (including both linear-filter footprints), not
    // interpolated alpha or only the two endpoints.
    if(any(hi-lo>2u))return false;
    [loop]for(uint y=lo.y;y<=hi.y;++y)[loop]for(uint x=lo.x;x<=hi.x;++x)
        if(t_Textures[NonUniformResourceIndex(textureIndex)].Load(int3(x,y,0)).a!=1)return false;
    return true;
}

#endif
