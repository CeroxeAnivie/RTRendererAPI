#ifndef RTR_WORLD_SHADING_SHARED_HLSLI
#define RTR_WORLD_SHADING_SHARED_HLSLI

struct RtrWorldLayer {
    uint4 ids; // native instance, local geometry, primitive, reverse device z
    float2 bary;
    float coverage;
    uint next;
};
struct RtrWorldParameters {float4 fogColor;uint4 view;column_major float4x4 viewProjection;float4 origin;};
ConstantBuffer<RtrWorldParameters> world : register(b0,space5);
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
struct RtrWorldEvidence {
    uint4 ownerFlags;
    float4 direct;    // gain.rgb, signed directional edge class plus confidence
    float4 indirect;  // unit-albedo RGB, validity independent of its value
    float4 specular;  // directional and reflected radiance, not premultiplied
    float4 support;   // normal.xyz, support radius in world units
};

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
RtrWorldEvidence RtrWorldEvaluate(RtrReceiver r,uint2 pixel,bool fullPixel){
    // Receiver and caster footprints serve different purposes. Keep a small
    // display footprint for a strict recovery; the regular worker integrates
    // correlated caster coverage over the actual coarse-grid footprint.
    RTR_TIME_BEGIN(worldEval,rtrTimingLane)
    RTR_TIME_BEGIN(worldCov,rtrTimingLane)
    RtrSetSourcePixel(RtrWorldCell(pixel));
    RtrPrepareCoverageAt(r,RtrWorldLightingPosition(pixel),fullPixel?float2(g.grid.xy)/world.view.xy:float2(1,1));
    RTR_TIME_END(worldCov,WorldCoverage)
#ifdef RTR_WORLD_AUDIT
    AuditSum(9,1);AuditSum(10,uint(fullPixel));
    AuditF(20,float4(rtrReceiverDx,rtrCoverageFiltering));AuditF(21,float4(rtrReceiverDy,fullPixel));
    if(!rtrCoverageFiltering)AuditSum(11,1);
    if(length(rtrReceiverDx)+length(rtrReceiverDy)==0)AuditSum(12,1);
    AuditWave(192,true);
#endif
#ifdef RTR_WORLD_RECEIVER
    rtrWorldSunConfidence=0;
    rtrWorldRefineDirectional=!fullPixel&&dot(r.geometricNormal,r.geometricNormal)>0&&
        max(length(rtrReceiverDx),length(rtrReceiverDy))>g.gi.z;
#endif
    float3 direct,indirect;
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
    RtrEvaluateReceiver(r,direct,indirect);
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

// Eligibility is independent of the packet's current validity. Do not extend
// support over alpha-tested geometry, mapped normals, or optical interfaces.
bool RtrWorldCanShare(RtrReceiver r){
    if(r.opacity!=1||r.transmission!=0||r.reliefTexture>=0||r.porosity>=0||
        (r.coverageTraits&RtrPointEdgeReceiver)==0||dot(r.normal,r.geometricNormal)<.99999)return false;
    uint geometry=t_Instances[r.instance].firstGeometryIndex+r.geometry;
    RtrGeometryAttributes mapping=t_GeometryBaselines[geometry];
    MaterialConstants material=RtrMaterial(t_Geometry[geometry],r.primitive,mapping);
    return (material.flags&(MaterialFlags_UseNormalTexture|MaterialFlags_UseMetalRoughOrSpecularTexture|
        MaterialFlags_UseTransmissionTexture|MaterialFlags_UseOpacityTexture))==0;
}

#endif
