// Standalone receiver/direct/one-bounce plan. It shares the resident Donut TLAS
// and assets; no full path-tracer, beauty, guide, bloom or present target is used.
// Donut uploads InstanceData transforms as three consecutive float4 rows.
// Keep their structured-buffer layout identical in native, host and SDK shaders.
#pragma pack_matrix(row_major)
#include <donut/shaders/bindless.h>
#include <donut/shaders/packing.hlsli>
#include "PathTracer/BSDFs/Fresnel.hlsli"
#include "RtrNativeLightingStyle.hlsli"

struct RtrSource {float4 position,direction,color,extent,cone,identity;};
struct RtrNode {float4 lower,left,upper,right;};
struct RtrInstance {float4 rolesVisibility;float4 baseline;row_major float3x4 explicitPrevious;float4 surfaceVisibility;};
struct RtrVertexAttributes {float2 baseline;uint color;uint reserved;};
struct RtrGeometryAttributes {uint offset,triangles,basePolicy,normalPolicy,ormPolicy,emissivePolicy;float maskedOpacity;uint surfaceSelector;};
struct RtrSurfaceMaterial {MaterialConstants material;uint4 policies;float maskedOpacity,indexOfRefraction;float3 extinction;uint mediumPriorityPlusOne,alphaTestSource;};
struct RtrAnalytic {float4 position,direction,color,cone;};
struct RtrNativeConstants
{
    row_major float4x4 inverseClip;
    row_major float4x4 cameraToWorld;
    float4 cameraNear;
    float4 farJitter; // far NDC, jitter NDC xy, reserved
    uint4 grid; // width,height,output mask,GI sample count
    float4 sun; // toward source, daylight weight
    float4 sunColor;
    float4 moon; // toward source, moonlight weight
    float4 gi; // distance,intensity,epsilon,reserved
    RtrLightingStyle style;
    uint4 publication; // app-data bytes, generation low/high, flags
    uint4 clock; // time nanos low/high, whole seconds modulo 65536, fractional second as float bits
    float4 fogRanges; // spherical start/end, cylindrical start/end
    float4 fogControl; // opacity, tangent of sun angular radius, surface wetness, sky luminance
    float4 skyOcclusion; // diffuse obscurance strength/reach; zw: optical sky RG, or store mask/packed origin in regional PSOs only
    float4 wetFilmResponse; // roughness transition start/end, wet-film reflection scale
    uint4 cameraMediumSlots; // 0 = unspecified; UINT_MAX = no volume; otherwise instance index + 1
    uint4 opticalViewport; // exact viewport width/height; zw are pass-specific refinement capacities
#ifdef RTR_NATIVE_EXTERIOR_MEDIUM
    float4 exteriorMedium; // Only the optical pass consumes the optional constant-buffer tail.
#endif
};
ConstantBuffer<RtrNativeConstants> g : register(b0);
RaytracingAccelerationStructure t_Scene : register(t0);
StructuredBuffer<InstanceData> t_Instances : register(t1);
StructuredBuffer<GeometryData> t_Geometry : register(t2);
StructuredBuffer<MaterialConstants> t_Materials : register(t3);
StructuredBuffer<RtrSource> t_Sources : register(t4);
StructuredBuffer<RtrNode> t_SourceTree : register(t5);
StructuredBuffer<RtrInstance> t_InstanceAttributes : register(t6);
StructuredBuffer<RtrVertexAttributes> t_Baselines : register(t7);
StructuredBuffer<RtrGeometryAttributes> t_GeometryBaselines : register(t8);
ByteAddressBuffer t_Application : register(t9);
StructuredBuffer<float2> t_BaselineLookup : register(t10); // baseline float2[256], packed host-response RGB[256]
StructuredBuffer<RtrAnalytic> t_Analytic : register(t11); // resident lights followed by their exact support tree
StructuredBuffer<RtrSurfaceMaterial> t_SurfaceMaterials : register(t12);
StructuredBuffer<uint> t_SurfaceIndices : register(t13);
ByteAddressBuffer t_Buffers[] : register(t0,space1);
Texture2D<float4> t_Textures[] : register(t0,space2);
SamplerState s_Material : register(s0);
#ifdef RTR_WORLD_INDEXED_SAMPLERS
// The native world layout binds all eight policy descriptors consecutively.
// Select per hit rather than expanding every material lookup eight times.
SamplerState s_Policies[8] : register(s1);
#define s_TexturePolicy2 s_Policies[2]
#define s_TexturePolicy3 s_Policies[3]
#else
SamplerState s_TexturePolicy0 : register(s1);
SamplerState s_TexturePolicy1 : register(s2);
SamplerState s_TexturePolicy2 : register(s3);
SamplerState s_TexturePolicy3 : register(s4);
SamplerState s_TexturePolicy4 : register(s5);
SamplerState s_TexturePolicy5 : register(s6);
SamplerState s_TexturePolicy6 : register(s7);
SamplerState s_TexturePolicy7 : register(s8);
#endif
RWTexture2D<float4> u_Direct : register(u0);
#ifdef RTR_PHOTON_X
static bool rtrFollowPhoton=false;
static uint rtrPhotonCursor=0;
static uint rtrPhotonRow=0;
static uint rtrPhotonOverflow=0;
static uint rtrPhotonSample=0;
uint2 RtrPhotonAddress(uint local){uint index=rtrPhotonRow*RTR_PHOTON_CELL_CAPACITY+local;return uint2(index%RTR_PHOTON_TRACE_WIDTH,index/RTR_PHOTON_TRACE_WIDTH);}
void RtrPhotonWrite(uint local,float4 value){u_Direct[RtrPhotonAddress(local)]=value;}
void RtrPhoton(uint event,float3 value){
    if(!rtrFollowPhoton)return;
    // Each selected pixel owns one isolated linear segment; reserve its final two texels
    // for an explicit truncation marker and a terminal gain record.
    if(rtrPhotonCursor<RTR_PHOTON_CELL_CAPACITY-2)
        RtrPhotonWrite(rtrPhotonCursor++,float4(value,event));
    else{
        ++rtrPhotonOverflow;
        RtrPhotonWrite(RTR_PHOTON_CELL_CAPACITY-2,float4(rtrPhotonOverflow,event,0,98));
    }
}
void RtrPhotonEnd(float3 gain){
    if(!rtrFollowPhoton)return;
    uint local=rtrPhotonOverflow==0?rtrPhotonCursor:RTR_PHOTON_CELL_CAPACITY-1;
    RtrPhotonWrite(local,float4(gain,99));
}
#else
#define RtrPhoton(event,value)
#define RtrPhotonEnd(gain)
#endif
RWTexture2D<float4> u_Indirect : register(u1);
RWTexture2D<float4> u_Geometry : register(u2);
RWTexture2D<uint4> u_Identity : register(u3);
RWByteAddressBuffer u_Work : register(u4);
#if RTR_SCHEDULE_LEDGER
// Isolated accounting PSO only. Off in every regular pipeline.
void RtrBatchSum(uint word,uint value){
    uint total=WaveActiveSum(value);
    if(WaveIsFirstLane()){uint old;u_Work.InterlockedAdd(4*word,total,old);}
}
void RtrBatchWave(uint word){
    uint active=WaveActiveCountBits(true);
    if(WaveIsFirstLane()){
        uint old;u_Work.InterlockedAdd(4*word,active,old);
        u_Work.InterlockedAdd(4*(word+1),WaveGetLaneCount(),old);
#ifdef RTR_PAGE_PIPELINE
#if defined(RTR_GRID_BATCH)
        const uint stageBase=32;
#elif defined(RTR_PAGE_ORDINARY)
        const uint stageBase=36;
#elif defined(RTR_PAGE_LAYERED)
        const uint stageBase=40;
#else
        const uint stageBase=44;
#endif
        uint at=4*(stageBase+word-10);
        u_Work.InterlockedAdd(at,active,old);u_Work.InterlockedAdd(at+4,WaveGetLaneCount(),old);
#endif
    }
}
#else
#define RtrBatchSum(word,value)
#define RtrBatchWave(word)
#endif
#include "RtrInternalGpuTiming.hlsli"
#ifdef RTR_WORLD_TRIAL
uint WorldTrial();
static uint trialList=0,trialCount=0;
#endif
#ifdef RTR_WORLD_AUDIT
#include "RtrWorldAudit.hlsli"
#endif
#ifdef RTR_SECONDARY_GRASS_GAIN
#define RTR_DETAIL(stage) Edge##stage
#else
#define RTR_DETAIL(stage) Lighting##stage
#endif
RWTexture2D<float4> u_DirectionalSpecular : register(u12);
RWTexture2D<float4> u_SunEvidence : register(u13);
RWTexture2D<float> u_ReliefDepth : register(u25);

// Adapter-owned slot metadata: clamp U, clamp V, nearest. Material flags stay upstream-owned.
float4 RtrSampleTexture(int textureIndex,float2 uv,uint policy){
#ifdef RTR_WORLD_AUDIT
    ++auditTex;
#endif
#ifdef RTR_PHOTON_X
    if(rtrFollowPhoton){
        uint width,height,levels;
        t_Textures[NonUniformResourceIndex(textureIndex)].GetDimensions(0,width,height,levels);
        RtrPhoton(136,float3(textureIndex,policy,0)); // explicit SampleLevel below
        RtrPhoton(137,float3(width,height,levels));
        RtrPhoton(138,float3(uv,0));
    }
#endif
#ifdef RTR_WORLD_INDEXED_SAMPLERS
    return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_Policies[NonUniformResourceIndex(policy&7u)],uv,0);
#else
    switch(policy&7){
        case 0:return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_TexturePolicy0,uv,0);
        case 1:return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_TexturePolicy1,uv,0);
        case 2:return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_TexturePolicy2,uv,0);
        case 3:return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_TexturePolicy3,uv,0);
        case 4:return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_TexturePolicy4,uv,0);
        case 5:return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_TexturePolicy5,uv,0);
        case 6:return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_TexturePolicy6,uv,0);
        default:return t_Textures[NonUniformResourceIndex(textureIndex)].SampleLevel(s_TexturePolicy7,uv,0);
    }
#endif
}

float RtrHostResponseValue(uint channel,uint local,uint sky)
{
    uint scalar=(sky*16+local)*3+channel;float2 packed=t_BaselineLookup[256+scalar/2];
    return (scalar&1)!=0?packed.y:packed.x;
}
float RtrHostResponseSample(uint channel,float2 levels)
{
    float2 p=saturate(levels)*15;uint2 lo=uint2(p),hi=min(lo+1,15);float2 f=frac(p);
    return lerp(lerp(RtrHostResponseValue(channel,lo.x,lo.y),RtrHostResponseValue(channel,hi.x,lo.y),f.x),
        lerp(RtrHostResponseValue(channel,lo.x,hi.y),RtrHostResponseValue(channel,hi.x,hi.y),f.x),f.y);
}
float3 RtrHostResponseRgb(uint2 index)
{
    uint scalar=(index.y*16+index.x)*3;
    float2 a=t_BaselineLookup[256+scalar/2],b=t_BaselineLookup[257+scalar/2];
    return (scalar&1)!=0?float3(a.y,b):float3(a,b.x);
}
float3 RtrHostResponseSampleRgb(float2 levels)
{
    float2 p=saturate(levels)*15;uint2 lo=uint2(p),hi=min(lo+1,15);float2 f=frac(p);
    return lerp(lerp(RtrHostResponseRgb(lo),RtrHostResponseRgb(uint2(hi.x,lo.y)),f.x),
        lerp(RtrHostResponseRgb(uint2(lo.x,hi.y)),RtrHostResponseRgb(hi),f.x),f.y);
}

static const uint RtrCoverageMoving = 1u;
static const uint RtrCoverageTexturedMask = 2u;
static const uint RtrPointEdgeReceiver = 8u;
// The accepted point is solid, not necessarily the surrounding footprint.
static const uint RtrSolidMaskHit = 32u;
#ifdef RTR_WORLD_RECEIVER
static bool rtrWorldPartialShadow=false;
#ifdef RTR_BATCH_NATIVE
#include "RtrWorldParameters.hlsli"
// Private to a single evaluation, cleared before each receiver.
static uint rtrWorldDiffuseBasis=0;
#if defined(RTR_PAGE_PIPELINE) && defined(RTR_GRID_BATCH)
static uint3 rtrResponsePair=0;
#endif
#endif
#endif
#ifdef RTR_RECEIVER_LATTICE
static bool rtrNonSolidCaster;
#endif
#ifdef RTR_SECONDARY_GRASS_GAIN
static const uint RtrGrassGainMaterial = 16u;
#endif
#include "RtrPointReceiverCoverage.hlsli"
struct RtrReceiver
{
    float3 position,normal,geometricNormal,albedo,specularF0;
#ifdef RTR_DIRECT_ONLY
    float3 vertexResponse;
#endif
    float2 uv,baseline,barycentrics;
    float opacity,diffuseWeight,distance,visibility,fog,roughness,metalness,transmission;
    float porosity,scattering;
    float3 reliefU,reliefV;
    float reliefDepth;
    int reliefTexture;
#ifdef RTR_WORLD_RECEIVER
    float labOcclusion,labCavity,labFade;
    uint labCode;
    bool labRepeat;
#ifdef RTR_WORLD_OPTICAL_LIBRARY
    float3 finish;
    float coat,phosphor,mineral,skyLevel;
#endif
#endif
    uint instance,geometry,primitive,coverageTraits;
};
float3 RtrNormalize(float3 v){return v*rsqrt(max(dot(v,v),1e-30));}
float RtrFalloff(float value,float exponent){
    // A select can evaluate pow even for the common linear/quadratic cases.
    [branch]if(exponent==1)return value;
    [branch]if(exponent==2)return value*value;
    return pow(value,exponent);
}
#ifndef RTR_WORK_STATISTICS
#define RTR_WORK_STATISTICS 1
#endif
#if RTR_WORK_STATISTICS
static uint rtrWorkCounts[12]={0,0,0,0,0,0,0,0,0,0,0,0};
#endif
void RtrCount(uint index){
#ifdef RTR_WORLD_AUDIT
    AuditWork(100+index);
    auditNodes+=uint(index==4);auditSources+=uint(index==5);auditRays+=uint(index==2);
#endif
#if RTR_WORK_STATISTICS
    if((g.publication.w&1)!=0)++rtrWorkCounts[index];
#elif defined(RTR_COUNT_OPTICAL_PROBE_LIGHTING)
    RTR_COUNT_OPTICAL_PROBE_LIGHTING(index);
#endif
}
// Count the same events locally, then publish once per active wave and counter.
// No wave operation occurs inside divergent ray/source traversal. Uint overflow
// retains the original modulo-2^32 global-counter behavior.
void RtrFlushWork(){
#if RTR_WORK_STATISTICS
    if((g.publication.w&1)!=0){
        [unroll]for(uint index=0;index<12;++index){
            uint total=WaveActiveSum(rtrWorkCounts[index]);
            if(WaveIsFirstLane()&&total!=0){uint unused;u_Work.InterlockedAdd(index*4,total,unused);}
        }
    }
#endif
}
uint RtrQueryFlags(){return g.style.limits.w>=2||(g.publication.w&32)!=0?RAY_FLAG_FORCE_NON_OPAQUE:((g.publication.w&4)!=0?RAY_FLAG_NONE:((g.publication.w&2)!=0||g.style.limits.w!=0?RAY_FLAG_FORCE_NON_OPAQUE:RAY_FLAG_NONE));}
uint RtrQueryMask(uint role){return (g.publication.w&64)!=0?role:1;}
// Explicit opt-in for surfaces seen through a reflected/refracted segment.
// TLAS bit 8 selects those instances; the attribute table keeps bit 8 for
// backface culling, and bit 128 grants the extra surface role instead.
static const uint RtrSecondaryMask=8u;
static const uint RtrSecondarySurfaces=1u|RtrSecondaryMask;
static const uint RtrSecondaryAttribute=128u;
float3 RtrPosition(ByteAddressBuffer vertices,GeometryData geometry,uint i){return asfloat(vertices.Load3(geometry.positionOffset+i*12));}
float2 RtrUv(ByteAddressBuffer vertices,GeometryData geometry,uint i)
{return geometry.texCoord1Offset==0xffffffff?0:asfloat(vertices.Load2(geometry.texCoord1Offset+i*8));}
float4 RtrVertexColor(uint packed){return float4(packed&255,(packed>>8)&255,(packed>>16)&255,packed>>24)/255.0;}
static const uint RtrMixedSurfaceBit=0x80000000u;
uint RtrSurfaceIndex(RtrGeometryAttributes attributes,uint primitive){
    uint selector=attributes.surfaceSelector;
    if((selector&RtrMixedSurfaceBit)!=0)return t_SurfaceIndices[(selector&~RtrMixedSurfaceBit)+primitive];
    return selector;
}
MaterialConstants RtrMaterial(GeometryData geometry,uint primitive,inout RtrGeometryAttributes attributes,out float ior,out uint alphaTestSource){
    ior=1;alphaTestSource=0;
    uint surface=primitive<attributes.triangles?RtrSurfaceIndex(attributes,primitive):0;
    if(surface!=0){
        RtrSurfaceMaterial row=t_SurfaceMaterials[surface-1];
        attributes.basePolicy=row.policies.x;attributes.normalPolicy=row.policies.y;
        attributes.ormPolicy=row.policies.z;attributes.emissivePolicy=row.policies.w;attributes.maskedOpacity=row.maskedOpacity;
        ior=row.indexOfRefraction;
        alphaTestSource=row.alphaTestSource;
        return row.material;
    }
    return t_Materials[geometry.materialIndex];
}
MaterialConstants RtrMaterial(GeometryData geometry,uint primitive,inout RtrGeometryAttributes attributes,out float ior){
    uint unusedAlphaTestSource;
    return RtrMaterial(geometry,primitive,attributes,ior,unusedAlphaTestSource);
}
MaterialConstants RtrMaterial(GeometryData geometry,uint primitive,inout RtrGeometryAttributes attributes){
    float unusedIor;
    return RtrMaterial(geometry,primitive,attributes,unusedIor);
}
float3 RtrLabF0(uint code,float3 albedo){
    if(code<230)return code/255.f;
    // Fe, Au, Al, Cr, Cu, Pb, Pt, Ag. Unassigned codes use the generic conductor.
    switch(code){
        case 230:return float3(.56,.57,.58);
        case 231:return float3(1,.71,.29);
        case 232:return float3(.913,.922,.924);
        case 233:return float3(.55,.556,.554);
        case 234:return float3(.955,.638,.538);
        case 235:return float3(.632,.626,.641);
        case 236:return float3(.673,.637,.585);
        case 237:return float3(.972,.96,.915);
        default:return saturate(albedo);
    }
}
// Use actual transformed edges, including mirrored/non-uniform instances. No tangent
// streams on unrelated terrain and no extra buffer fetches for shadow candidates.
float3 RtrLabNormal(float3 n,float3 e1,float3 e2,float2 d1,float2 d2,float2 rg){
    float det=d1.x*d2.y-d1.y*d2.x;
    float3 t=(e1*d2.y-e2*d1.y)*sign(det);
    t-=n*dot(t,n);
    float3 b=(e2*d1.x-e1*d2.x)*sign(det);
    if(abs(det)<1e-15||dot(t,t)<1e-24)return n;
    t=RtrNormalize(t);
    float3 axis=cross(n,t);
    float2 xy=rg*2-1;
    return RtrNormalize(n*sqrt(saturate(1-dot(xy,xy)))+t*xy.x-axis*sign(dot(axis,b))*xy.y);
}
#ifdef RTR_WORLD_RECEIVER
#include "RtrWorldRelief.hlsli"
#ifdef RTR_WORLD_OPTICAL_LIBRARY
#include "RtrWorldSurface.hlsli"
#endif
#endif
// Intersect the relief slab after triangle traversal. Preserve the triangle's depth,
// coverage and transport origin; the hit UV drives *all* material texture lookups.
float2 RtrReliefUv(int tex,float2 uv,float3 e1,float3 e2,float2 d1,float2 d2,float3 n,float3 ray,
                     float distance,out float3 u,out float3 v,out float depth)
{
    u=0;v=0;depth=0;
    float det=d1.x*d2.y-d1.y*d2.x;
    RtrPhoton(139,float3(tex,distance,det));
    if(distance>=24 || abs(det)<1.e-15 || any(uv<0) || any(uv>1))return uv;
    float start=1-t_Textures[NonUniformResourceIndex(tex)].SampleLevel(s_TexturePolicy3,uv,0).a;
    RtrPhoton(140,float3(uv,start));
    [branch]if(start<=0)return uv;
    float3 tx=(e1*d2.y-e2*d1.y)/det,ty=(e2*d1.x-e1*d2.x)/det;
    float3 dualU=cross(ty,n),dualV=cross(n,tx);
    float area=dot(tx,dualU);
    if(abs(area)<1.e-10)return uv;
    float slab=.20*min(1.,min(length(tx),length(ty)))*(1-smoothstep(12.,24.,distance));
    u=dualU*(slab/area);v=dualV*(slab/area);
    float2 travel=float2(dot(ray,u),dot(ray,v))/max(.13,abs(dot(n,ray)));
    uint w,h;t_Textures[NonUniformResourceIndex(tex)].GetDimensions(w,h);
#ifdef RTR_PHOTON_X
    RtrPhoton(40,float3(w,h,start));
#endif
    float2 span=abs(travel)*float2(w,h);
    float steps=clamp(ceil(max(span.x,span.y)),6.,48.);
    RtrPhoton(141,float3(travel,steps));RtrPhoton(142,float3(span,slab));
    RtrPhoton(143,u);RtrPhoton(144,v);
    if(max(span.x,span.y)<.125){depth=start;return uv;}
    float2 endDepth=select(abs(travel)<1.e-8,float2(1,1),(step(0.,travel)-uv)/max(abs(travel),1.e-8));
    float edge=min(abs(endDepth.x),abs(endDepth.y));
    float lo=0,hi=0;
    [loop]for(uint i=1;i<=48;++i){
        hi=min(edge,i/steps);
        float gap=1-t_Textures[NonUniformResourceIndex(tex)].SampleLevel(s_TexturePolicy3,uv+travel*hi,0).a-hi;
        RtrPhoton(145,float3(i,hi,gap));
        if(gap<=0||hi>=edge||hi>=1)break;
        lo=hi;
    }
    [unroll]for(uint j=0;j<4;++j){
        float mid=(lo+hi)*.5;
        if(1-t_Textures[NonUniformResourceIndex(tex)].SampleLevel(s_TexturePolicy3,uv+travel*mid,0).a>mid)lo=mid;else hi=mid;
        RtrPhoton(146,float3(j,lo,hi));
    }
    depth=hi;
    return saturate(uv+travel*hi);
}
float RtrReliefVisibility(RtrReceiver r,float3 direction){
    float cosine=dot(r.geometricNormal,direction);
    if(r.reliefDepth<.008||cosine<=0)return 1;
    float2 travel=float2(dot(direction,r.reliefU),dot(direction,r.reliefV))/max(.08,cosine);
    float obstruction=0;
    [loop]for(uint i=1;i<=8;++i){
        float rise=r.reliefDepth*(i/9.);
        float2 p=r.uv+travel*rise;
        RtrPhoton(149,float3(p,rise));
        if(any(p<=0)||any(p>=1))break;
        float h=t_Textures[NonUniformResourceIndex(r.reliefTexture)].SampleLevel(s_TexturePolicy3,p,0).a;
        obstruction=max(obstruction,h-1+r.reliefDepth-rise);
        RtrPhoton(150,float3(i,h,obstruction));
        if(obstruction>.04)break;
    }
    return 1-.85*smoothstep(.006,.04,obstruction);
}
float3 RtrMappedNormal(ByteAddressBuffer vertices,GeometryData geom,uint3 tri,float3 bary,
        float3x3 objectToWorld,float3 normal,float2 uv,MaterialConstants mat,uint normalPolicy,uint instance){
    float4 tangent=Unpack_RGBA8_SNORM(vertices.Load(geom.tangentOffset+tri.x*4))*bary.x
        +Unpack_RGBA8_SNORM(vertices.Load(geom.tangentOffset+tri.y*4))*bary.y
        +Unpack_RGBA8_SNORM(vertices.Load(geom.tangentOffset+tri.z*4))*bary.z;
    float3 t=mul(objectToWorld,tangent.xyz);
    t-=normal*dot(t,normal);
    if(dot(t,t)<1e-12||abs(tangent.w)<1e-5)return normal;
    t=RtrNormalize(t);
    float2 velocity=t_InstanceAttributes[instance].surfaceVisibility.yz;
    [branch]if(any(velocity!=0)){
        uint2 turns=asuint(int2(velocity*65536.f))*g.clock.z;
        float2 offset=float2(turns&65535u)/65536.f+velocity*asfloat(g.clock.w);
        // A clamped axis is stationary. Only repeating coordinates have a periodic translation.
        if((normalPolicy&1)==0)uv.x+=offset.x;
        if((normalPolicy&2)==0)uv.y+=offset.y;
    }
    float3 map=RtrSampleTexture(mat.normalTextureIndex,uv,normalPolicy).xyz*2-1;
    map.xy*=mat.normalTextureScale;
    return RtrNormalize(t*map.x+cross(normal,t)*sign(tangent.w)*map.y+normal*map.z);
}

#ifdef RTR_SECONDARY_GRASS_GAIN
bool RtrGrassReceiverMaterial(MaterialConstants mat,uint alphaTestSource){
    return (mat.domain==MaterialDomain_AlphaTested||(mat.domain==MaterialDomain_Opaque&&alphaTestSource!=0))
        &&(mat.flags&(MaterialFlags_UseBaseOrDiffuseTexture|MaterialFlags_UseOpacityTexture))!=0
        &&mat.transmissionFactor==0;
}
#endif

RtrReceiver RtrLoad(uint instance,uint geometry,uint primitive,float2 attributes,float3 origin,float3 direction,float distance,float3x4 worldToObject,bool grassCoverageOnly=false,bool rasterHit=false)
{
#ifdef RTR_WORLD_AUDIT
    RTR_TIME_BEGIN(verticesTime,rtrTimingLane&&auditPrimary)
#endif
    RtrReceiver r=(RtrReceiver)0;r.instance=instance;r.geometry=geometry;r.primitive=primitive;r.distance=distance;r.barycentrics=attributes;
    InstanceData inst=t_Instances[instance];uint geometryIndex=inst.firstGeometryIndex+geometry;
    GeometryData geom=t_Geometry[geometryIndex];RtrGeometryAttributes geometryAttributes=t_GeometryBaselines[geometryIndex];
    ByteAddressBuffer indices=t_Buffers[NonUniformResourceIndex(geom.indexBufferIndex)];
    ByteAddressBuffer vertices=t_Buffers[NonUniformResourceIndex(geom.vertexBufferIndex)];
    uint3 tri=indices.Load3(geom.indexOffset+primitive*12);float3 bary=float3(1-attributes.x-attributes.y,attributes);
    float3 a=RtrPosition(vertices,geom,tri.x),b=RtrPosition(vertices,geom,tri.y),c=RtrPosition(vertices,geom,tri.z);
    // Start on the intersected surface, not a second reconstruction along the
    // camera ray. A planar coordinate stays exact on axis-aligned box faces.
    precise float3 localHit = a + (attributes.x * (b-a) + attributes.y * (c-a));
    r.position=mul(inst.transform,float4(localHit,1));
    if(rasterHit){
        const float3 delta=r.position-origin;
        r.distance=distance=length(delta);
        direction=RtrNormalize(delta);
    }
    float3 edge0=mul((float3x3)inst.transform,b-a),edge1=mul((float3x3)inst.transform,c-a);
    r.geometricNormal=RtrNormalize(cross(edge0,edge1));
    if(dot(r.geometricNormal,direction)>0)r.geometricNormal=-r.geometricNormal;
#ifdef RTR_WORLD_AUDIT
    RTR_TIME_END(verticesTime,WorldVertices)
    RTR_TIME_BEGIN(normalsTime,rtrTimingLane&&auditPrimary)
#endif
#ifdef RTR_SECONDARY_GRASS_GAIN
    // Candidate traversal already resolved alpha and front-face acceptance.
    // A coverage-only grass tap needs only the plane and material class.
    [branch]if(grassCoverageOnly){
        float ior;uint alphaTestSource;
        MaterialConstants mat=RtrMaterial(geom,primitive,geometryAttributes,ior,alphaTestSource);
        if(RtrGrassReceiverMaterial(mat,alphaTestSource))r.coverageTraits=RtrGrassGainMaterial;
        return r;
    }
#endif
    r.normal=r.geometricNormal;
    if(geom.normalOffset!=0xffffffff)
    {
        float3 n=Unpack_RGB8_SNORM(vertices.Load(geom.normalOffset+tri.x*4))*bary.x
            +Unpack_RGB8_SNORM(vertices.Load(geom.normalOffset+tri.y*4))*bary.y
            +Unpack_RGB8_SNORM(vertices.Load(geom.normalOffset+tri.z*4))*bary.z;
        // Row normal times inverse = inverse transpose times column normal.
        if(dot(n,n)>1e-20)r.normal=RtrNormalize(mul(n,(float3x3)worldToObject));
        if(dot(r.normal,r.geometricNormal)<0)r.normal=-r.normal;
    }
    float2 uv0=RtrUv(vertices,geom,tri.x),uv1=RtrUv(vertices,geom,tri.y),uv2=RtrUv(vertices,geom,tri.z);
#ifdef RTR_WORLD_AUDIT
    RTR_TIME_END(normalsTime,WorldNormals)
    RTR_TIME_BEGIN(materialTime,rtrTimingLane&&auditPrimary)
#endif
    r.uv=uv0*bary.x+uv1*bary.y+uv2*bary.z;
    float materialIor;uint alphaTestSource;
    MaterialConstants mat=RtrMaterial(geom,primitive,geometryAttributes,materialIor,alphaTestSource);
#ifdef RTR_PHOTON_X
    RtrPhoton(30,float3(mat.baseOrDiffuseTextureIndex,mat.normalTextureIndex,mat.domain));
    RtrPhoton(31,float3(mat.flags&255,geometryAttributes.normalPolicy,geometryAttributes.basePolicy));
    RtrPhoton(151,float3((mat.flags>>8)&255,(mat.flags>>16)&255,mat.flags>>24));
    RtrPhoton(152,float3(mat.metalRoughOrSpecularTextureIndex,geometryAttributes.ormPolicy,alphaTestSource));
    RtrPhoton(153,edge0);RtrPhoton(154,edge1);RtrPhoton(155,float3(uv0,0));
    RtrPhoton(156,float3(uv1,0));RtrPhoton(157,float3(uv2,0));RtrPhoton(158,r.geometricNormal);
    RtrPhoton(32,float3(r.uv,materialIor));
#endif
    bool masked=mat.domain==MaterialDomain_AlphaTested||mat.domain==MaterialDomain_TransmissiveAlphaTested;
    r.reliefTexture=-1;
#ifdef RTR_WORLD_RECEIVER
    float labDetail=1;
    r.labOcclusion=1;
#ifdef RTR_WORLD_OPTICAL_LIBRARY
    r.finish=1;
    if(rasterHit&&primitive<geometryAttributes.triangles){
        uint offset=geometryAttributes.offset+primitive*3;
        float sky=t_Baselines[offset].baseline.y*bary.x+t_Baselines[offset+1].baseline.y*bary.y+t_Baselines[offset+2].baseline.y*bary.z;
        r.skyLevel=saturate(sky*t_InstanceAttributes[instance].baseline.y+t_InstanceAttributes[instance].baseline.w);
    }
    [branch]if(rasterHit&&(geometryAttributes.normalPolicy&16u)!=0&&(mat.flags&MaterialFlags_UseNormalTexture)!=0&&geom.texCoord1Offset!=0xffffffff)
        RtrSurfaceDetail(r,mat.normalTextureIndex,edge0,edge1,uv1-uv0,uv2-uv0,-direction);
#endif
#endif
    [branch]if((geometryAttributes.normalPolicy&8)!=0 && (mat.flags&MaterialFlags_UseNormalTexture)!=0 && geom.texCoord1Offset!=0xffffffff){
        r.reliefTexture=mat.normalTextureIndex;
#ifdef RTR_WORLD_RECEIVER
        if(rasterHit){
            r.labRepeat=!masked&&mat.domain==MaterialDomain_Opaque&&(uint(t_InstanceAttributes[instance].rolesVisibility.x)&1u)!=0;
            RtrWorldRelief(r,edge0,edge1,uv1-uv0,uv2-uv0,direction,labDetail);
        }else
#endif
        r.uv=RtrReliefUv(r.reliefTexture,r.uv,edge0,edge1,uv1-uv0,uv2-uv0,r.geometricNormal,direction,distance,
            r.reliefU,r.reliefV,r.reliefDepth);
    }
#ifdef RTR_PHOTON_X
    RtrPhoton(33,float3(r.uv,r.reliefDepth));
#endif
    float4 base=float4(mat.baseOrDiffuseColor,(masked?geometryAttributes.maskedOpacity:mat.opacity)*t_InstanceAttributes[instance].surfaceVisibility.x);
    if((mat.flags&MaterialFlags_UseBaseOrDiffuseTexture)!=0)
        base*=RtrSampleTexture(mat.baseOrDiffuseTextureIndex,r.uv,geometryAttributes.basePolicy);
    if((mat.flags&MaterialFlags_UseOpacityTexture)!=0)
        base.a*=t_Textures[NonUniformResourceIndex(mat.opacityTextureIndex)].SampleLevel(s_Material,r.uv,0).r;
    float surfaceAlphaBeforeCorners=base.a;
    uint commonCornerBits=0xffffffffu; // Without published corner colors the multiplier is one.
#ifdef RTR_DIRECT_ONLY
    float2 coordinates=0;
    if(primitive<geometryAttributes.triangles){
        uint first=geometryAttributes.offset+primitive*3;
        RtrVertexAttributes va=t_Baselines[first],vb=t_Baselines[first+1],vc=t_Baselines[first+2];
        commonCornerBits=va.color&vb.color&vc.color;
        base*=RtrVertexColor(va.color)*bary.x+RtrVertexColor(vb.color)*bary.y+RtrVertexColor(vc.color)*bary.z;
        coordinates=va.baseline*bary.x+vb.baseline*bary.y+vc.baseline*bary.z;
    }
    if(g.fogControl.z>0||(g.grid.z&16)!=0||((geometryAttributes.ormPolicy|geometryAttributes.normalPolicy)&8)!=0)r.albedo=max(base.rgb,0);
    // A material with zero diffuse reflectance and authored emission is an
    // emissive-only receiver. Its host emission must not be relit or shadowed.
    r.diffuseWeight=all(mat.baseOrDiffuseColor==0)&&any(mat.emissiveColor>0)?0:1;
#else
    if(primitive<geometryAttributes.triangles){uint first=geometryAttributes.offset+primitive*3;
        uint ca=t_Baselines[first].color,cb=t_Baselines[first+1].color,cc=t_Baselines[first+2].color;
        commonCornerBits=ca&cb&cc;
        base*=RtrVertexColor(ca)*bary.x+RtrVertexColor(cb)*bary.y+RtrVertexColor(cc)*bary.z;}
    r.albedo=max(base.rgb,0);
#endif
    // Three 255 corner alphas are an exact identity multiplier. Summing
    // rounded ray/triangle weights can otherwise lose one FP16 step. Keep
    // material, texture and instance opacity, including fractional values.
    r.opacity=saturate((commonCornerBits>>24)==255u ? surfaceAlphaBeforeCorners : base.a);
    r.porosity=-1;
#ifdef RTR_DIRECT_ONLY
    if((g.grid.z&16)!=0||(geometryAttributes.ormPolicy&8)!=0){
#endif
    r.roughness=mat.roughness;r.metalness=mat.metalness;r.transmission=mat.transmissionFactor;
    float4 sampled=0;
    if((mat.flags&MaterialFlags_UseMetalRoughOrSpecularTexture)!=0&&(mat.flags&MaterialFlags_UseSpecularGlossModel)==0){
        sampled=RtrSampleTexture(mat.metalRoughOrSpecularTextureIndex,r.uv,geometryAttributes.ormPolicy);
        r.roughness*=sampled.g;r.metalness*=(mat.flags&MaterialFlags_MetalnessInRedChannel)!=0?sampled.r:sampled.b;}
    r.roughness=saturate(r.roughness);r.metalness=saturate(r.metalness);r.transmission=saturate(r.transmission);
#ifdef RTR_PHOTON_X
    RtrPhoton(44,float3(r.roughness,r.metalness,r.transmission));
    RtrPhoton(45,r.albedo);
    RtrPhoton(159,sampled.rgb);RtrPhoton(160,float3(sampled.a,mat.roughness,mat.metalness));
#endif
    if((geometryAttributes.ormPolicy&8)!=0){
        r.specularF0=RtrLabF0(uint(round(sampled.r*255)),base.rgb);
#ifdef RTR_WORLD_RECEIVER
        r.labCode=uint(round(sampled.r*255));
#endif
        float code=round(sampled.a*255);
        r.porosity=code<=64?code/64:0;
        r.scattering=saturate((code-65)/190);
    }else if((g.grid.z&16)!=0)r.specularF0=lerp(float3(.04,.04,.04),saturate(base.rgb),r.metalness);
#ifdef RTR_DIRECT_ONLY
    }
#else
    if((mat.flags&MaterialFlags_UseTransmissionTexture)!=0)r.transmission*=t_Textures[NonUniformResourceIndex(mat.transmissionTextureIndex)].SampleLevel(s_Material,r.uv,0).r;
    r.transmission=saturate(r.transmission);
    r.diffuseWeight=(1-r.metalness)*(1-r.transmission);
#endif
    if((geometryAttributes.normalPolicy&8)!=0 && (mat.flags&MaterialFlags_UseNormalTexture)!=0 && geom.texCoord1Offset!=0xffffffff){
        float4 lab=RtrSampleTexture(mat.normalTextureIndex,r.uv,geometryAttributes.normalPolicy);
#ifdef RTR_PHOTON_X
        RtrPhoton(42,float3(lab.rg,lab.b));
        RtrPhoton(161,float3(lab.a,r.reliefDepth,mat.normalTextureIndex));
#endif
#ifdef RTR_WORLD_RECEIVER
        if(rasterHit){
            if(r.reliefDepth>0)lab=RtrWorldHeightTap(r,r.uv);
            r.normal=RtrNormalize(lerp(r.geometricNormal,RtrLabNormal(r.geometricNormal,edge0,edge1,uv1-uv0,uv2-uv0,lab.rg),labDetail));
            r.labOcclusion=lab.b;
        }else
#endif
        {
            r.normal=RtrLabNormal(r.normal,edge0,edge1,uv1-uv0,uv2-uv0,lab.rg);
            r.albedo*=lab.b;
        }
    }else if((geometryAttributes.normalPolicy&16u)==0&&(mat.flags&MaterialFlags_UseNormalTexture)!=0&&geom.tangentOffset!=0xffffffff)
    {
        r.normal=RtrMappedNormal(vertices,geom,tri,bary,(float3x3)inst.transform,r.normal,r.uv,mat,geometryAttributes.normalPolicy,instance);
        if(dot(r.normal,r.geometricNormal)<0)r.normal=-r.normal;
    }
#ifdef RTR_PHOTON_X
    RtrPhoton(34,r.normal);
    RtrPhoton(35,r.albedo);
    RtrPhoton(36,float3(r.roughness,r.metalness,r.transmission));
    RtrPhoton(37,float3(r.reliefDepth,r.porosity,r.scattering));
#endif
    RtrInstance data=t_InstanceAttributes[instance];r.visibility=data.rolesVisibility.y;r.fog=data.rolesVisibility.z;
#ifdef RTR_PHOTON_X
    RtrPhoton(38,float3(r.opacity,r.diffuseWeight,r.visibility));
#endif
    r.coverageTraits=(masked||data.rolesVisibility.w!=0?RtrCoverageMoving:0u)
        |(masked&&(mat.flags&MaterialFlags_UseBaseOrDiffuseTexture)!=0?RtrCoverageTexturedMask:0u);
    // Use the sampled texel and all three authored corner alphas. Even three
    // identical solid corners can interpolate to a value just below one.
    if(mat.domain==MaterialDomain_AlphaTested && mat.transmissionFactor==0 &&
        surfaceAlphaBeforeCorners==1 && (commonCornerBits>>24)==255u)
        r.coverageTraits|=RtrSolidMaskHit;
#ifdef RTR_SECONDARY_GRASS_GAIN
    // Carry the resolved material classification into the contour pass.
    if(RtrGrassReceiverMaterial(mat,alphaTestSource))
        r.coverageTraits|=RtrGrassGainMaterial;
#endif
    // Authored receiver coverage is a material fact, independent of which
    // auxiliary outputs (in particular coarse-grid contours) were requested.
    if(RtrPointOpaqueReceiver(alphaTestSource==0&&mat.domain==MaterialDomain_Opaque&&mat.transmissionFactor==0&&
        data.rolesVisibility.w==0&&data.surfaceVisibility.x==1,mat.opacity,(mat.flags&MaterialFlags_UseOpacityTexture)!=0,
        data.surfaceVisibility.w==1,commonCornerBits,surfaceAlphaBeforeCorners))r.coverageTraits|=RtrPointEdgeReceiver;
#ifdef RTR_WORLD_AUDIT
    RTR_TIME_END(materialTime,WorldMaterial)
    if(auditPrimary){
        Patch(1,uint4(instance,geometry,primitive,geom.materialIndex));Patch(2,uint4(tri,mat.flags));
        PatchFloat(3,float4(a,asfloat(mat.domain)));PatchFloat(4,float4(b,asfloat(alphaTestSource)));
        PatchFloat(5,float4(c,asfloat(r.coverageTraits)));PatchFloat(6,float4(r.position,r.opacity));
        PatchFloat(7,float4(r.geometricNormal,r.transmission));PatchFloat(8,float4(r.normal,r.scattering));
        PatchFloat(9,float4(r.baseline,r.uv));Patch(10,uint4(commonCornerBits,asuint(surfaceAlphaBeforeCorners),mat.baseOrDiffuseTextureIndex,geometryAttributes.surfaceSelector));
        AuditU(11,uint4(mat.flags,mat.domain,alphaTestSource,commonCornerBits));
        AuditF(12,float4(mat.opacity,mat.transmissionFactor,surfaceAlphaBeforeCorners,data.rolesVisibility.w));
        AuditF(13,data.surfaceVisibility);AuditU(14,uint4(geom.materialIndex,geometryAttributes.surfaceSelector,geometryAttributes.normalPolicy,geometryAttributes.ormPolicy));
        AuditF(15,float4(r.normal,r.opacity));AuditF(16,float4(r.geometricNormal,r.transmission));
        AuditU(17,uint4(asuint(r.porosity),asuint(r.reliefTexture),r.coverageTraits,asuint(dot(r.normal,r.geometricNormal))));
        AuditF(18,float4(r.position,r.distance));AuditF(19,float4(r.uv,r.baseline));
        if(rtrTimingLane){
            if(alphaTestSource!=0)AuditOne(120);if(mat.domain!=MaterialDomain_Opaque)AuditOne(121);
            if(mat.transmissionFactor!=0)AuditOne(122);if(data.rolesVisibility.w!=0)AuditOne(123);
            if(data.surfaceVisibility.x!=1)AuditOne(124);if(mat.opacity!=1)AuditOne(125);
            if((mat.flags&MaterialFlags_UseOpacityTexture)!=0)AuditOne(126);if((commonCornerBits>>24)!=255u)AuditOne(127);
            if(data.surfaceVisibility.w!=1&&surfaceAlphaBeforeCorners!=1)AuditOne(128);
            if((r.coverageTraits&RtrPointEdgeReceiver)!=0)AuditOne(129);
        }
    }
#endif
#ifdef RTR_SPARSE_VISIBILITY
    if(data.surfaceVisibility.w==1 && data.surfaceVisibility.x==1 && data.rolesVisibility.w==0
        && mat.domain==MaterialDomain_Opaque && mat.transmissionFactor==0 && r.opacity==1)
        r.coverageTraits|=4u;
#endif
    if(g.fogControl.x>0){
        float3 delta=r.position-g.cameraNear.xyz;
        float spherical=length(delta),cylindrical=length(delta.xz);
        float sf=spherical<=g.fogRanges.x?0:spherical>=g.fogRanges.y?1:(spherical-g.fogRanges.x)/(g.fogRanges.y-g.fogRanges.x);
        float cf=cylindrical<=g.fogRanges.z?0:cylindrical>=g.fogRanges.w?1:(cylindrical-g.fogRanges.z)/(g.fogRanges.w-g.fogRanges.z);
        r.fog=max(r.fog,max(sf,cf)*g.fogControl.x);
    }
#ifndef RTR_DIRECT_ONLY
    float2 coordinates=0;
    if(primitive<geometryAttributes.triangles){uint offset=geometryAttributes.offset+primitive*3;
        coordinates=t_Baselines[offset].baseline*bary.x+t_Baselines[offset+1].baseline*bary.y+t_Baselines[offset+2].baseline*bary.z;}
#endif
    coordinates=saturate(coordinates*data.baseline.xy+data.baseline.zw);
    float2 p=coordinates*15;uint2 lo=uint2(p),hi=min(lo+1,15);float2 f=frac(p);
    r.baseline=lerp(lerp(t_BaselineLookup[lo.y*16+lo.x],t_BaselineLookup[lo.y*16+hi.x],f.x),
        lerp(t_BaselineLookup[hi.y*16+lo.x],t_BaselineLookup[hi.y*16+hi.x],f.x),f.y);
#ifdef RTR_DIRECT_ONLY
    if(g.style.moonAndMode.w==4&&primitive<geometryAttributes.triangles){
        uint first=geometryAttributes.offset+primitive*3;
        r.vertexResponse=0;
        [unroll]for(uint corner=0;corner<3;corner++){
            float2 q=saturate(t_Baselines[first+corner].baseline*data.baseline.xy+data.baseline.zw)*15;
            uint2 a=uint2(q),b=min(a+1,15);float2 f=frac(q);
            float2 resolved=lerp(lerp(t_BaselineLookup[a.y*16+a.x],t_BaselineLookup[a.y*16+b.x],f.x),
                lerp(t_BaselineLookup[b.y*16+a.x],t_BaselineLookup[b.y*16+b.x],f.x),f.y);
            r.vertexResponse+=RtrHostResponseSampleRgb(resolved)*bary[corner];
        }
    }
#endif
    return r;
}
// Candidate acceptance needs coverage and roles, not a fully shaded receiver.
// In particular, shadow rays must not fetch normals, tangent frames or baseline
// lookups for every candidate they visit.
bool RtrAcceptCandidateSurface(RtrInstance instance,uint primitive,float2 attributes,uint role,
    GeometryData geom,RtrGeometryAttributes geometryAttributes,MaterialConstants mat,uint alphaTestSource,
    float ior,float3 direction,float3x4 objectToWorld,out float3 transmission,out bool opaque)
{
    transmission=1;opaque=false;
    // Per-instance coverage classification is part of the same attribute commit.
    // Role-only opaque candidates need no material, UV or corner color reads.
    bool masked=mat.domain==MaterialDomain_AlphaTested||mat.domain==MaterialDomain_TransmissiveAlphaTested;
    if(alphaTestSource==0&&(g.publication.w&4)!=0&&instance.rolesVisibility.w==0&&instance.surfaceVisibility.x==1&&mat.domain==MaterialDomain_Opaque&&mat.opacity==1)
        {opaque=role==2;return true;}
    float4 base=float4(mat.baseOrDiffuseColor,(masked?geometryAttributes.maskedOpacity:mat.opacity)*instance.surfaceVisibility.x);
    float3 bary=float3(1-attributes.x-attributes.y,attributes);float2 uv=0;
    const uint textureMask=MaterialFlags_UseBaseOrDiffuseTexture|MaterialFlags_UseOpacityTexture|MaterialFlags_UseTransmissionTexture;
    bool hasTextures=(mat.flags&textureMask)!=0;
    bool angleDependent=role==2&&mat.domain>=MaterialDomain_Transmissive&&ior>1;
    uint3 tri=0;
    float textureAlpha=1;
    if(hasTextures||angleDependent){
        ByteAddressBuffer indices=t_Buffers[NonUniformResourceIndex(geom.indexBufferIndex)];
        tri=indices.Load3(geom.indexOffset+primitive*12);
    }
    if(hasTextures){
        ByteAddressBuffer vertices=t_Buffers[NonUniformResourceIndex(geom.vertexBufferIndex)];
        uv=RtrUv(vertices,geom,tri.x)*bary.x+RtrUv(vertices,geom,tri.y)*bary.y+RtrUv(vertices,geom,tri.z)*bary.z;
        if((mat.flags&MaterialFlags_UseBaseOrDiffuseTexture)!=0){
            float4 sampleColor=RtrSampleTexture(mat.baseOrDiffuseTextureIndex,uv,geometryAttributes.basePolicy);
            textureAlpha=sampleColor.a;
#ifdef RTR_PHOTON_X
            RtrPhoton(74,float3(uv,geometryAttributes.basePolicy));
            RtrPhoton(75,float3(mat.baseOrDiffuseTextureIndex,mat.domain,mat.alphaCutoff));
#endif
            // Texture-only cutouts ignore opacity textures and vertex alpha
            // when deciding acceptance. They need no RGB for a primary hit
            // or an opaque shadow; blended/transmissive shadows still do.
            if(alphaTestSource==2&&(role!=2||mat.domain==MaterialDomain_Opaque||mat.domain==MaterialDomain_AlphaTested)){
                // Preserve the earlier zero-alpha rejection (including its
                // exact cutoff rule) and the original comparison at equality.
                RtrPhoton(63,float3(textureAlpha,mat.alphaCutoff,textureAlpha>=mat.alphaCutoff));
                if(textureAlpha<mat.alphaCutoff)return false;
                opaque=role==2;
                return true;
            }
#ifdef RTR_PHOTON_X
            if(rtrFollowPhoton){
                uint width,height;t_Textures[NonUniformResourceIndex(mat.baseOrDiffuseTextureIndex)].GetDimensions(width,height);
                RtrPhoton(62,float3(floor(uv*float2(width,height)),textureAlpha));
            }
#endif
            // Zero diffuse alpha stays zero after finite opacity and vertex multipliers.
            // Keep the ordinary path for a zero cutoff (zero is accepted there).
            if(textureAlpha==0 && (masked||alphaTestSource!=0) && mat.alphaCutoff>0){
                RtrPhoton(63,float3(0,mat.alphaCutoff,0));return false;
            }
            base*=sampleColor;
        }
        if((mat.flags&MaterialFlags_UseOpacityTexture)!=0)base.a*=t_Textures[NonUniformResourceIndex(mat.opacityTextureIndex)].SampleLevel(s_Material,uv,0).r;
    }
    if(primitive<geometryAttributes.triangles){uint first=geometryAttributes.offset+primitive*3;
#ifdef RTR_PHOTON_X
        float vertexOpacity=dot(float3(RtrVertexColor(t_Baselines[first].color).a,RtrVertexColor(t_Baselines[first+1].color).a,RtrVertexColor(t_Baselines[first+2].color).a),bary);
        RtrPhoton(76,float3(vertexOpacity,geometryAttributes.maskedOpacity*instance.surfaceVisibility.x,textureAlpha));
#endif
        base*=RtrVertexColor(t_Baselines[first].color)*bary.x+RtrVertexColor(t_Baselines[first+1].color)*bary.y+RtrVertexColor(t_Baselines[first+2].color)*bary.z;}
    float opacity=saturate(base.a);
    if(masked||alphaTestSource!=0){
        RtrPhoton(63,float3(alphaTestSource==2?textureAlpha:opacity,mat.alphaCutoff,(alphaTestSource==2?textureAlpha:opacity)>=mat.alphaCutoff));
        RtrPhoton(77,float3(opacity,alphaTestSource,masked));
        if((alphaTestSource==2?textureAlpha:opacity)<mat.alphaCutoff)return false;
    }
    else if(opacity<=0)return false;
    if(role==2){
        if(mat.domain>=MaterialDomain_Transmissive){
            float amount=mat.transmissionFactor;
            if((mat.flags&MaterialFlags_UseTransmissionTexture)!=0)amount*=t_Textures[NonUniformResourceIndex(mat.transmissionTextureIndex)].SampleLevel(s_Material,uv,0).r;
            if(angleDependent){
                ByteAddressBuffer vertices=t_Buffers[NonUniformResourceIndex(geom.vertexBufferIndex)];
                float3 a=RtrPosition(vertices,geom,tri.x);
                float3 edge0=mul((float3x3)objectToWorld,RtrPosition(vertices,geom,tri.y)-a);
                float3 edge1=mul((float3x3)objectToWorld,RtrPosition(vertices,geom,tri.z)-a);
                float cosExterior=saturate(abs(dot(RtrNormalize(cross(edge0,edge1)),direction)));
                // Visibility connects fixed endpoints; it does not bend the ray.
                // Use the exterior angle on either side of a thin dielectric.
                amount*=1-evalFresnelDielectric(rcp(ior),cosExterior);
            }
            transmission=saturate(amount)*saturate(max(base.rgb,0));
            if(mat.domain==MaterialDomain_TransmissiveAlphaBlended)transmission=lerp(float3(1,1,1),transmission,opacity);
        }else if(mat.domain==MaterialDomain_AlphaBlended)transmission=1-opacity;
        else opaque=true;
    }
    return true;
}
bool RtrFullOpaqueCoverage(RtrInstance instance)
{
    return instance.surfaceVisibility.w==1 && instance.surfaceVisibility.x==1 && instance.rolesVisibility.w==0;
}
bool RtrAcceptCandidate(uint instance,uint geometry,uint primitive,float2 attributes,bool frontFace,uint role)
{
    RtrInstance data=t_InstanceAttributes[instance];uint roles=uint(data.rolesVisibility.x);
    bool secondaryBack=!frontFace&&(roles&RtrSecondaryAttribute)!=0&&(role==RtrSecondarySurfaces||role==4u);
    if(role==RtrSecondarySurfaces){
        if((roles&(1u|RtrSecondaryAttribute))==0)return false;
        role=1u; // same face policy, cutout and material evaluation as terrain
    }else if((roles&role)==0)return false;
    if(role==1u&&(roles&8u)!=0&&!frontFace)return false;
    if(!secondaryBack&&RtrFullOpaqueCoverage(data))return true;
    uint index=t_Instances[instance].firstGeometryIndex+geometry;
    GeometryData geom=t_Geometry[index];RtrGeometryAttributes mapping=t_GeometryBaselines[index];
    float ior;uint alphaTestSource;
    MaterialConstants material=RtrMaterial(geom,primitive,mapping,ior,alphaTestSource);
    // A shadow may be double-sided without its material returning radiance
    // from the back. Use the actual primitive's surface override, not mesh 0.
    if(secondaryBack&&(material.flags&MaterialFlags_DoubleSided)==0)return false;
    float3 transmission;bool opaque;
    return RtrAcceptCandidateSurface(data,primitive,attributes,role,geom,mapping,material,alphaTestSource,1,0,0,transmission,opaque);
}
#include "RtrNativeCoverage.hlsli"
#ifdef RTR_SPARSE_VISIBILITY
#include "RtrNativeVisibilityHistory.hlsli"
#endif
bool RtrTrace(float3 origin,float3 direction,float distance,uint role,out RtrReceiver receiver,bool grassCoverageOnly=false
#ifdef RTR_VISIBLE_SURFACE_INPUT
    ,float4 visibleSurface=0
#endif
)
{
#ifdef RTR_VISIBLE_SURFACE_INPUT
    // A current raster plane is only a search hint, never a substitute for a
    // native primary hit. Query the entire prefix from the ordinary TMin: a
    // strict interior hit is already the closest, irrespective of the tail.
    // In particular, don't start near the hinted plane and miss thin foreground geometry.
    float depth=visibleSurface.x;
    float3 normal=visibleSurface.yzw;
    float normalLengthSquared=dot(normal,normal);
    bool hasNormal=any(normal!=0);
    float depthError=max(1e-4,depth*(16*1.192092896e-7)); // search slack, not a proof of surface identity
    float prefixEnd=depth+4*depthError;
    bool usePrefix=role==1 && all(isfinite(visibleSurface)) && depth>g.gi.z+depthError
        && prefixEnd<distance && (!hasNormal || abs(normalLengthSquared-1)<.02);
    [loop]while(true){
    float traceEnd=usePrefix?prefixEnd:distance;
#else
    float traceEnd=distance;
#endif
    RTR_TIME_BEGIN(traverse,rtrTimingLane)
    RayDesc ray;ray.Origin=origin;ray.Direction=direction;ray.TMin=g.gi.z;ray.TMax=traceEnd;
    RayQuery<RAY_FLAG_NONE> query;query.TraceRayInline(t_Scene,RtrQueryFlags(),RtrQueryMask(role),ray);
    uint candidateIndex=0;
    while(query.Proceed())if(query.CandidateType()==CANDIDATE_NON_OPAQUE_TRIANGLE)
    {
        RtrPhoton(55,float3(query.CandidateInstanceIndex(),query.CandidateGeometryIndex(),query.CandidatePrimitiveIndex()));
        RtrPhoton(56,float3(query.CandidateTriangleBarycentrics(),query.CandidateTriangleFrontFace()));
        RtrPhoton(57,float3(candidateIndex++,role,distance));
        RTR_TIME_BEGIN(candidate,rtrTimingLane) if(RtrAcceptCandidate(query.CandidateInstanceIndex(),query.CandidateGeometryIndex(),query.CandidatePrimitiveIndex(),
            query.CandidateTriangleBarycentrics(),query.CandidateTriangleFrontFace(),role))query.CommitNonOpaqueTriangleHit(); RTR_TIME_END(candidate,RTR_DETAIL(TraceCandidate))
    }
    RTR_TIME_END(traverse,RTR_DETAIL(TraceTraversal))
    receiver=(RtrReceiver)0;
    RtrPhoton(58,float3(query.CommittedStatus()==COMMITTED_TRIANGLE_HIT,query.CommittedInstanceIndex(),query.CommittedGeometryIndex()));
    bool hit=query.CommittedStatus()==COMMITTED_TRIANGLE_HIT;
#ifdef RTR_VISIBLE_SURFACE_INPUT
    if(usePrefix){
        // A miss (including raster-only surfaces) never establishes native sky.
        // Reject a different foreground hit before doing any receiver shading.
        if(!hit || !(abs(query.CommittedRayT()-depth)<=depthError && query.CommittedRayT()<prefixEnd)){
            usePrefix=false;
            continue;
        }
    }
#endif
    if(!hit)return false;
    RtrPhoton(59,float3(query.CommittedPrimitiveIndex(),query.CommittedRayT(),query.CommittedTriangleBarycentrics().x));
    RTR_TIME_BEGIN(load,rtrTimingLane) receiver=RtrLoad(query.CommittedInstanceIndex(),query.CommittedGeometryIndex(),query.CommittedPrimitiveIndex(),
        query.CommittedTriangleBarycentrics(),origin,direction,query.CommittedRayT(),query.CommittedWorldToObject3x4(),grassCoverageOnly); RTR_TIME_END(load,RTR_DETAIL(ReceiverLoad))
#ifdef RTR_VISIBLE_SURFACE_INPUT
    if(usePrefix && hasNormal){
        normal*=rsqrt(normalLengthSquared);
        if(dot(normal,direction)>0)normal=-normal;
        float planeResidual=dot(normal,(receiver.position-origin)-direction*depth);
        if(!(dot(normal,receiver.geometricNormal)>.999 && abs(planeResidual)<=depthError)){
            usePrefix=false;
            continue;
        }
    }
#endif
    return true;
#ifdef RTR_VISIBLE_SURFACE_INPUT
    }
#endif
}
#include "RtrLocalShadowEvidence.hlsli"
#if defined(RTR_SHADOW_RECTANGLE) || defined(RTR_BATCH_NATIVE)
#include "RtrShadowRectangle.hlsli"
#endif
#ifdef RTR_OPAQUE_APERTURE
#include "RtrOpaqueAperture.hlsli"
#endif
float3 RtrShadowRaySample(RayDesc ray,float lightDistance,bool filtering,out uint partialCount,bool finiteAperture=false)
{
    RTR_TIME_BEGIN(shadowRay,rtrTimingLane)
    RtrCount(2);
#ifdef RTR_WORLD_AUDIT
    if(auditRay++==0){AuditF(51,float4(ray.Origin,ray.TMin));AuditF(52,float4(ray.Direction,ray.TMax));}
    PatchRay(ray);AuditOne(320+min(5u,auditKind));
    AuditBin(352,lightDistance>0?uint(min(lightDistance*16,65535.f)):65535u);
    if(rtrTimingLane){float3 axis=WaveActiveSum(ray.Direction);AuditWork(dot(ray.Direction,normalize(axis))>.999?326u:327u);}
    if(filtering)AuditWork(130);if(finiteAperture)AuditWork(131);
#endif
    rtrKnownCoverage=0;
#ifdef RTR_PHOTON_X
    uint sampleIndex=rtrPhotonSample++;
    RtrPhoton(80,float3(sampleIndex,filtering,finiteAperture));
#endif
    RtrPhoton(19,ray.Origin-g.cameraNear.xyz);
    RtrPhoton(20,ray.Direction);
    RtrPhoton(81,float3(ray.TMin,ray.TMax,lightDistance));
    uint mask=RtrQueryMask(2);
#ifdef RTR_BATCH_NATIVE
    bool tryWall=(world.bounceReady.w&128u)!=0&&!rtrWatchLocal&&
        RtrWorldPointSegment(lightDistance,filtering,finiteAperture);
    if(lightDistance>0)RtrBatchWave(12);
    [branch]if(tryWall&&RtrWorldWallBlocks(ray)){
        RtrBatchSum(14,1);
        partialCount=0;
        RTR_TIME_END(shadowRay,RTR_DETAIL(ShadowRay))
        return 0;
    }
#endif
#if defined(RTR_APERTURE_FIELD) || defined(RTR_OPTICAL_TERMINAL_SHADOWS) || defined(RTR_CONTOUR_GAIN_ONLY) || defined(RTR_EXACT_SOLID_SHADOW)
    // At an unfiltered sample a certified double-sided opaque hit proves zero,
    // including on a reflected/refracted light path. A miss still requires the
    // complementary material set, including tinted and alpha-tested casters.
    if(!filtering&&(g.publication.w&64u)!=0
#if defined(RTR_EXACT_SOLID_SHADOW) && !defined(RTR_APERTURE_FIELD) && !defined(RTR_OPTICAL_TERMINAL_SHADOWS) && !defined(RTR_CONTOUR_GAIN_ONLY)
        &&!rtrWatchLocal&&(!rtrCoverageFiltering||(rtrComplexCoverage&&rtrUnresolvedCoverage))
#endif
    ){
#ifdef RTR_OPAQUE_APERTURE
        if(finiteAperture&&RtrApertureProvesOpaque(ray)){partialCount=0;return 0;}
#endif
        RayQuery<RAY_FLAG_FORCE_OPAQUE|RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH|RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> solid;
        solid.TraceRayInline(t_Scene,0,64u,ray);while(solid.Proceed()){}
        if(solid.CommittedStatus()==COMMITTED_TRIANGLE_HIT){
#ifdef RTR_WORLD_AUDIT
            PatchBlocker(uint3(solid.CommittedInstanceIndex(),solid.CommittedGeometryIndex(),solid.CommittedPrimitiveIndex()),solid.CommittedRayT(),1);AuditSum(328,1);
#endif
#ifdef RTR_OPAQUE_APERTURE
            if(finiteAperture)RtrRememberOpaqueAperture(solid.CommittedInstanceIndex(),solid.CommittedGeometryIndex(),solid.CommittedPrimitiveIndex());
#endif
            partialCount=0;return 0;
        }
        mask=128u;
    }
#endif
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> query;query.TraceRayInline(t_Scene,RtrQueryFlags(),mask,ray);float3 visibility=1;
    partialCount=0;float partialCoverage=0;
    uint candidateOrder=0;
    while(query.Proceed())if(query.CandidateType()==CANDIDATE_NON_OPAQUE_TRIANGLE)
    {
        uint instanceIndex=query.CandidateInstanceIndex(),primitive=query.CandidatePrimitiveIndex();
#ifdef RTR_WORLD_AUDIT
        AuditWork(132);
        if(auditCandidate++==0){AuditU(53,uint4(instanceIndex,query.CandidateGeometryIndex(),primitive,asuint(query.CandidateTriangleRayT())));
            AuditF(54,float4(query.CandidateTriangleBarycentrics(),query.CandidateTriangleFrontFace(),auditRay));}
#endif
        RtrPhoton(21,float3(instanceIndex,primitive,query.CandidateTriangleRayT()));
        RtrPhoton(78,float3(query.CandidateGeometryIndex(),query.CandidateTriangleBarycentrics()));
        RtrPhoton(79,float3(candidateOrder++,query.CandidateTriangleFrontFace(),query.CandidateType()));
        RtrInstance data=t_InstanceAttributes[instanceIndex];uint roles=uint(data.rolesVisibility.x);
#ifdef RTR_PHOTON_X
        InstanceData traceInstance=t_Instances[instanceIndex];
        uint traceGeometryIndex=traceInstance.firstGeometryIndex+query.CandidateGeometryIndex();
        GeometryData traceGeometry=t_Geometry[traceGeometryIndex];
        ByteAddressBuffer traceIndices=t_Buffers[NonUniformResourceIndex(traceGeometry.indexBufferIndex)];
        ByteAddressBuffer traceVertices=t_Buffers[NonUniformResourceIndex(traceGeometry.vertexBufferIndex)];
        uint3 traceTri=traceIndices.Load3(traceGeometry.indexOffset+primitive*12);
        RtrPhoton(122,float3(traceGeometryIndex,traceGeometry.vertexBufferIndex,traceGeometry.indexBufferIndex));
        RtrPhoton(123,float3(traceGeometry.positionOffset&255,(traceGeometry.positionOffset>>8)&255,(traceGeometry.positionOffset>>16)&255));
        RtrPhoton(124,float3(traceGeometry.positionOffset>>24,traceGeometry.indexOffset&255,(traceGeometry.indexOffset>>8)&255));
        RtrPhoton(125,float3((traceGeometry.indexOffset>>16)&255,traceGeometry.indexOffset>>24,traceGeometry.numIndices));
        RtrPhoton(126,float3(traceTri));
        [unroll]for(uint corner=0;corner<3;++corner){
            float3 localPosition=RtrPosition(traceVertices,traceGeometry,traceTri[corner]);
            float3 worldPosition=mul(traceInstance.transform,float4(localPosition,1));
            float2 candidateUv=RtrUv(traceVertices,traceGeometry,traceTri[corner]);
            uint3 localBits=asuint(localPosition);
            [unroll]for(uint part=0;part<4;++part){
                float3 encoded=float3((localBits.x>>(part*8))&255,(localBits.y>>(part*8))&255,(localBits.z>>(part*8))&255);
                RtrPhoton(110+corner*4+part,encoded);
            }
            RtrPhoton(93+corner,worldPosition);
            RtrPhoton(105+corner,float3(candidateUv,0));
        }
        RtrPhoton(102,traceInstance.transform[0].xyz);
        RtrPhoton(103,traceInstance.transform[1].xyz);
        RtrPhoton(104,traceInstance.transform[2].xyz);
        RtrPhoton(108,float3(traceInstance.transform[0].w,traceInstance.transform[1].w,traceInstance.transform[2].w));
#endif
        if((roles&2)==0||((roles&16)==0&&!query.CandidateTriangleFrontFace()))continue;
        if(RtrFullOpaqueCoverage(data)){
#ifdef RTR_BATCH_NATIVE
            if(tryWall&&(roles&16u)!=0)
                RtrRememberWall(instanceIndex,query.CandidateGeometryIndex(),primitive);
#endif
#ifdef RTR_WORLD_AUDIT
            PatchBlocker(uint3(instanceIndex,query.CandidateGeometryIndex(),primitive),query.CandidateTriangleRayT(),2);AuditSum(329,1);
#endif
#ifdef RTR_SHADOW_RECTANGLE
#ifdef RTR_SECONDARY_GRASS_GAIN
            bool rememberWall=rtrGrassMaskReceiver;
#else
            bool rememberWall=rtrWatchLocal;
#endif
            if(rememberWall&&lightDistance>0&&!finiteAperture&&(roles&16)!=0)
                RtrRememberWall(instanceIndex,query.CandidateGeometryIndex(),primitive);
#endif
            visibility=0;query.Abort();break;
        }
#ifdef RTR_SPARSE_VISIBILITY
        // Even a transparent texel can change without moving this triangle.
        // Only a miss or an exclusively static, explicitly opaque path is reusable.
        rtrCacheableShadow=false;
#endif
        InstanceData instance=t_Instances[instanceIndex];uint index=instance.firstGeometryIndex+query.CandidateGeometryIndex();
        GeometryData geometry=t_Geometry[index];RtrGeometryAttributes mapping=t_GeometryBaselines[index];
        float ior;uint alphaTestSource;
        MaterialConstants material=RtrMaterial(geometry,primitive,mapping,ior,alphaTestSource);
        float2 bary=query.CandidateTriangleBarycentrics();
#ifdef RTR_RECEIVER_LATTICE
        rtrNonSolidCaster|=alphaTestSource!=0||material.domain!=MaterialDomain_Opaque||material.opacity!=1||
            (material.flags&MaterialFlags_UseOpacityTexture)!=0||data.surfaceVisibility.x!=1||data.rolesVisibility.w!=0;
#endif
        if(rtrWatchLocal&&(alphaTestSource!=0||material.domain!=MaterialDomain_Opaque||material.opacity!=1||
            (material.flags&MaterialFlags_UseOpacityTexture)!=0||data.surfaceVisibility.x!=1||data.rolesVisibility.w!=0)){RTR_SOURCE_EVENT(32);rtrLocalKey=RTR_AMBIGUOUS_LIGHT;}
        // A visited surface has one resolved material for footprint sampling,
        // center opacity/transmission, and the moving coverage classification.
        if(filtering && alphaTestSource!=2){
            RTR_TIME_BEGIN(casterMask,rtrTimingLane)
            float coverage=RtrCandidateCoverage(ray,query.CandidateTriangleRayT(),lightDistance,
                data,instance,geometry,mapping,material,primitive,bary);
            RTR_TIME_END(casterMask,RTR_DETAIL(ShadowCoverage))
            RtrPhoton(23,float3(coverage,alphaTestSource,partialCount));
            if(coverage>=0){
                if(coverage<=1)rtrKnownCoverage=max(rtrKnownCoverage,coverage);
                if(coverage==0)continue;
                if(coverage==1){visibility=0;query.Abort();break;}
                if(coverage>1||++partialCount>=2){
                    partialCount=2;
                    query.Abort();break;
                }
                partialCoverage=coverage;continue;
            }
        }
        float3 transmission;bool opaque;
        RTR_TIME_BEGIN(casterMaterial,rtrTimingLane)
        bool accepted=RtrAcceptCandidateSurface(data,primitive,bary,2,geometry,mapping,material,alphaTestSource,ior,ray.Direction,instance.transform,transmission,opaque);
        RTR_TIME_END(casterMaterial,RTR_DETAIL(ShadowMaterial))
#ifdef RTR_WORLD_AUDIT
        AuditWork(!accepted?133u:opaque?134u:135u);
        if(accepted)PatchBlocker(uint3(instanceIndex,query.CandidateGeometryIndex(),primitive),query.CandidateTriangleRayT(),opaque?3u:4u);
#endif
        if(!accepted)continue;
        RtrPhoton(24,float3(opaque,material.domain,transmission.x));
        if(rtrCoverageFiltering)rtrMovingCoverage|=data.rolesVisibility.w!=0
            ||material.domain==MaterialDomain_AlphaTested||material.domain==MaterialDomain_TransmissiveAlphaTested;
        if(opaque){visibility=0;query.Abort();}else visibility*=transmission;
    }
    RTR_TIME_END(shadowRay,RTR_DETAIL(ShadowRay))
#ifdef RTR_WORLD_AUDIT
    AuditWork(query.CommittedStatus()==COMMITTED_TRIANGLE_HIT?136u:partialCount>0?137u:138u);
    if(query.CommittedStatus()==COMMITTED_TRIANGLE_HIT)PatchBlocker(uint3(query.CommittedInstanceIndex(),query.CommittedGeometryIndex(),query.CommittedPrimitiveIndex()),query.CommittedRayT(),5);
    AuditOne(330+(query.CommittedStatus()==COMMITTED_TRIANGLE_HIT||!any(visibility>0)?0u:partialCount||any(visibility<1)?1u:2u));
    if(auditRay==1)AuditF(55,float4(visibility,partialCoverage));
#endif
    RtrPhoton(82,float3(query.CommittedStatus()==COMMITTED_TRIANGLE_HIT,partialCount,partialCoverage));
    RtrPhoton(83,visibility);
    if(query.CommittedStatus()==COMMITTED_TRIANGLE_HIT)return 0;
    return visibility*(1-partialCoverage);
}
#ifdef RTR_PHOTON_AREA_REFERENCE
// Measure the actual receiver footprint against the same emitter endpoint and TLAS.
// Use independent midpoint grids to expose integration error in the reference itself.
void RtrPhotonAreaReference(RayDesc ray,float lightDistance){
    if(!rtrFollowPhoton || !rtrGrassMaskReceiver || lightDistance<=0)return;
    bool watch=rtrWatchLocal, moving=rtrMovingCoverage;
    float known=rtrKnownCoverage;
    rtrFollowPhoton=false;rtrWatchLocal=false;
    float3 means[2];
    [loop]for(uint level=0;level<2;++level){
        uint side=16u<<level;float3 sum=0;
        [loop]for(uint j=0;j<side*side;++j){
            float2 uv=(float2(j%side,j/side)+.5)/side-.5;
            float3 offset=rtrReceiverDx*uv.x+rtrReceiverDy*uv.y;
            float3 delta=ray.Direction*lightDistance-offset;
            float range=length(delta);RayDesc tap=ray;
            tap.Origin+=offset;tap.Direction=delta/range;
            tap.TMax=max(tap.TMin,range-(lightDistance-ray.TMax));
            uint ignored;sum+=RtrShadowRaySample(tap,range,false,ignored);
        }
        means[level]=sum/(side*side);
    }
    rtrKnownCoverage=known;rtrMovingCoverage=moving;rtrWatchLocal=watch;rtrFollowPhoton=true;
    RtrPhoton(72,means[0]);RtrPhoton(73,means[1]);
}
#endif
#if defined(RTR_SECONDARY_GRASS_GAIN) && defined(RTR_ADAPTIVE_VISIBILITY) && defined(RTR_ORDERED_CHANNEL_LIGHTS) && !defined(RTR_SPARSE_VISIBILITY) && !defined(RTR_PHOTON_X)
#define RTR_GRASS_SHADOW_WINNER_BOUND 1
#endif
float3 RtrShadowRay(RayDesc ray,float lightDistance=0,float3 potential=0,float3 winner=0)
{
#ifdef RTR_PHOTON_AREA_REFERENCE
    RtrPhotonAreaReference(ray,lightDistance);
#endif
#ifdef RTR_SHARED_SHADOW_TRAVERSAL
    // A single compiled candidate traversal serves center, quadrant and hard
    // retries. Keep the original per-pixel order and accumulation, including
    // coverage side effects. This avoids multiple inlined RayQuery/material
    // programs inflating the shader and its live receiver/source state.
    const float2 rotated[4]={float2(.125,.375),float2(-.125,-.375),float2(-.375,.125),float2(.375,-.125)};
    const bool subdivide=lightDistance>0&&rtrGrassMaskReceiver&&rtrCoverageFiltering;
    float3 dx=rtrReceiverDx,dy=rtrReceiverDy,sum=0;
    float upper=1,cap=1,range=lightDistance;
    RayDesc sample=ray;
    bool filtering=rtrCoverageFiltering;
    int tap=-1;
    bool retry=false;
#ifdef RTR_ADAPTIVE_VISIBILITY
    // Probe opposite quadrants first. Only a binary centre with two matching
    // filtered samples can stop early. Never extrapolate transmission or a
    // correlated multilayer fallback from a single diagonal.
    bool uniformPair=false;
    float centerSide=0;
#endif
    RTR_TIME_BEGIN(shadowFallback,false)
    [loop]for(;;){
        uint partial;
        float3 value=RtrShadowRaySample(sample,range,filtering,partial);
        if(tap<0){
            RtrPhoton(50,float3(partial,rtrGrassMaskReceiver,rtrKnownCoverage));
            if(partial<2&&!subdivide)return value;
            if(partial>=2)rtrUnresolvedCoverage=true;
            upper=subdivide?1-rtrKnownCoverage:1;
#ifdef RTR_ADAPTIVE_VISIBILITY
            centerSide=value.x;
            uniformPair=subdivide&&partial==0&&(all(value==0)||all(value==1));
#endif
#if defined(RTR_SECONDARY_GRASS_GAIN) && !defined(RTR_SPARSE_VISIBILITY) && !defined(RTR_PHOTON_X)
            if(upper==0)return 0;
#endif
#ifdef RTR_INTERNAL_GPU_TIMING
            rtrMeasure_shadowFallback=rtrTimingLane;
            if(rtrMeasure_shadowFallback)rtrStart_shadowFallback=RtrTimingClock();
#endif
            RtrPhoton(51,float3(subdivide,upper,lightDistance));
            if(subdivide){rtrReceiverDx=.5*dx;rtrReceiverDy=.5*dy;}
        }else if(!retry){
            RtrPhoton(52,float3(tap,value.x,partial));
#ifdef RTR_ADAPTIVE_VISIBILITY
            uniformPair=uniformPair&&partial==0&&all(value==centerSide);
            if(tap==1&&uniformPair){sum=value*4;break;}
#endif
            if(subdivide&&partial>=2){cap=1-rtrKnownCoverage;filtering=false;retry=true;continue;}
            RtrPhoton(53,value);
            sum+=value;
        }else{
            value=min(value,cap);
            RtrPhoton(53,value);
            sum+=value;
        }
        if(++tap==4)break;
        retry=false;filtering=subdivide;
#ifdef RTR_ADAPTIVE_VISIBILITY
        int quadrant=tap^((tap&1)<<1); // 0,3,2,1; no frame-dependent pattern
#else
        int quadrant=tap;
#endif
        float2 offsetIndex=subdivide?(float2(quadrant&1,quadrant>>1)-.5)*.5:rotated[tap];
        float3 offset=dx*offsetIndex.x+dy*offsetIndex.y;
        sample=ray;sample.Origin+=offset;range=lightDistance;
        if(lightDistance>0){float3 delta=ray.Direction*lightDistance-offset;range=length(delta);sample.Direction=RtrNormalize(delta);
            sample.TMax=max(.002,range-(lightDistance-ray.TMax));}
    }
    rtrReceiverDx=dx;rtrReceiverDy=dy;
    RTR_TIME_END(shadowFallback,RTR_DETAIL(ShadowFallback))
    return min(sum*.25,upper);
#else
    uint partial;float3 center=RtrShadowRaySample(ray,lightDistance,rtrCoverageFiltering,partial);
    RtrPhoton(50,float3(partial,rtrGrassMaskReceiver,rtrKnownCoverage));
    bool grassFootprint=lightDistance>0 && rtrGrassMaskReceiver && rtrCoverageFiltering;
#if defined(RTR_ADAPTIVE_VISIBILITY) && defined(RTR_SECONDARY_GRASS_GAIN)
    // The packet has five independently filtered display rays. A resolved
    // single caster already integrated the full footprint; only intersecting
    // masks still require the four correlated sub-footprints below.
    if(partial<2)return center;
#else
    if(partial<2 && !grassFootprint)return center;
#endif
    if(partial>=2)rtrUnresolvedCoverage=true;
    const float2 offsets[4]={float2(.125,.375),float2(-.125,-.375),float2(.375,-.125),float2(-.375,.125)};
    // Subdivide the original receiver footprint, not a fixed world-space grid.
    // Multiple overlapping masks need correlated rays; a measured mask alone
    // still supplies an upper bound on the fraction of light transmitted.
    bool subdivide=lightDistance>0 && rtrGrassMaskReceiver && rtrCoverageFiltering;
    float upper=subdivide?1-rtrKnownCoverage:1;
#if !defined(RTR_SPARSE_VISIBILITY) && !defined(RTR_PHOTON_X)
    // A proven zero cap fixes min(sum/4, upper) for every possible set of
    // child visibilities. For coarse primary lighting the centre has already
    // recorded unresolved coverage; don't create a stronger reuse certificate
    // by skipping child rays. 1x keeps its existing branch and metadata.
#if defined(RTR_SECONDARY_GRASS_GAIN)
    const bool adaptiveCap=true;
#elif defined(RTR_DISPLAY_RECEIVER) || defined(RTR_NATIVE_EXTERIOR_MEDIUM) || defined(RTR_OPTICAL_TERMINAL_SHADOWS)
    const bool adaptiveCap=false;
#else
    const bool adaptiveCap=partial>=2 && all(g.opticalViewport.xy>=g.grid.xy)
        && any(g.opticalViewport.xy>g.grid.xy) && !rtrWatchLocal;
#endif
    [branch]if(adaptiveCap&&upper==0)return 0;
#endif
#ifdef RTR_GRASS_SHADOW_WINNER_BOUND
    // The centre may establish a positive coverage cap as well. If even
    // that cap cannot improve either active channel maximum, the remaining
    // coverage queries cannot change the result. Zero potential is the
    // sentinel for callers outside the channel-maximum source evaluator.
    [branch]if(subdivide&&upper<1&&any(potential>0)&&all(potential*upper<=winner))return 0;
#endif
    RTR_TIME_BEGIN(shadowFallback,rtrTimingLane)
    RtrPhoton(51,float3(subdivide,upper,lightDistance));
    float3 dx=rtrReceiverDx,dy=rtrReceiverDy,sum=0;
    if(subdivide){rtrReceiverDx=.5*dx;rtrReceiverDy=.5*dy;}
    [loop]for(uint i=0;i<4;i++){
        float2 tap=subdivide?(float2(i&1,i>>1)-.5)*.5:offsets[i];
        float3 offset=dx*tap.x+dy*tap.y;RayDesc sample=ray;sample.Origin+=offset;
        float range=lightDistance;
        if(lightDistance>0){float3 delta=ray.Direction*lightDistance-offset;range=length(delta);sample.Direction=RtrNormalize(delta);
            sample.TMax=max(.002,range-(lightDistance-ray.TMax));}
        uint unresolved;float3 v=RtrShadowRaySample(sample,range,subdivide,unresolved);
        RtrPhoton(52,float3(i,v.x,unresolved));
        if(subdivide && unresolved>=2){float cap=1-rtrKnownCoverage;
#if defined(RTR_SECONDARY_GRASS_GAIN) && !defined(RTR_SPARSE_VISIBILITY) && !defined(RTR_PHOTON_X)
            // A zero cap already determines this quadrant's RGB.
            if(cap==0)v=0;
            else
#endif
            {v=RtrShadowRaySample(sample,range,false,unresolved);v=min(v,cap);}
        }
        RtrPhoton(53,v);
        sum+=v;
#if !defined(RTR_SPARSE_VISIBILITY) && !defined(RTR_PHOTON_X)
        // Visibility is nonnegative. Once every channel hits the clamp,
        // the unvisited quadrants cannot change the packet's RGB. At a
        // coarse primary we only do this after its current-only flag is set.
        if(adaptiveCap&&i<3&&all(sum*.25>=upper))break;
#endif
#ifdef RTR_GRASS_SHADOW_WINNER_BOUND
        // After three taps only one value in [0,1] can still be added.
        // Use the same last addition and scale as the actual accumulator;
        // the final contribution is bounded channel by channel, with no
        // assumption about the last caster's mask or transmission.
        if(i==2&&any(potential>0)&&all(potential*min((sum+1.)*.25,upper)<=winner)){
            sum=0;
            break;
        }
#endif
    }
    rtrReceiverDx=dx;rtrReceiverDy=dy;
    RTR_TIME_END(shadowFallback,RTR_DETAIL(ShadowFallback))
    return min(sum*.25,upper);
#endif
}
RayDesc RtrOrdinaryShadowSegment(RtrReceiver receiver,float3 direction,inout float distance)
{
    RayDesc ray;ray.Origin=receiver.position+receiver.geometricNormal*g.gi.z;
    // Preserve a finite emitter's endpoint after offsetting the ray origin.
    // Otherwise projectively coincident cutouts sample different texels.
    if(distance<1e19){float3 delta=receiver.position+direction*distance-ray.Origin;distance=length(delta);direction=delta/distance;}
    ray.Direction=direction;ray.TMin=g.gi.z;ray.TMax=max(g.gi.z,distance-g.gi.z*2);
    return ray;
}
float3 RtrShadow(RtrReceiver receiver,float3 direction,float distance)
{
    RayDesc ray=RtrOrdinaryShadowSegment(receiver,direction,distance);
    return RtrShadowRay(ray,distance<1e19?distance:0);
}
#include "RtrSupportRayOrigin.hlsli"
#include "RtrEmitterVisibility.hlsli"
#ifdef RTR_APERTURE_FIELD
#include "RtrApertureField.hlsli"
#endif
#if defined(RTR_CONTOUR_GAIN_ONLY) && !defined(RTR_OPAQUE_APERTURE)
// Private to one display footprint. A centre visibility is never reconstructed:
// hard edges, cutouts, tinted transmission and attenuation are measured at each tap.
// Only the finite-source lobe can be shared between close coplanar receivers.
struct RtrLobeAnchor {uint light;float3 position,normal,hard,soft;};
static RtrLobeAnchor rtrLobes[8];
#endif
// The apparent size of a finite emitter is a display-space decision. Reducing
// the ray grid must not turn a resolved penumbra into a binary centre shadow.
float RtrEmitterResolveWeight(float distance)
{
    uint height=g.opticalViewport.y!=0?g.opticalViewport.y:g.grid.y;
    return 1-smoothstep(.020,.031,distance/max(float(height),1.));
}

// Keep a resolved box aperture near the source, even for a distant camera.
// Fade the extra work when the projected diameter becomes subpixel or the
// source subtends a small angle at the receiver (distance in source radii).
float RtrNearFieldWeight(float eyeDistance,float sourceDistance,float radius)
{
    float height=g.opticalViewport.y!=0?g.opticalViewport.y:g.grid.y;
    float diameter=radius*height/max(eyeDistance*abs(g.inverseClip[1][1]),1e-5);
    return smoothstep(1.,4.,diameter)*(1.-smoothstep(4.*radius,8.*radius,sourceDistance));
}

// Tangential offsets from the tap to the centre of its own emitter. Never
// send absolute positions through the half-precision contour output.
static float3 rtrEmitterFace;

float3 RtrSupportShadow(RtrReceiver receiver,RtrSource source,float3 direction,float distance,uint visibilityMode,uint slot,
    float3 potential=0,float3 winner=0)
{
    RayDesc ray;
#ifdef RTR_WORLD_OPTICAL_LIBRARY
    // Construct the original segment for each source type before entering
    // the single expensive traversal. Ordinary lights have no aperture.
    if(visibilityMode==0){
        ray=RtrOrdinaryShadowSegment(receiver,direction,distance);
        if(distance>=1e19)distance=0;
    }else{
#endif
    float minimum;float3 origin=RtrSupportRayOrigin(receiver.position,receiver.geometricNormal,receiver.normal,minimum);
    float3 delta=source.position.xyz-origin;distance=length(delta);direction=delta/distance;
    float end;
    float radius=(uint(source.identity.w)&16)!=0?source.cone.x:source.extent.x;
    if(visibilityMode==2)end=max(.002,distance-radius-.004);
    else {
        // Stop immediately before the emitter's first box face. A fixed
        // world-unit gap drops adjacent blockers at grazing angles, creating
        // a bright projected line even when both faces of a corner are closed.
        float3 entry=(abs(delta)-source.extent.xyz)/max(abs(direction),1e-30);
        end=max(entry.x,max(entry.y,entry.z));
        if(end<=.001)return 1;
        end=asfloat(asuint(end)-min(asuint(end)-asuint(.001f),8u));
    }
    ray.Origin=origin;ray.Direction=direction;
    ray.TMin=minimum;ray.TMax=end;
#ifdef RTR_WORLD_OPTICAL_LIBRARY
    }
#endif
#if defined(RTR_SHADOW_RECTANGLE) && defined(RTR_SECONDARY_GRASS_GAIN)
    // Only the RGB-only grass packet may skip the entire filtered query.
    // Primary centre rays also publish coverage and local edge evidence.
    [branch]if(rtrWallAxis<3&&RtrWallHidesSource(ray,delta,distance))return 0;
#endif
    float3 center=1;
#if RTR_APERTURE_BUILD
    // All active wave lanes are evaluating the same receiver and emitter.
    if(WaveIsFirstLane())center=RtrShadowRay(ray,distance);
    center=WaveReadLaneFirst(center);
    rtrHardTap=center;
    rtrComplexCoverage=WaveActiveAnyTrue(rtrComplexCoverage);
    rtrUnresolvedCoverage=WaveActiveAnyTrue(rtrUnresolvedCoverage);
    rtrMovingCoverage=WaveActiveAnyTrue(rtrMovingCoverage);
#else
    center=RtrShadowRay(ray,distance,potential,winner);
#endif
#ifdef RTR_WORLD_OPTICAL_LIBRARY
    if(visibilityMode==0)return center;
#endif
    if(rtrWatchLocal && (g.grid.z&256)!=0){
#if RTR_APERTURE_BUILD
        float3 soft=RtrEmitterVisibility(ray,source,visibilityMode,center);
        if(slot<16777215u&&(all(center==0)||all(center==1))&&!rtrComplexCoverage&&!rtrMovingCoverage)
            rtrApertureSources[slot%RTR_APERTURE_LIGHT_BUCKETS]=float4(soft,float(slot+1)*(center.x==0?-1:1));
        return soft;
#else
#ifdef RTR_APERTURE_FIELD
        if(rtrUseMeasuredCenter)return center;
#endif
        float resolve=RtrEmitterResolveWeight(receiver.distance);
        if(visibilityMode==1){
            float inscribed=min(source.extent.x,min(source.extent.y,source.extent.z));
            if(inscribed>0)resolve=max(resolve,RtrNearFieldWeight(receiver.distance,distance,inscribed));
        }
        [branch]if(resolve>0){
#if defined(RTR_APERTURE_FIELD) && defined(RTR_CONTOUR_GAIN_ONLY)
            float3 measured;
            if(slot<16777215u&&!rtrComplexCoverage&&!rtrMovingCoverage&&RtrReadSourceAperture(receiver,slot,center,measured))
                return lerp(center,measured,resolve);
#endif
#if defined(RTR_CONTOUR_GAIN_ONLY) && !defined(RTR_OPAQUE_APERTURE)
            uint bucket=slot&7u;
            RtrLobeAnchor anchor=rtrLobes[bucket];float3 shift=ray.Origin-anchor.position;
            float radius=visibilityMode==1?min(source.extent.x,min(source.extent.y,source.extent.z)):
                (((uint(source.identity.w)&16)&&source.cone.y<=-2)?-2-source.cone.y:source.extent.x);
            if(anchor.light==slot+1&&all(anchor.normal==receiver.geometricNormal)&&all(anchor.hard==center)&&
               abs(dot(shift,anchor.normal))<.0001&&dot(shift,shift)<radius*radius*.0025)
                return lerp(center,anchor.soft,resolve);
            float3 soft=RtrEmitterVisibility(ray,source,visibilityMode,center);
            anchor.light=slot+1;anchor.position=ray.Origin;anchor.normal=receiver.geometricNormal;
            anchor.hard=center;anchor.soft=soft;rtrLobes[bucket]=anchor;
            return lerp(center,soft,resolve);
#else
            return lerp(center,RtrEmitterVisibility(ray,source,visibilityMode,center),resolve);
#endif
        }
#endif
    }
    return center;
}
bool RtrBoundsSupport(float3 delta,float radius,bool linearL1)
{
    // The expanded squared bound is conservative, including near-boundary
    // roundoff. Actual source shape/radius/attenuation is still evaluated at leaves.
    // An all-L1 subtree has the tighter taxicab support of its emitting AABB.
    // The header enables this only when every represented source uses L1;
    // mixed and inverse-square fields keep their original Euclidean bound.
    if(linearL1)return radius>0&&dot(delta,float3(1,1,1))<=radius*1.000004;
    return radius>0&&all(delta<=radius)&&dot(delta,delta)<=radius*radius*1.000004;
}
bool RtrSupport(RtrNode node,float3 position,bool linearL1){
    return RtrBoundsSupport(max(max(node.lower.xyz-position,position-node.left.xyz),0),node.upper.z,linearL1);
}
#ifndef RTR_LIGHT_GROUP_CAPACITY
#define RTR_LIGHT_GROUP_CAPACITY 32
#endif
#ifndef RTR_MAX_COMPOSITION
#define RTR_MAX_COMPOSITION 0
#endif
#if RTR_MAX_COMPOSITION == 1 && RTR_LIGHT_GROUP_CAPACITY <= 4 && !RTR_WORK_STATISTICS
#define RTR_SOURCE_HISTORY 1
Texture2DArray<uint> t_SourceWinners : register(t0,space3);
RWTexture2DArray<uint> u_SourceWinners : register(u0,space3);
static uint2 rtrSourcePixel=0;
#else
#define RTR_SOURCE_HISTORY 0
#endif
void RtrSetSourcePixel(uint2 pixel){
#if RTR_SOURCE_HISTORY
    rtrSourcePixel=pixel;
#endif
}
uint RtrSourceGroup(RtrSource source){
#if RTR_LIGHT_GROUP_CAPACITY == 1
    return 0;
#else
    return uint(source.cone.z);
#endif
}
#if RTR_LIGHT_GROUP_CAPACITY == 1
#define RTR_SINGLE_SOURCE_GROUP 1
#endif
struct RtrSourceGroups
{
#if RTR_MAX_COMPOSITION != 2
    float3 maxima[RTR_LIGHT_GROUP_CAPACITY];float scores[RTR_LIGHT_GROUP_CAPACITY];uint2 keys[RTR_LIGHT_GROUP_CAPACITY];uint mask;
#endif
#if RTR_SOURCE_HISTORY
    uint slots[RTR_LIGHT_GROUP_CAPACITY];
#endif
#if RTR_MAX_COMPOSITION != 1
    float3 channels[RTR_LIGHT_GROUP_CAPACITY];uint channelMask;
#if defined(RTR_CONTOUR_LIGHT_SET) && RTR_MAX_COMPOSITION == 2 && RTR_LIGHT_GROUP_CAPACITY == 1
    uint3 channelWinners[RTR_LIGHT_GROUP_CAPACITY];
#endif
#if RTR_MAX_COMPOSITION == 0
    float3 sum;
#endif
#endif
};
#if defined(RTR_CONTOUR_LIGHT_SET) && RTR_MAX_COMPOSITION == 2 && RTR_LIGHT_GROUP_CAPACITY == 1
// The nine contour samples share one shader invocation. Carry only winner IDs
// between samples; each ID is re-evaluated at the new receiver before it can
// prune the conservative light tree.
static uint3 rtrContourAllSeeds;
static uint3 rtrContourDynamicSeeds;
static bool rtrContourSeedsValid;
void RtrResetContourSeeds(){rtrContourSeedsValid=false;}
bool RtrContourSeedContains(uint slot){
    uint encoded=slot+1;
    return rtrContourSeedsValid&&(any(rtrContourAllSeeds==encoded)||any(rtrContourDynamicSeeds==encoded));
}
#endif
bool RtrCanImprove(RtrSourceGroups groups,RtrSource source,float3 upper)
{
#if RTR_APERTURE_BUILD
    if(any(upper>rtrHardWinner))return true;
#endif
    uint composition=uint(source.cone.w),group=RtrSourceGroup(source),bit=1u<<group;
#if RTR_MAX_COMPOSITION != 1
#if RTR_MAX_COMPOSITION == 0
    if(composition==0)return any(upper>0);
    if(composition==2)
#endif
        return (groups.channelMask&bit)==0||any(upper>groups.channels[group]);
#endif
#if RTR_MAX_COMPOSITION != 2
    if((groups.mask&bit)==0)return true;
    float score=dot(upper,float3(.2126,.7152,.0722));uint2 key=asuint(source.identity.zy),old=groups.keys[group];
    return score>groups.scores[group]||(score==groups.scores[group]&&(key.x<old.x||(key.x==old.x&&key.y<old.y)));
#endif
}
void RtrAccumulate(inout RtrSourceGroups groups,RtrSource source,float3 contribution,uint slot)
{
    uint composition=uint(source.cone.w),group=RtrSourceGroup(source),bit=1u<<group;
#if RTR_MAX_COMPOSITION != 1
#if RTR_MAX_COMPOSITION == 0
    if(composition==0){groups.sum+=contribution;return;}
    if(composition==2)
#endif
    {
#if defined(RTR_CONTOUR_LIGHT_SET) && RTR_MAX_COMPOSITION == 2 && RTR_LIGHT_GROUP_CAPACITY == 1
        bool first=(groups.channelMask&bit)==0;
        uint3 winners=groups.channelWinners[group];
        if((first||contribution.x>groups.channels[group].x)&&contribution.x>0)winners.x=slot+1;
        if((first||contribution.y>groups.channels[group].y)&&contribution.y>0)winners.y=slot+1;
        if((first||contribution.z>groups.channels[group].z)&&contribution.z>0)winners.z=slot+1;
        groups.channelWinners[group]=winners;
#endif
        groups.channels[group]=(groups.channelMask&bit)==0?contribution:max(groups.channels[group],contribution);groups.channelMask|=bit;return;
    }
#endif
#if RTR_MAX_COMPOSITION != 2
    uint2 key=asuint(source.identity.zy);bool replace=(groups.mask&bit)==0;float score=dot(contribution,float3(.2126,.7152,.0722));
    if(!replace){float old=groups.scores[group];
        replace=score>old||(score==old&&(key.x<groups.keys[group].x||(key.x==groups.keys[group].x&&key.y<groups.keys[group].y)));}
    if(replace){groups.maxima[group]=contribution;groups.scores[group]=score;groups.keys[group]=key;groups.mask|=bit;
#if RTR_SOURCE_HISTORY
        groups.slots[group]=slot+1;
#endif
    }
#endif
}
float3 RtrGroupTotal(RtrSourceGroups groups)
{
#if RTR_LIGHT_GROUP_CAPACITY == 1 && RTR_MAX_COMPOSITION == 2
    return groups.channels[0];
#else
    float3 result=0;
#if RTR_MAX_COMPOSITION == 0
    result=groups.sum;
#endif
#if RTR_MAX_COMPOSITION != 2
    uint mask=groups.mask;
    while(mask!=0){uint group=firstbitlow(mask);mask&=mask-1;result+=groups.maxima[group];}
#endif
#if RTR_MAX_COMPOSITION != 1
    uint channelMask=groups.channelMask;while(channelMask!=0){uint group=firstbitlow(channelMask);channelMask&=channelMask-1;result+=groups.channels[group];}
#endif
    return result;
#endif
}
float3 RtrNodeUpperBound(RtrNode node,float3 position,bool linearL1)
{
    float3 delta=max(max(node.lower.xyz-position,position-node.left.xyz),0);
#if RTR_LIGHT_GROUP_CAPACITY == 1 && RTR_MAX_COMPOSITION == 2
    if(!linearL1){
        // Chebyshev distance never exceeds Euclidean distance. Omitting inverse
        // square and sublinear falloff keeps this RGB upper bound conservative.
        float distance=max(delta.x,max(delta.y,delta.z));
        float attenuation=saturate(1-distance/node.upper.z);
        if(node.right.y<=1)attenuation=1;
        return float3(node.upper.xy,node.right.x)*attenuation*1.00001+1e-12;
    }
    float distance=dot(delta,float3(1,1,1));
    float attenuation=saturate(1-distance/node.upper.z);
#else
    float distance=linearL1?dot(delta,float3(1,1,1)):length(delta);
    float attenuation=saturate(1-distance/node.upper.z);
    [branch]if(!linearL1){
        attenuation=RtrFalloff(attenuation,abs(node.right.y));
        if(node.right.y>0)attenuation/=max(distance*distance,1);
    }
#endif
    return float3(node.upper.xy,node.right.x)*attenuation*1.00001+1e-12;
}
uint RtrNodeWinnerMask(RtrSourceGroups groups,uint composition)
{
#if RTR_MAX_COMPOSITION == 2
    return groups.channelMask;
#elif RTR_MAX_COMPOSITION == 1
    return groups.mask;
#else
    return composition==2?groups.channelMask:groups.mask;
#endif
}
bool RtrNodeHasUnseenGroup(uint mask,RtrSourceGroups groups,uint composition)
{
#if RTR_LIGHT_GROUP_CAPACITY == 1 && RTR_MAX_COMPOSITION == 2
    return mask!=0 && groups.channelMask==0;
#else
    return (mask&~RtrNodeWinnerMask(groups,composition))!=0;
#endif
}
bool RtrNodeCanImprove(uint mask,float3 upper,RtrSourceGroups groups,uint composition)
{
#if RTR_APERTURE_BUILD
    if(any(upper>rtrHardWinner))return true;
#endif
#if RTR_LIGHT_GROUP_CAPACITY == 1 && RTR_MAX_COMPOSITION == 2
    if(mask!=0&&groups.channelMask==0)return true;
    return any(upper>groups.channels[0]);
#else
    if((mask&~RtrNodeWinnerMask(groups,composition))!=0)return true;
    while(mask!=0){uint group=firstbitlow(mask);mask&=mask-1;
#if RTR_MAX_COMPOSITION != 1
#if RTR_MAX_COMPOSITION == 0
        if(composition==2){if(any(upper>groups.channels[group]))return true;}
        else
#else
        if(any(upper>groups.channels[group]))return true;
#endif
#endif
#if RTR_MAX_COMPOSITION != 2
        if(dot(upper,float3(.2126,.7152,.0722))>=groups.scores[group])return true;
#endif
    }
    return false;
#endif
}
// Each declared composition/group is independent, including the dynamic-only
// subset used by the default baseline correction. Visibility precedes selection.
#ifdef RTR_PAGE_PIPELINE
// Only one live relationship per receiver. Keep candidate and static
// coverage side effects in tree order, before the visibility operation.
struct RtrPendingSource {
    uint slot;float3 contribution,direction;float distance,visibilityDistance,incidence;
    bool insideSupport,isDynamic,ready;
};
static RtrPendingSource rtrPending;
void RtrPrepareSource(RtrReceiver receiver,uint slot,bool separateDynamic,inout RtrSourceGroups allSources,inout RtrSourceGroups dynamicSources,
#else
void RtrEvaluateSource(RtrReceiver receiver,uint slot,bool separateDynamic,inout RtrSourceGroups allSources,inout RtrSourceGroups dynamicSources,
#endif
    inout bool staticCovered,bool needStaticCoverage)
{
    RtrSource source=t_Sources[slot+1];float3 origin=source.position.xyz;
#ifdef RTR_WORLD_TRIAL
    if(trialList&&WorldTrial()==13){if(trialCount<12)u_Work.Store(trialList+4+4*trialCount,slot);++trialCount;}
#endif
#ifdef RTR_WORLD_AUDIT
    PatchSource(slot);AuditSum(488,1);
    ++focusEvalCount;FocusWave(650,slot);
    FocusSample(655+uint((uint(source.identity.w)&1)!=0)+2*uint(needStaticCoverage&&!staticCovered));
    AuditWork(140);
    if(auditSource++==0){AuditF(44,source.position);AuditF(45,source.color);AuditF(46,source.identity);AuditF(47,source.direction);}
    if(auditSource<=4)AuditU(39+auditSource,uint4(slot,asuint(source.identity.x),auditRays,asuint(source.identity.w)));
#endif
    if(source.position.w==1)origin=clamp(receiver.position,origin-source.extent.xyz,origin+source.extent.xyz);
    float3 delta=origin-receiver.position;
    bool isLinear=(uint(source.identity.w)&2)!=0,isDynamic=separateDynamic&&(uint(source.identity.w)&1)!=0;
    float attenuation=0;
    [branch] if(isLinear){
        attenuation=saturate(1-dot(abs(delta),float3(1,1,1))/source.direction.w);
        float3 upper=source.color.rgb*source.color.w*attenuation;
        if(any(upper>0))RtrLocalCandidate(RtrSparseEdgeKey(slot));
        if(!needStaticCoverage||staticCovered)
            if(!RtrCanImprove(allSources,source,upper)&&(!isDynamic||!RtrCanImprove(dynamicSources,source,upper))){
#ifdef RTR_WORLD_AUDIT
                FocusSample(660);
#endif
                RTR_SOURCE_EVENT(64);return;}
    }
    float distance=length(delta);
#ifdef RTR_WORLD_AUDIT
    if(distance>=source.direction.w){AuditWork(141);FocusSample(661);}
#endif
    if(distance>=source.direction.w)return;
    uint visibilityMode=(uint(source.identity.w)>>2)&3;bool centerSupport=visibilityMode!=0;
    float3 centerDelta=source.position.xyz-receiver.position;
    float visibilityRadius=(uint(source.identity.w)&16)!=0?source.cone.x:source.extent.x;
    // A receiver outside a box must keep the hemisphere and occlusion tests.
    // Inflating the box turns adjacent, non-emissive faces into full-bright contacts.
    bool insideSupport=centerSupport&&(visibilityMode==2?length(centerDelta)<=visibilityRadius+.005:all(abs(centerDelta)<=source.extent.xyz));
    if(insideSupport&&visibilityMode==1&&all(source.extent.xyz==.5)&&rtrWatchLocal){
        float3 n=abs(receiver.geometricNormal);
        if(dot(receiver.geometricNormal,centerDelta)<-.4999){
            if(n.x>.99999)rtrEmitterFace=float3(-5,centerDelta.yz);
            if(n.y>.99999)rtrEmitterFace=float3(-6,centerDelta.xz);
            if(n.z>.99999)rtrEmitterFace=float3(-7,centerDelta.xy);
        }
    }
    float3 visibilityDelta=centerSupport?source.position.xyz-receiver.position:delta;
    float visibilityDistance=length(visibilityDelta);
    float3 direction=visibilityDistance>1e-5?visibilityDelta/visibilityDistance:receiver.normal;
    float incidence=dot(receiver.normal,direction);
    bool outsideHemisphere=!insideSupport&&incidence<=(centerSupport?.0001:0)&&receiver.scattering<=0;
#ifdef RTR_WORLD_AUDIT
    if(outsideHemisphere)AuditWork(142);if(insideSupport)AuditWork(143);if(isDynamic)AuditWork(144);
    if(outsideHemisphere){AuditSum(333,1);if(needStaticCoverage&&!staticCovered&&(uint(source.identity.w)&1)==0)AuditSum(334,1);}
    if(receiver.scattering>0)AuditSum(335,1);
    if(outsideHemisphere)FocusSample(needStaticCoverage?663:662);
#endif
    RtrPhoton(162,float3(slot&2047,slot>>11,source.identity.w));
    RtrPhoton(163,float3(incidence,insideSupport,outsideHemisphere));
    RtrPhoton(164,direction);RtrPhoton(165,centerDelta);RtrPhoton(166,source.extent.xyz);
    RtrPhoton(167,float3(distance,source.direction.w,source.color.w));RtrPhoton(168,source.color.rgb);
#ifdef RTR_POINT_SOURCE_TRACE
    if(outsideHemisphere){RTR_SOURCE_EVENT(256);}if(insideSupport){RTR_SOURCE_EVENT(512);}
    if(source.identity.x<=0){RTR_SOURCE_EVENT(1024);}
#endif
#ifdef RTR_TERMINAL_PROBE
    if(rtrProbeSelected&&centerSupport&&all(abs(centerDelta)<=source.extent.xyz+.02))
        RTR_TERMINAL_PROBE(28,slot,float4(abs(centerDelta)-source.extent.xyz,
            float((insideSupport?1:0)|(outsideHemisphere?2:0))));
#endif
    if(!needStaticCoverage&&outsideHemisphere)return;
    [branch] if(!isLinear)attenuation=RtrFalloff(saturate(1-distance/source.direction.w),source.extent.w)/max(distance*distance,1);
    if(source.position.w==2){float cosine=dot(source.direction.xyz,-direction);
        attenuation*=source.cone.x==source.cone.y?step(source.cone.y,cosine):smoothstep(source.cone.y,source.cone.x,cosine);}
    float3 contribution=source.color.rgb*source.color.w*attenuation;
    RtrPhoton(169,contribution);
    if(!isLinear&&any(contribution>0))RtrLocalCandidate(RtrSparseEdgeKey(slot));
    // Coverage is a support property before visibility. A fully occluded static
    // source must still replace its baked host contribution, while a missing
    // static capture must leave unrelated host illumination intact.
#ifdef RTR_WORLD_AUDIT
    if(outsideHemisphere&&needStaticCoverage&&!staticCovered&&(uint(source.identity.w)&1)==0&&any(contribution>0))AuditSum(336,1);
#endif
    if(needStaticCoverage&&(uint(source.identity.w)&1)==0&&any(contribution>0))staticCovered=true;
    if(outsideHemisphere)return;
    if(!isLinear||source.position.w==2)
        if(!RtrCanImprove(allSources,source,contribution)&&(!isDynamic||!RtrCanImprove(dynamicSources,source,contribution))){
#ifdef RTR_WORLD_AUDIT
            FocusSample(664);
#endif
            RTR_SOURCE_EVENT(128);return;}
#ifdef RTR_PAGE_PIPELINE
    rtrPending.slot=slot;rtrPending.contribution=contribution;rtrPending.direction=direction;
    rtrPending.distance=distance;rtrPending.visibilityDistance=visibilityDistance;rtrPending.incidence=incidence;
    rtrPending.insideSupport=insideSupport;rtrPending.isDynamic=isDynamic;rtrPending.ready=true;
}
void RtrFinishSource(RtrReceiver receiver,inout RtrSourceGroups allSources,inout RtrSourceGroups dynamicSources){
    uint slot=rtrPending.slot;RtrSource source=t_Sources[slot+1];
    uint visibilityMode=(uint(source.identity.w)>>2)&3;bool centerSupport=visibilityMode!=0;
    float3 contribution=rtrPending.contribution,direction=rtrPending.direction;
    float distance=rtrPending.distance,visibilityDistance=rtrPending.visibilityDistance,incidence=rtrPending.incidence;
    bool insideSupport=rtrPending.insideSupport,isDynamic=rtrPending.isDynamic;
    rtrPending.ready=false;
#endif
#if RTR_APERTURE_BUILD
    float3 potential=contribution;rtrHardTap=1;
#endif
    if(source.identity.x>0&&!insideSupport&&any(contribution!=0)){
#ifdef RTR_WORLD_AUDIT
        pressureBlock=0;PressureWave(224);
        AuditWork(145);if(auditSource==1)AuditF(48,float4(contribution,attenuation));
        AuditSum(489,1);
        bool couldWin=RtrCanImprove(allSources,source,contribution)||(isDynamic&&RtrCanImprove(dynamicSources,source,contribution));
        AuditSum(490,uint(!couldWin));AuditSum(491,uint(!couldWin&&(needStaticCoverage||rtrWatchLocal||rtrCoverageFiltering)));
        float unshadowed=max(contribution.x,max(contribution.y,contribution.z));
        ++focusShadowCount;FocusWave(665,slot);
        FocusSample(672+FocusBucket(unshadowed));
        FocusSample(680+uint(couldWin)+2*uint(needStaticCoverage)+4*uint(rtrCoverageFiltering));
        AuditSlotDetail(0,asuint(unshadowed));
        AuditOne(492+(unshadowed<.0001?0u:unshadowed<.001?1u:unshadowed<.01?2u:3u));
#endif
#if RTR_APERTURE_BUILD
        // Every visibility segment lies inside the convex hull of its origins
        // and the emitter. Include even occluded/losing sources: a moving
        // blocker can uncover them on the next frame.
        float3 extent=abs(source.extent.xyz);
        if(visibilityMode==2){
            float supportRadius=(uint(source.identity.w)&16)?source.cone.x:source.extent.x;
            float emitterRadius=(uint(source.identity.w)&16)&&source.cone.y<=-2?-2-source.cone.y:source.extent.x;
            extent=max(source.extent.x,max(supportRadius,emitterRadius)).xxx;
        }
        pathLo=min(pathLo,source.position.xyz-extent);pathHi=max(pathHi,source.position.xyz+extent);
#endif
        float3 visibility=1;
        RtrPhoton(17,float3(slot,visibilityDistance,attenuation));
        RtrPhoton(18,contribution);
        RtrPhoton(54,float3(centerSupport,visibilityMode,source.extent.x));
        RTR_TIME_BEGIN(sourceVisibility,rtrTimingLane)
#ifdef RTR_WORLD_AUDIT
        uint savedKind=auditKind;auditKind=1;
#endif
#ifdef RTR_WORLD_TRIAL
    if(WorldTrial()!=4&&WorldTrial()!=17){
#endif
#ifdef RTR_WORLD_OPTICAL_LIBRARY
        if(centerSupport||distance>1e-5)
            visibility=RtrSupportShadow(receiver,source,direction,centerSupport?visibilityDistance:distance,visibilityMode,slot);
#else
#ifdef RTR_GRASS_SHADOW_WINNER_BOUND
        if(centerSupport){
            float3 winner=allSources.channels[0];
            if(isDynamic)winner=min(winner,dynamicSources.channels[0]);
            visibility=RtrSupportShadow(receiver,source,direction,visibilityDistance,visibilityMode,slot,contribution,winner);
        }
#else
        if(centerSupport)visibility=RtrSupportShadow(receiver,source,direction,visibilityDistance,visibilityMode,slot);
#endif
        else if(distance>1e-5){visibility=RtrShadow(receiver,direction,distance);
#if RTR_APERTURE_BUILD
            rtrHardTap=visibility;
#endif
        }
#endif
#ifdef RTR_WORLD_TRIAL
        }
#endif
#ifdef RTR_WORLD_AUDIT
        auditKind=savedKind;
#endif
        RTR_TIME_END(sourceVisibility,RTR_DETAIL(SourceShadow))
        if(centerSupport||source.position.w==0)RtrLocalVisibility(RtrSparseEdgeKey(slot),visibility,contribution);
#ifdef RTR_POINT_SOURCE_TRACE
        else {RTR_SOURCE_EVENT(2048);}
#endif
        RtrPhoton(27,visibility);
#ifdef RTR_WORLD_AUDIT
        if(auditSource==1)AuditF(49,float4(visibility,incidence));
        if(!any(visibility>0))AuditWork(146);
        AuditVisibilityBin(496,visibility);AuditSlotDetail(1,AuditVisibility(visibility));
        uint shadowClass=uint((uint(source.identity.w)&1u)!=0)+2*uint(!any(visibility>0));
        PressureAdd(496+shadowClass*16+pressureBlock,1);
        // All requests, including non-winning and dynamic light sources.
        // Marginal bins; a dark measurement is not a culling certificate.
        Ledger(224+8*uint(!any(visibility>0))+4*uint(isDynamic)+2*uint(couldWin)+uint(pressureBlock==2),1);
        Ledger(240+8*uint(!any(visibility>0))+FocusBucket(unshadowed),1);
        if(!any(visibility>0))++pressureGroup;
        FocusSample(688+FocusBucket(FocusPeak(contribution*visibility)));
        FocusSample(696+uint(any(visibility>0))+2*uint(couldWin)+4*uint(isDynamic));
#endif
#ifdef RTR_WORLD_RECEIVER
        rtrWorldPartialShadow|=!all(visibility==0)&&!all(visibility==1);
#endif
        contribution*=visibility;
        RtrPhoton(28,contribution);
    }
#if RTR_APERTURE_BUILD
    rtrHardWinner=max(rtrHardWinner,potential*rtrHardTap);
#endif
    [branch]if(!insideSupport&&any(contribution>0)){
        if(receiver.reliefDepth>0){
            float relief=RtrReliefVisibility(receiver,direction);
#if defined(RTR_PHOTON_X) && defined(RTR_PHOTON_REFERENCE_LOCAL)
            relief=1;
#endif
            RtrPhoton(170,float3(relief,receiver.reliefDepth,incidence));
            contribution*=relief;
        }
        if(incidence<=0)contribution*=receiver.scattering*(.12+.38*abs(incidence));
    }
    RtrPhoton(171,contribution);
#ifdef RTR_WORLD_AUDIT
    float peak=max(contribution.x,max(contribution.y,contribution.z));
    bool improved=RtrCanImprove(allSources,source,contribution)||(isDynamic&&RtrCanImprove(dynamicSources,source,contribution));
    pressureChosen+=uint(improved&&peak>0);
    FocusSample(774+uint(peak>0)+2*uint(improved)+4*uint(isDynamic));
    if(improved)FocusSample(784+FocusBucket(peak));
    PatchContribution(contribution);
    AuditSum(508,uint(peak>0));AuditSum(509,uint(peak>0&&(RtrCanImprove(allSources,source,contribution)||
        (isDynamic&&RtrCanImprove(dynamicSources,source,contribution)))));
    auditPositive+=uint(peak>0);AuditWork(peak<=0?147u:peak<.0001?148u:peak<.001?149u:peak<.01?150u:peak<.1?151u:152u);
    if(auditSource==1)AuditF(50,float4(contribution,peak));
#endif
    RTR_TIME_BEGIN(acc,rtrTimingLane) RtrAccumulate(allSources,source,contribution,slot);if(isDynamic)RtrAccumulate(dynamicSources,source,contribution,slot); RTR_TIME_END(acc,RTR_DETAIL(SourceAccumulate))
#if defined(RTR_PHOTON_X) && RTR_MAX_COMPOSITION == 2 && RTR_LIGHT_GROUP_CAPACITY == 1
    RtrPhoton(172,allSources.channels[0]);
#endif
}
#ifdef RTR_PAGE_PIPELINE
void RtrEvaluateSource(RtrReceiver receiver,uint slot,bool separateDynamic,inout RtrSourceGroups allSources,inout RtrSourceGroups dynamicSources,
    inout bool staticCovered,bool needStaticCoverage){
    rtrPending.ready=false;
    RtrPrepareSource(receiver,slot,separateDynamic,allSources,dynamicSources,staticCovered,needStaticCoverage);
    if(rtrPending.ready)RtrFinishSource(receiver,allSources,dynamicSources);
}
#endif
#ifdef RTR_CONTOUR_LIGHT_SET
#include "RtrContourLights.hlsli"
#endif
#ifdef RTR_PAGE_PIPELINE
uint RtrRegionWord(uint base,uint index);
#endif
void RtrTraverseSparse(RtrReceiver receiver,uint root,uint count,bool separateDynamic,uint bounded,bool linearL1,
    inout RtrSourceGroups allSources,inout RtrSourceGroups dynamicSources,inout bool staticCovered,bool needStaticCoverage,bool hostChannelMax
#ifdef RTR_PAGE_PIPELINE
    ,uint remainingRoots=0,uint regionalStart=0,uint globals=0,uint tableBase=0
#endif
    )
{
#if RTR_MAX_COMPOSITION
    // Only the branch choice and pending bits need per-ray storage. Parent
    // indices live in the retained tree, avoiding a dynamically indexed local
    // 32-entry stack across each shadow RayQuery.
    uint next=root,depth=0,pending=0,deferredLeft=0;
#ifdef RTR_PAGE_PIPELINE
    // Advance independently through rejected nodes/roots; reconverge only
    // on surviving pairs. No lane can visit the next source until the
    // current visibility, partial coverage and winner are committed.
    uint ordinal=0;
    [loop]while(ordinal<remainingRoots||next!=0xffffffffu){
        rtrPending.ready=false;
        [loop]while(!rtrPending.ready&&(ordinal<remainingRoots||next!=0xffffffffu)){
            if(next==0xffffffffu){
                next=RtrRegionWord(tableBase,ordinal<globals?ordinal:regionalStart+ordinal-globals);
                ordinal++;depth=pending=deferredLeft=0;
            }
#else
#ifdef RTR_CONTOUR_LIGHT_SET
    const bool useFootprint = rtrUseContourLights;
    uint footprintIndex = 0;
    while(useFootprint ? footprintIndex < rtrContourLights.count : next != 0xffffffffu){
#else
    while(next!=0xffffffff){
#endif
#endif
        // A losing shadow can still classify direct alpha. Once fallback is
        // required, the receiver alone determines the final coverage code.
        bool trackDynamic=separateDynamic && !(hostChannelMax &&
            (!rtrCoverageFiltering || (rtrComplexCoverage && rtrUnresolvedCoverage)));
        uint slot = count;
#ifdef RTR_CONTOUR_LIGHT_SET
        if(useFootprint){
            slot = rtrContourLights.slots[footprintIndex++];
        }else
#endif
        {
#ifdef RTR_WORLD_AUDIT
        PatchNode(next);
#endif
        RTR_TIME_BEGIN(nodeTime,rtrTimingLane)
        RtrNode node=t_SourceTree[next];RtrCount(4);bool supported=RtrSupport(node,receiver.position,linearL1);
        RTR_TIME_END(nodeTime,WorldTreeNode)
#ifdef RTR_WORLD_AUDIT
        FocusNode(next,supported,node.upper.w<0);
        if(!supported)AuditSum(337,1);
#endif
        bool nodeDynamic=trackDynamic&&(asuint(node.right.z)&0x80000000u)!=0;
        if(supported&&bounded&&(!needStaticCoverage||staticCovered)){uint mask=asuint(node.right.w);
            // A missing winner accepts the node regardless of its score. Avoid
            // sqrt/falloff/division until both queried subsets have winners.
            [branch]if(!RtrNodeHasUnseenGroup(mask,allSources,bounded)&&(!nodeDynamic||!RtrNodeHasUnseenGroup(mask,dynamicSources,bounded))){
                RTR_TIME_BEGIN(prune,rtrTimingLane)
                float3 upper=RtrNodeUpperBound(node,receiver.position,linearL1);
                supported=RtrNodeCanImprove(mask,upper,allSources,bounded)||(nodeDynamic&&RtrNodeCanImprove(mask,upper,dynamicSources,bounded));if(!supported)RtrLocalSkipped(node);
                RTR_TIME_END(prune,RTR_DETAIL(SourcePrune))
#ifdef RTR_WORLD_AUDIT
                FocusSample(792+uint(supported));
#endif
            }}
        if(supported&&node.upper.w<0){
            RTR_TIME_BEGIN(sortClock,rtrTimingLane)
            uint left=uint(node.lower.w),right=uint(node.left.w);bool leftFirst=false;
            bool takeLeft=true,takeRight=true;
            if(bounded){RtrNode a=t_SourceTree[left],b=t_SourceTree[right];
                float3 da=max(max(a.lower.xyz-receiver.position,receiver.position-a.left.xyz),0);
                float3 db=max(max(b.lower.xyz-receiver.position,receiver.position-b.left.xyz),0);
#if defined(RTR_WORLD_RECEIVER) && !defined(RTR_DIAG_KEEP_CHILDREN)
                // Both child bounds were already fetched for near-first order.
                // Use the identical conservative support test before pushing a
                // sibling. Do NOT skip the parent level: the return walk needs it.
                takeLeft=RtrBoundsSupport(da,a.upper.z,linearL1);
                takeRight=RtrBoundsSupport(db,b.upper.z,linearL1);
#ifdef RTR_WORLD_AUDIT
                FocusUniform(1020,uint(!takeLeft)+uint(!takeRight));
#endif
#endif
                leftFirst=(linearL1?dot(da,float3(1,1,1)):dot(da,da))<(linearL1?dot(db,float3(1,1,1)):dot(db,db));}
            RTR_TIME_END(sortClock,WorldTreeOrder)
            if(takeLeft||takeRight){
                uint bit=1u<<depth;
                pending=(pending&~bit)|((takeLeft&&takeRight)?bit:0u);
                deferredLeft=(deferredLeft&~bit)|(leftFirst?0:bit);++depth;
                next=takeLeft&&(!takeRight||leftFirst)?left:right;continue;
            }
            supported=false;
        }
        if(supported)slot=uint(node.upper.w);
        RTR_TIME_BEGIN(upClock,rtrTimingLane)
        next=0xffffffff;uint parent=asuint(node.right.z)&0x7fffffffu;
        while(depth!=0){
            uint bit=1u<<--depth;RtrNode ancestor=t_SourceTree[parent];
#ifdef RTR_WORLD_AUDIT
            FocusSample(794);
#endif
            if((pending&bit)!=0){pending&=~bit;next=(deferredLeft&bit)!=0?uint(ancestor.lower.w):uint(ancestor.left.w);++depth;break;}
            parent=asuint(ancestor.right.z)&0x7fffffffu;
        }
        RTR_TIME_END(upClock,WorldTreeReturn)
        }
        if(slot<count){
#if defined(RTR_CONTOUR_LIGHT_SET) && RTR_MAX_COMPOSITION == 2 && RTR_LIGHT_GROUP_CAPACITY == 1
            if(!RtrContourSeedContains(slot))
#endif
            {RTR_TIME_BEGIN(eval,rtrTimingLane)
#ifdef RTR_PAGE_PIPELINE
                RtrPrepareSource(receiver,slot,trackDynamic,allSources,dynamicSources,staticCovered,needStaticCoverage);
#else
                RtrCount(5);RtrEvaluateSource(receiver,slot,trackDynamic,allSources,dynamicSources,staticCovered,needStaticCoverage);
#endif
                RTR_TIME_END(eval,RTR_DETAIL(SourceEval))}
        }
#ifdef RTR_PAGE_PIPELINE
        }
        if(rtrPending.ready){RtrBatchSum(29,1);RtrFinishSource(receiver,allSources,dynamicSources);}
#endif
    }
#else
    uint stack[32],pending=0,next=root;
#ifdef RTR_PAGE_PIPELINE
    uint ordinal=0;
    [loop]while(ordinal<remainingRoots||next!=0xffffffffu){
        rtrPending.ready=false;
        [loop]while(!rtrPending.ready&&(ordinal<remainingRoots||next!=0xffffffffu)){
            if(next==0xffffffffu){
                next=RtrRegionWord(tableBase,ordinal<globals?ordinal:regionalStart+ordinal-globals);
                ordinal++;pending=0;
            }
#else
    while(next!=0xffffffff)
    {
#endif
#ifdef RTR_WORLD_AUDIT
        PatchNode(next);
#endif
        RTR_TIME_BEGIN(nodeTime,rtrTimingLane)
        RtrNode node=t_SourceTree[next];RtrCount(4);bool supported=RtrSupport(node,receiver.position,linearL1);
        RTR_TIME_END(nodeTime,WorldTreeNode)
#ifdef RTR_WORLD_AUDIT
        FocusNode(next,supported,node.upper.w<0);
        if(!supported)AuditSum(337,1);
#endif
        bool nodeDynamic=separateDynamic&&(asuint(node.right.z)&0x80000000u)!=0;
        if(supported&&bounded&&(!needStaticCoverage||staticCovered)){uint mask=asuint(node.right.w);
            [branch]if(!RtrNodeHasUnseenGroup(mask,allSources,bounded)&&(!nodeDynamic||!RtrNodeHasUnseenGroup(mask,dynamicSources,bounded))){
                float3 upper=RtrNodeUpperBound(node,receiver.position,linearL1);
                supported=RtrNodeCanImprove(mask,upper,allSources,bounded)||(nodeDynamic&&RtrNodeCanImprove(mask,upper,dynamicSources,bounded));if(!supported)RtrLocalSkipped(node);}}
        if(supported&&node.upper.w<0){
            uint deferred=uint(node.lower.w),first=uint(node.left.w);
            if(bounded){RtrNode a=t_SourceTree[deferred],b=t_SourceTree[first];
                float3 da=max(max(a.lower.xyz-receiver.position,receiver.position-a.left.xyz),0);
                float3 db=max(max(b.lower.xyz-receiver.position,receiver.position-b.left.xyz),0);
                if((linearL1?dot(da,float3(1,1,1)):dot(da,da))<(linearL1?dot(db,float3(1,1,1)):dot(db,db))){uint swap=deferred;deferred=first;first=swap;}}
            stack[pending++]=deferred;next=first;continue;
        }
        if(pending>0)next=stack[--pending];else next=0xffffffff;
        if(!supported)continue;
        uint slot=uint(node.upper.w);if(slot>=count)continue;RtrCount(5);
        RTR_TIME_BEGIN(stackEval,rtrTimingLane)
#ifdef RTR_PAGE_PIPELINE
        RtrPrepareSource(receiver,slot,separateDynamic,allSources,dynamicSources,staticCovered,needStaticCoverage);
        }
        if(rtrPending.ready){RtrBatchSum(29,1);RtrFinishSource(receiver,allSources,dynamicSources);}
#else
        RtrEvaluateSource(receiver,slot,separateDynamic,allSources,dynamicSources,staticCovered,needStaticCoverage);
#endif
        RTR_TIME_END(stackEval,RTR_DETAIL(SourceEval))
    }
#endif
}
uint RtrRegionWord(uint base,uint index)
{
    RtrNode n=t_SourceTree[base+index/16];uint part=(index/4)&3;
    return asuint(part==0?n.lower[index&3]:part==1?n.left[index&3]:part==2?n.upper[index&3]:n.right[index&3]);
}
bool RtrRegionLookup(float3 position,out uint start,out uint count)
{
    start=count=0;float3 coordinate=floor(position/t_Sources[0].cone.w);
    if(any(!isfinite(coordinate))||any(coordinate< -1048576)||any(coordinate>=1048576))return false;
    int3 cell=int3(coordinate);uint mask=uint(t_Sources[0].cone.y);
    uint slot=(uint(cell.x)*73856093u)^(uint(cell.y)*19349663u)^(uint(cell.z)*83492791u);slot&=mask;
    [loop]for(uint probe=0;probe<16;probe++,slot=(slot+1)&mask){
        RtrNode bucket=t_SourceTree[uint(t_Sources[0].cone.x)+slot];uint size=asuint(bucket.left.x);
        if(size==0xffffffff)return true;
        if(all(asint(bucket.lower.xyz)==cell)){start=asuint(bucket.lower.w);count=size;return true;}
    }
    return false;
}
#ifdef RTR_ORDERED_CHANNEL_LIGHTS
#include "RtrOrderedChannelLights.hlsli"
#endif
#if defined(RTR_WORLD_RECEIVER) && RTR_MAX_COMPOSITION == 2 && RTR_LIGHT_GROUP_CAPACITY == 1 && !defined(RTR_CONTOUR_LIGHT_SET)
#define RTR_WORLD_WAVE_ROOTS
// One lane per regional root per round. The distance to the cohort AABB is a lower
// bound for every receiver, including discontinuous and reordered pixels.
// Collect leaf *nodes*, not a winner or visibility result. A packet is
// accepted atomically before any colour, coverage or shadow side effects.
bool RtrWorldCollectLeaves(uint root,float3 lo,float3 hi,bool l1,inout uint4 leaves,inout uint n){
    uint next=root,depth=0,pending=0;
    [loop]for(uint i=0;i<32;++i){
        RtrNode node=t_SourceTree[next];
#ifdef RTR_WORLD_AUDIT
        ++auditCollectSteps;
#endif
        float3 delta=max(0,max(node.lower.xyz-hi,lo-node.left.xyz));
        float radius=node.upper.z;
        bool possible=radius>0&&(l1?dot(delta,float3(1,1,1))<=radius*1.000008:
            dot(delta,delta)<=radius*radius*1.000008);
        if(possible){
            if(node.upper.w<0){
                if(depth>=31){
#ifdef RTR_WORLD_AUDIT
                    auditCollectFailure=1;
#endif
                    return false;
                }
                pending|=1u<<depth;++depth;next=uint(node.left.w);continue;
            }
            if(n==4){
#ifdef RTR_WORLD_AUDIT
                auditCollectFailure=2;
#endif
                return false;
            }
            leaves[n++]=next;
        }
        if(!pending)return true;
        uint parent=asuint(node.right.z)&0x7fffffffu;
        [loop]while(depth){
            uint bit=1u<<--depth;RtrNode ancestor=t_SourceTree[parent];
            if(pending&bit){pending^=bit;next=uint(ancestor.lower.w);++depth;break;}
            parent=asuint(ancestor.right.z)&0x7fffffffu;
        }
    }
#ifdef RTR_WORLD_AUDIT
    auditCollectFailure=3;
#endif
    return false;
}
#endif
void RtrSparseLocalWithCoverage(RtrReceiver receiver,out float3 local,out float3 dynamic,out bool staticCovered,bool needDynamic=true,bool primary=false,bool needStaticCoverage=false,bool hostTargetOnly=false)
{
    local=dynamic=0;staticCovered=false;uint count=uint(t_Sources[0].position.x);if(count==0)return;
#if defined(RTR_WORLD_TRIAL) && defined(RTR_WORLD_OPTICAL_LIBRARY)
    if(WorldTrial()==25)return; // isolate sparse search including its shadows
#endif
#if defined(RTR_ALL_DYNAMIC) && RTR_ALL_DYNAMIC
    bool allDynamic=true,separateDynamic=false;
#else
    bool allDynamic=t_Sources[0].direction.x!=0;
    bool separateDynamic=needDynamic&&!allDynamic&&t_Sources[0].direction.y==0;
#endif
    // Host response consumes local when a static source has positive pre-shadow support.
    // Otherwise every nonzero channel winner is dynamic, in every group.
#if RTR_MAX_COMPOSITION == 2 && !RTR_WORK_STATISTICS && !defined(RTR_TERMINAL_PROBE)
    bool hostChannelMax=hostTargetOnly && needStaticCoverage;
#else
    const bool hostChannelMax=false;
#endif
#ifdef RTR_GRASS_SHADOW_WINNER_BOUND
    // The RGB packet does not publish caster evidence. A host target takes
    // the all-source maximum if static support exists; without that support
    // every positive sparse contribution is dynamic. In either case a second
    // maximum can only request extra shadows, not change the host target.
    separateDynamic=separateDynamic&&!hostChannelMax;
#endif
    needStaticCoverage=needStaticCoverage&&!allDynamic;
    RtrSourceGroups allSources=(RtrSourceGroups)0,dynamicSources=(RtrSourceGroups)0;
#if defined(RTR_CONTOUR_LIGHT_SET) && RTR_MAX_COMPOSITION == 2 && RTR_LIGHT_GROUP_CAPACITY == 1
    if(primary&&rtrContourSeedsValid){
        uint seeds[6];
        seeds[0]=rtrContourAllSeeds.x;seeds[1]=rtrContourAllSeeds.y;seeds[2]=rtrContourAllSeeds.z;
        seeds[3]=rtrContourDynamicSeeds.x;seeds[4]=rtrContourDynamicSeeds.y;seeds[5]=rtrContourDynamicSeeds.z;
        [unroll]for(uint i=0;i<6;++i){
            uint encoded=seeds[i];bool duplicate=false;
            [unroll]for(uint j=0;j<i;++j)duplicate|=seeds[j]==encoded;
            if(encoded!=0&&encoded<=count&&!duplicate)
                RtrEvaluateSource(receiver,encoded-1,separateDynamic,allSources,dynamicSources,staticCovered,needStaticCoverage);
        }
    }
#endif
#if RTR_SOURCE_HISTORY
    bool history=primary&&(g.publication.w&8)!=0;
    if(history){[unroll]for(uint group=0;group<RTR_LIGHT_GROUP_CAPACITY;group++){
        uint encoded=t_SourceWinners.Load(int4(rtrSourcePixel,group,0));
        if(encoded>0&&encoded<=count)RtrEvaluateSource(receiver,encoded-1,separateDynamic,allSources,dynamicSources,staticCovered,needStaticCoverage);
    }}
#endif
    uint bounded=uint(t_Sources[0].position.w);bool linearL1=t_Sources[0].extent.x!=0;
#ifdef RTR_WORLD_TRIAL
    // Replay only the primary sparse query for this same pixel in the same
    // frame. A long list takes the full traversal, never a truncated prefix.
    if(primary&&trialList&&WorldTrial()==3){
        uint number=u_Work.Load(trialList);
        if(number<=12){
            [loop]for(uint j=0;j<number;j++){
                uint id=u_Work.Load(trialList+4+4*j);
                bool track=separateDynamic;
#if RTR_MAX_COMPOSITION
                track=track&&!(hostChannelMax&&(!rtrCoverageFiltering||(rtrComplexCoverage&&rtrUnresolvedCoverage)));
#endif
                RtrEvaluateSource(receiver,id,track,allSources,dynamicSources,staticCovered,needStaticCoverage);
            }
            local=RtrGroupTotal(allSources);dynamic=hostChannelMax||(needDynamic&&allDynamic)?local:RtrGroupTotal(dynamicSources);return;
        }
    }
#endif
    uint start=0,regionalCount=0;bool regional=t_Sources[0].cone.w!=0;
    RtrCount(6);
    // Resolve lookup before evaluating any roots. A fallback therefore cannot
    // accumulate an already visited region a second time.
    RTR_TIME_BEGIN(region,rtrTimingLane&&regional)
#ifdef RTR_BATCH_NATIVE
    // Elect one lookup per identical, finite 3D cell, not per hash slot.
    // Sender and recipients see precisely the same scene and source table.
    bool found=false;
    if(regional){
        float3 cell=floor(receiver.position/t_Sources[0].cone.w);
        if((world.bounceReady.w&64u)!=0&&primary&&WaveGetLaneCount()<=32&&
           all(isfinite(cell))&&all(abs(cell)<1048576)){
            uint peers=WaveMatch(asuint(cell)).x;
            uint leader=firstbitlow(peers);
            if(WaveGetLaneIndex()==leader)found=RtrRegionLookup(receiver.position,start,regionalCount);
            uint3 list=WaveReadLaneAt(uint3(start,regionalCount,uint(found)),leader);
            start=list.x;regionalCount=list.y;found=list.z!=0;
        }else found=RtrRegionLookup(receiver.position,start,regionalCount);
    }
#else
    bool found=regional&&RtrRegionLookup(receiver.position,start,regionalCount);
#endif
    RTR_TIME_END(region,RTR_DETAIL(RegionLookup))
    RTR_TIME_BEGIN(tree,rtrTimingLane)
#ifdef RTR_WORLD_AUDIT
    ++auditLocalQueries;AuditSum(510,1);AuditSum(511,uint(primary));
    focusNodeCount=focusEvalCount=focusShadowCount=0;
    uint pressureRoute=0,pressureRoots=found?regionalCount+uint(t_Sources[0].extent.y):1;
    uint pressureTasks=pressureRoots,pressureSteps=0;
    PressureWave(156);
    pressurePacket=false;
    FocusSample(992+uint(found)+2*uint(primary)+4*uint(auditReceiverQuery));
    FocusWave(1000,start);
    AuditDetail(2,uint4(start,regionalCount,count,uint(primary)|(uint(found)<<1)|(uint(auditReceiverQuery)<<2)));
#endif
#ifdef RTR_ORDERED_CHANNEL_LIGHTS
    RtrOrderedChannels(receiver,count,found,start,regionalCount,separateDynamic,bounded,linearL1,
        allSources,dynamicSources,staticCovered,needStaticCoverage,hostChannelMax);
#elif defined(RTR_CONTOUR_LIGHT_SET) || defined(RTR_WORLD_OPTICAL_LIBRARY) || defined(RTR_WORLD_WAVE_ROOTS) || defined(RTR_BATCH_NATIVE)
#ifdef RTR_CONTOUR_LIGHT_SET
    found=found&&!rtrUseContourLights;
#endif
    // Select roots here, not around two copies of the full source, shadow
    // and coverage traversal. A miss visits the global tree exactly once.
    uint roots=1;
    const uint globalCount=uint(t_Sources[0].extent.y),base=uint(t_Sources[0].cone.z);
    if(found){RtrCount(7);if(regionalCount==0)RtrCount(8);roots=globalCount+regionalCount;}
    else {RtrCount(9);}
    uint tasks=roots;
    RTR_TIME_BEGIN(gatherClock,rtrTimingLane)
#ifdef RTR_PAGE_PIPELINE
    // With streaming disabled the identical cursor drains one root at a
    // time. Both orders visit global roots before the regional suffix.
    uint stride=(world.bounceReady.w&8192u)?max(1u,roots):1u;
    [loop]for(uint k=0;k<roots;k+=stride){
        uint first=found?0xffffffffu:uint(t_Sources[0].position.y);
        if(stride==1&&found)first=RtrRegionWord(base,k<globalCount?k:start+k-globalCount);
        RtrTraverseSparse(receiver,first,count,separateDynamic,bounded,linearL1,allSources,dynamicSources,
            staticCovered,needStaticCoverage,hostChannelMax,found&&stride>1?roots:0,start,globalCount,base);
    }
#else
#ifdef RTR_BATCH_NATIVE
    // Broad filtered/edge receivers cannot use the reordered leaf collector:
    // they need the original candidate order and every material side effect.
    // Stripe a short common regional list across the wave instead. Each lane
    // reads at most two roots and broadcasts positive roots in original order.
    // No partial list is replayed, and no illumination is shared.
    uint2 commonRoots=0,commonMask=0;
    uint lanes=WaveActiveBallot(true).x;
    uint pop=countbits(lanes);
    bool striped=false;
    if((world.bounceReady.w&64u)!=0&&WaveGetLaneCount()<=32&&pop>=8){
        bool uniformList=WaveActiveAllEqual(start)&&WaveActiveAllEqual(regionalCount)&&
            WaveActiveAllTrue(primary&&found&&roots>0&&roots<=2*pop&&all(isfinite(receiver.position)));
#ifdef RTR_WORLD_WAVE_ROOTS
        uniformList=uniformList&&WaveActiveAnyTrue(rtrCoverageFiltering||rtrWatchLocal);
#endif
        if(uniformList){
            float3 low=WaveActiveMin(receiver.position),high=WaveActiveMax(receiver.position);
            striped=all(high-low<=t_Sources[0].cone.w);
            if(striped){
                uint rankInList=countbits(lanes&((1u<<(WaveGetLaneIndex()&31u))-1u));
                [unroll]for(uint roundIndex=0;roundIndex<2;roundIndex++){
                    uint ordinal=rankInList+roundIndex*pop;
                    bool possible=false;
                    if(ordinal<roots){
                        uint index=RtrRegionWord(base,ordinal<globalCount?ordinal:start+ordinal-globalCount);
                        commonRoots[roundIndex]=index;
                        RtrNode n=t_SourceTree[index];
                        float3 delta=max(0,max(n.lower.xyz-high,low-n.left.xyz));
                        possible=!all(isfinite(delta))||!isfinite(n.upper.z)||RtrBoundsSupport(delta,n.upper.z,linearL1);
                    }
                    commonMask[roundIndex]=WaveActiveBallot(possible).x;
                }
                tasks=countbits(commonMask.x)+countbits(commonMask.y);
            }
        }
    }
#endif
#ifdef RTR_WORLD_WAVE_ROOTS
    // At most two disjoint regional lists in one wave. No scratch queue,
    // regrouping barrier or second evaluation loop. Region identity is the
    // full (offset,count) pair; a hash bucket alone is not an identity.
    const uint active=WaveActiveCountBits(true);
    bool firstRegion=start==WaveReadLaneFirst(start)&&regionalCount==WaveReadLaneFirst(regionalCount);
    uint firstMask=WaveActiveBallot(firstRegion).x,otherMask=WaveActiveBallot(!firstRegion).x;
    uint cohort=firstRegion?firstMask:otherMask;
    uint width=countbits(cohort),rank=countbits(cohort&((1u<<(WaveGetLaneIndex()&31u))-1u));
    bool twoRegions=otherMask!=0;
    bool paired=true;
    if(twoRegions){
        uint leader=firstbitlow(otherMask);
        uint otherStart=WaveReadLaneAt(start,leader),otherCount=WaveReadLaneAt(regionalCount,leader);
        paired=WaveActiveAllTrue(firstRegion||(start==otherStart&&regionalCount==otherCount));
    }
    bool wideEnough=WaveActiveAllTrue(width>=4);
    bool boundedRoots=WaveActiveAllTrue(roots<=4*width);
    bool packet=WaveGetLaneCount()<=32&&wideEnough&&paired&&boundedRoots&&
        WaveActiveAllTrue(primary&&found&&roots>0&&!rtrCoverageFiltering&&!rtrWatchLocal&&all(isfinite(receiver.position)));
#ifdef RTR_BATCH_NATIVE
    // Never begin speculative collection when a long regional list or a
    // spatially wide pair would force a second, independent traversal.
    if((world.bounceReady.w&64u)!=0){
        bool localBatch=WaveActiveAllTrue(roots<=2*width&&width>=8);
        float3 span=WaveActiveMax(receiver.position)-WaveActiveMin(receiver.position);
        packet=packet&&localBatch&&all(span<=t_Sources[0].cone.w);
    }
#endif
#ifdef RTR_WORLD_TRIAL
    if(WorldTrial()==16)packet=false;
    if(WorldTrial()==26&&(twoRegions||!WaveActiveAllTrue(roots<=width)||active<8))packet=false;
#endif
#ifdef RTR_WORLD_AUDIT
    if(pressureSolo)packet=false;
    // Elect one mutually exclusive reason per wave; collect masks separately.
    uint reject=uint(WaveGetLaneCount()>32)|(uint(!wideEnough)<<1)|(uint(!paired)<<2)|
        (uint(!WaveActiveAllTrue(primary))<<4)|
        (uint(!WaveActiveAllTrue(found))<<5)|(uint(WaveActiveAnyTrue(roots==0))<<6)|
        (uint(!boundedRoots)<<7)|(uint(WaveActiveAnyTrue(rtrCoverageFiltering))<<8)|
        (uint(WaveActiveAnyTrue(rtrWatchLocal))<<9)|(uint(!WaveActiveAllTrue(all(isfinite(receiver.position))))<<10);
    if(pressureSolo)reject|=8u;
    auditCollectFailure=auditCollectSteps=0;uint unionCount=0;
    AuditSum(481,1);AuditSum(482,roots);
#endif
    uint4 leaves=0xffffffffu;uint owners=0,offset=0,emptyRoots=0;
    [branch]if(packet){
        float3 lo,hi;
        if(!twoRegions){lo=WaveActiveMin(receiver.position);hi=WaveActiveMax(receiver.position);}
        else{
            float3 farPoint=3.40282346e38f;
            float3 aMin=WaveActiveMin(firstRegion?receiver.position:farPoint);
            float3 aMax=WaveActiveMax(firstRegion?receiver.position:-farPoint);
            float3 bMin=WaveActiveMin(firstRegion?farPoint:receiver.position);
            float3 bMax=WaveActiveMax(firstRegion?-farPoint:receiver.position);
            lo=firstRegion?aMin:bMin;hi=firstRegion?aMax:bMax;
        }
        uint n=0;bool valid=true;
        [loop]for(uint j=rank;j<roots&&valid;j+=width){
            uint node=RtrRegionWord(base,j<globalCount?j:start+j-globalCount);
            uint before=n;
            valid=RtrWorldCollectLeaves(node,lo,hi,linearL1,leaves,n);
            // Only a COMPLETE, empty walk is a negative certificate for all
            // receivers in this cohort. Never reuse an incomplete prefix.
            if(valid&&n==before&&j<32u)emptyRoots|=1u<<(j&31u);
        }
        uint allLeaves=WaveActiveSum(n),firstLeaves=allLeaves;
        if(twoRegions)firstLeaves=WaveActiveSum(firstRegion?n:0u);
        uint total=firstRegion?firstLeaves:allLeaves-firstLeaves;
        bool overflow=total>12;
        uint failedLanes=WaveActiveBallot(!valid).x;
        // No cross-region veto. All lanes of ONE region must commit or
        // fallback together, including lanes with no leaf of their own.
        packet=(failedLanes&cohort)==0&&!overflow;
#ifdef RTR_DIAG_UNSPLIT
        packet=WaveActiveAllTrue(packet);
#endif
        owners=WaveActiveBallot(n!=0).x&cohort;
        if(packet){tasks=total;emptyRoots=0;}
        else{
            // Both regions can fail independently; mask each reduction even
            // when the other region has a different number of regional roots.
            uint a=WaveActiveBitOr(firstRegion?emptyRoots:0u);
            uint b=WaveActiveBitOr(firstRegion?0u:emptyRoots);
            emptyRoots=firstRegion?a:b;
#ifdef RTR_DIAG_REWALK
            emptyRoots=0;
#endif
        }
#ifdef RTR_WORLD_AUDIT
        unionCount=total;
        pressureRoute=packet?1u:2u;pressureTasks=tasks-countbits(emptyRoots);pressureSteps=auditCollectSteps;pressurePacket=packet;
        reject|=(uint((WaveActiveBallot(auditCollectFailure==1).x&cohort)!=0)<<11)|
                (uint((WaveActiveBallot(auditCollectFailure==2).x&cohort)!=0)<<12)|
                (uint((WaveActiveBallot(auditCollectFailure==3).x&cohort)!=0)<<13)|(uint(overflow)<<14);
        AuditSum(483,auditCollectSteps);AuditSum(484,uint(packet));AuditSum(485,packet?total:0);
        bool accepted=WaveActiveAnyTrue(packet),both=WaveActiveAllTrue(packet);
        uint committed=WaveActiveSum(packet?n:0u);
        if(WaveIsFirstLane()){
            AuditOne(460);AuditOne(accepted?461u:462u);if(accepted)AuditSum(463,committed);
            FocusAdd(1017,uint(accepted&&!both));
        }
        FocusUniform(1021,countbits(emptyRoots));
        if(WaveGetLaneIndex()==firstbitlow(cohort)){
            FocusAdd(1005+(roots-1)/width,1);FocusAdd(1009+(roots-1)/width,uint(packet));
            FocusAdd(1013,uint(twoRegions));FocusAdd(1014,uint(twoRegions&&both));
            FocusAdd(1015,uint(packet)*roots);FocusAdd(1016,uint(packet)*total);
        }
#endif
    }
#ifdef RTR_WORLD_AUDIT
    auditWaveReason=reject;
    bool anyPacket=WaveActiveAnyTrue(packet);
    if(WaveIsFirstLane()){AuditOne(480);AuditOne(anyPacket?479u:464u+firstbitlow(reject));}
    AuditDetail(3,uint4(active,roots,unionCount,reject));
    AuditSum(486,uint(packet!=(reject==0)));AuditSum(487,uint(packet&&tasks==0));
#endif
#endif
    RTR_TIME_END(gatherClock,WorldRootGather)
    [loop]for(uint i=0;i<tasks;i++){
#ifdef RTR_WORLD_WAVE_ROOTS
        if(i<32u&&(emptyRoots&(1u<<(i&31u))))continue;
#endif
        RTR_TIME_BEGIN(selectClock,rtrTimingLane)
        uint root=uint(t_Sources[0].position.y);
#ifdef RTR_BATCH_NATIVE
        if(striped){
            uint part=commonMask.x?0u:1u;
            uint activeRoots=commonMask[part];
            root=WaveReadLaneAt(commonRoots[part],firstbitlow(activeRoots));
            commonMask[part]=activeRoots&(activeRoots-1u);
        }else
#endif
#ifdef RTR_WORLD_WAVE_ROOTS
        if(packet){
            // All participants execute the same sequence of broadcasts. The
            // owner is an active lane even if its own receiver rejects a leaf.
            uint4 batch=WaveReadLaneAt(leaves,firstbitlow(owners));
            root=batch[offset];offset++;
            if(offset==4||batch[min(offset,3u)]==0xffffffffu){owners&=owners-1;offset=0;}
        }else
#endif
        if(found){bool globalRoot=i<globalCount;root=RtrRegionWord(base,globalRoot?i:start+i-globalCount);
            RtrCount(10);if(globalRoot)RtrCount(11);}
        RTR_TIME_END(selectClock,WorldRootSelect)
        RTR_TIME_BEGIN(walkClock,rtrTimingLane)
        RtrTraverseSparse(receiver,root,count,separateDynamic,bounded,linearL1,allSources,dynamicSources,staticCovered,needStaticCoverage,hostChannelMax);
        RTR_TIME_END(walkClock,WorldTreeWalk)
    }
#endif
#else
    if(found){
        RtrCount(7);if(regionalCount==0)RtrCount(8);
        uint globalCount=uint(t_Sources[0].extent.y),base=uint(t_Sources[0].cone.z);
        for(uint i=0;i<globalCount+regionalCount;i++){
            bool globalRoot=i<globalCount;uint root=RtrRegionWord(base,globalRoot?i:start+i-globalCount);
            RtrCount(10);if(globalRoot)RtrCount(11);
            RtrTraverseSparse(receiver,root,count,separateDynamic,bounded,linearL1,allSources,dynamicSources,staticCovered,needStaticCoverage,hostChannelMax);
        }
    }else{
        RtrCount(9);RtrTraverseSparse(receiver,uint(t_Sources[0].position.y),count,separateDynamic,bounded,linearL1,allSources,dynamicSources,staticCovered,needStaticCoverage,hostChannelMax);
    }
#endif
    RTR_TIME_END(tree,RTR_DETAIL(SourceTree))
#ifdef RTR_WORLD_AUDIT
    PressureQuery(pressureRoute,pressureRoots,pressureTasks,pressureSteps);
    FocusQueryEnd();
#endif
#if RTR_SOURCE_HISTORY
    if(history){[unroll]for(uint group=0;group<RTR_LIGHT_GROUP_CAPACITY;group++)u_SourceWinners[uint3(rtrSourcePixel,group)]=allSources.slots[group];}
#endif
    local=RtrGroupTotal(allSources);
    dynamic=hostChannelMax || (needDynamic && allDynamic) ? local : RtrGroupTotal(dynamicSources);
#if defined(RTR_CONTOUR_LIGHT_SET) && RTR_MAX_COMPOSITION == 2 && RTR_LIGHT_GROUP_CAPACITY == 1
    if(primary){
        rtrContourAllSeeds=allSources.channelWinners[0];
        rtrContourDynamicSeeds=dynamicSources.channelWinners[0];
        rtrContourSeedsValid=true;
    }
#endif
}
void RtrLocalWithCoverage(RtrReceiver receiver,out float3 local,out float3 dynamic,out bool staticCovered,bool needDynamic=true,bool primary=false,bool needStaticCoverage=false,bool hostTargetOnly=false)
{
#if defined(RTR_APERTURE_FIELD) && !RTR_APERTURE_BUILD
    float3 softField,hardField;bool expectedCoverage,smooth;
    int edge;float litScore;
    float fieldWeight=1;
#ifdef RTR_CONTOUR_GAIN_ONLY
    fieldWeight=RtrEmitterResolveWeight(receiver.distance);
#endif
    bool cached=fieldWeight>0&&primary&&hostTargetOnly&&rtrWatchLocal&&RtrReadAperture(receiver,softField,hardField,smooth,expectedCoverage,edge,litScore);
    if(cached&&fieldWeight<1)smooth=false;
    if(cached&&smooth){
        local=dynamic=softField;staticCovered=expectedCoverage;rtrLocalKey=RTR_AMBIGUOUS_LIGHT;
        if(edge>=int(RTR_LIT_HINT)){rtrLitHint=uint(edge)-RTR_LIT_HINT;rtrLitScore=litScore;}
        else if(edge!=0){rtrLocalKey=uint(abs(edge));rtrLocalSide=edge<0?-1:1;if(edge>0){rtrLitHint=rtrLocalKey;rtrLitScore=litScore;}}
    }
    else{
        uint key=rtrLocalKey,hint=rtrLitHint;int side=rtrLocalSide;float score=rtrLitScore;
        bool moved=rtrMovingCoverage,unresolved=rtrUnresolvedCoverage,complex=rtrComplexCoverage;
        // One compiled traversal. If the centre disagrees with the field,
        // discard its tags and repeat once without using the field.
        [loop]for(;;){
            rtrUseMeasuredCenter=cached;
            RtrSparseLocalWithCoverage(receiver,local,dynamic,staticCovered,needDynamic,primary,needStaticCoverage,hostTargetOnly);
            rtrUseMeasuredCenter=false;
            if(!cached||expectedCoverage==staticCovered)break;
            rtrLocalKey=key;rtrLocalSide=side;rtrLitHint=hint;rtrLitScore=score;
            rtrMovingCoverage=moved;rtrUnresolvedCoverage=unresolved;rtrComplexCoverage=complex;cached=false;
        }
        if(cached){
            // Reuse only the aperture correction on a changing plane, not the
            // interpolated centre shadow. The measured centre owns hard detail.
            float3 corrected=max(0,local+softField-hardField);
            float3 resolved=lerp(corrected,softField,smoothstep(.015,.065,abs(local-hardField)));
            resolved=lerp(local,resolved,fieldWeight);
            if(any(abs(resolved-local)>.0005)){rtrLocalKey=RTR_AMBIGUOUS_LIGHT;rtrLitHint=0;}
            local=dynamic=resolved;
        }
    }
#else
    RtrSparseLocalWithCoverage(receiver,local,dynamic,staticCovered,needDynamic,primary,needStaticCoverage,hostTargetOnly);
#endif
#ifndef RTR_ANALYTIC_LIGHTS
#define RTR_ANALYTIC_LIGHTS 1
#endif
#if RTR_ANALYTIC_LIGHTS
    RtrPhoton(181,local);RtrPhoton(182,dynamic);
    uint count=asuint(g.farJitter.w);if(count<=1)return;
    RTR_TIME_BEGIN(analyticTime,rtrTimingLane)
    uint base=asuint(g.gi.w),stack[32],pending=0,next=asuint(g.sunColor.w);
    while(next!=0xffffffff)
    {
        RtrAnalytic node=t_Analytic[base+next];RtrCount(4);
        float3 boundsDelta=max(max(node.position.xyz-receiver.position,receiver.position-node.direction.xyz),0);
        bool supported=node.color.y!=0||length(boundsDelta)<node.color.z;
        if(supported&&node.color.w<0){stack[pending++]=uint(node.position.w);next=uint(node.direction.w);continue;}
        if(pending>0)next=stack[--pending];else next=0xffffffff;
        if(!supported)continue;
        uint index=uint(node.color.w);if(index==0||index>=count)continue;RtrCount(5);RtrAnalytic light=t_Analytic[index];
        float attenuation=1,distance=1e20;float3 direction=-RtrNormalize(light.direction.xyz);
        if(light.position.w!=0){float3 delta=light.position.xyz-receiver.position;distance=length(delta);if(distance<=1e-5||distance>=light.direction.w)continue;
            direction=delta/distance;float fade=saturate(1-distance/light.direction.w);attenuation=fade*fade/max(distance*distance,1);
            if(light.position.w==2){float cosine=dot(light.direction.xyz,-direction);attenuation*=light.cone.x==light.cone.y?step(light.cone.y,cosine):smoothstep(light.cone.y,light.cone.x,cosine);}}
        if(dot(receiver.normal,direction)<=0)continue;
        float3 contribution=light.color.rgb*light.color.w*attenuation;
        if(any(contribution>0))RtrLocalCandidate(RtrAnalyticEdgeKey(index));
        if(light.cone.z>0){float3 visibility=RtrShadow(receiver,direction,distance);
            if(light.position.w==1)RtrLocalVisibility(RtrAnalyticEdgeKey(index),visibility,contribution);
            contribution*=visibility;}
        // SceneLight has no baked-baseline layer; its declared additive sources are dynamic.
        RtrPhoton(183,contribution);
        local+=contribution;dynamic+=contribution;
    }
    RTR_TIME_END(analyticTime,RTR_DETAIL(Analytic))
#endif
}
// Preserve extension source compatibility; coverage is needed only by the
// explicit host-response contract, never by legacy correction or GI.
void RtrSparseLocal(RtrReceiver receiver,out float3 local,out float3 dynamic,bool needDynamic=true,bool primary=false)
{
    bool ignored;RtrSparseLocalWithCoverage(receiver,local,dynamic,ignored,needDynamic,primary,false);
}
void RtrLocal(RtrReceiver receiver,out float3 local,out float3 dynamic,bool needDynamic=true,bool primary=false)
{
    bool ignored;RtrLocalWithCoverage(receiver,local,dynamic,ignored,needDynamic,primary,false);
}
float3 RtrVertexBaselineResponse(RtrReceiver receiver,bool displaySky=false)
{
#ifdef RTR_DIRECT_ONLY
    return receiver.vertexResponse;
#else
    InstanceData instance=t_Instances[receiver.instance];
    RtrGeometryAttributes geometry=t_GeometryBaselines[instance.firstGeometryIndex+receiver.geometry];
    if(receiver.primitive>=geometry.triangles)return RtrHostResponseSampleRgb(receiver.baseline);
    RtrInstance attributes=t_InstanceAttributes[receiver.instance];uint first=geometry.offset+receiver.primitive*3;
    float3 bary=float3(1-receiver.barycentrics.x-receiver.barycentrics.y,receiver.barycentrics),result=0;
    [unroll]for(uint corner=0;corner<3;corner++){
        float2 q=saturate(t_Baselines[first+corner].baseline*attributes.baseline.xy+attributes.baseline.zw)*15;
        uint2 a=uint2(q),b=min(a+1,15);float2 f=frac(q);
        float2 resolved=lerp(lerp(t_BaselineLookup[a.y*16+a.x],t_BaselineLookup[a.y*16+b.x],f.x),
            lerp(t_BaselineLookup[b.y*16+a.x],t_BaselineLookup[b.y*16+b.x],f.x),f.y);
        float3 response=RtrHostResponseSampleRgb(resolved);
#ifdef RTR_WORLD_OPTICAL_LIBRARY
        // Only adjust the displayed sky component. Native direct gain is
        // measured against the unmodified installed lightmap, even at night.
        if(displaySky&&world.minerals.z>0&&q.y>0){
            float2 lampCoord=lerp(t_BaselineLookup[a.x],t_BaselineLookup[b.x],f.x);
            float3 skyOnly=max(0,response-RtrHostResponseSampleRgb(lampCoord));
            float diffuse=dot(skyOnly,float3(.213,.715,.072));
            float3 moon=lerp(diffuse,skyOnly,.15)*float3(.42,.45,.50);
            response+=(moon-skyOnly)*world.minerals.z;
        }
#endif
        result+=response*bary[corner];
    }
    return result;
#endif
}
float3 RtrHostLitResponse(RtrReceiver receiver,float3 local,float3 dynamic,bool staticCovered,float3 sunVisibility,float3 moonVisibility,float3 skyBlocked)
{
    float3 targetLocal=staticCovered?saturate(local):max(receiver.baseline.x,saturate(dynamic));
    float weight=g.sun.w>0?saturate(g.sun.w):saturate(g.moon.w);
    float3 directionalVisibility=g.sun.w>0?sunVisibility:moonVisibility;
    float3 targetSky=receiver.baseline.y*lerp(1,directionalVisibility,weight);
    if(g.style.moonAndMode.w>=3){
        float3 blocked=g.style.correction.z*g.sun.w*(1-sunVisibility)
            +g.style.correction.w*g.moon.w*g.style.moonAndMode.rgb*(1-moonVisibility);
        targetSky=receiver.baseline.y*(1-saturate((1-receiver.baseline.x)*(blocked+skyBlocked)));
    }else{
        targetSky*=1-saturate((1-receiver.baseline.x)*skyBlocked);
    }
    RtrPhoton(173,targetLocal);RtrPhoton(174,targetSky);
    float3 response;
    [unroll]for(uint channel=0;channel<3;channel++)
        response[channel]=RtrHostResponseSample(channel,float2(targetLocal[channel],targetSky[channel]));
    return response;
}
float3 RtrHostResponseGain(RtrReceiver receiver,float3 local,float3 dynamic,bool staticCovered,float3 sunVisibility,float3 moonVisibility,float3 skyBlocked)
{
    float3 baselineResponse=g.style.moonAndMode.w==4?RtrVertexBaselineResponse(receiver):RtrHostResponseSampleRgb(receiver.baseline);
    float3 targetResponse=RtrHostLitResponse(receiver,local,dynamic,staticCovered,sunVisibility,moonVisibility,skyBlocked);
    RtrPhoton(175,baselineResponse);RtrPhoton(176,targetResponse);
    RtrPhoton(177,float3(g.style.limits.xy,g.style.moonAndMode.w));
    RtrPhoton(178,sunVisibility);RtrPhoton(179,moonVisibility);RtrPhoton(180,skyBlocked);
    float3 gain;
    [unroll]for(uint channel=0;channel<3;channel++){
        float before=baselineResponse[channel];
        float after=targetResponse[channel];
        gain[channel]=before>0?after/before:(g.style.moonAndMode.w>=3||after==0?1:g.style.limits.y);
    }
    float influence=saturate(receiver.visibility)*(1-saturate(receiver.fog));
    return clamp(lerp(1,gain,influence),g.style.limits.x,g.style.limits.y);
}
float3 RtrIncident(RtrReceiver receiver)
{
    float3 local,dynamic;RtrLocal(receiver,local,dynamic,false);float cosine=max(dot(receiver.normal,g.sun.xyz),0);
    if(g.sun.w*cosine>0)local+=g.sunColor.rgb*g.sun.w*cosine*RtrShadow(receiver,g.sun.xyz,1e20);
    cosine=max(dot(receiver.normal,g.moon.xyz),0);
    if(g.moon.w*cosine>0)local+=g.style.moonAndMode.rgb*g.moon.w*cosine*RtrShadow(receiver,g.moon.xyz,1e20);
    return local;
}
float3 RtrSurfaceEmission(MaterialConstants material,RtrGeometryAttributes mapping,float2 uv)
{
    float3 emission=material.emissiveColor;
    if((material.flags&MaterialFlags_UseEmissiveTexture)!=0)
        emission*=RtrSampleTexture(material.emissiveTextureIndex,uv,mapping.emissivePolicy).rgb;
    return emission;
}
float3 RtrSurfaceEmission(RtrReceiver hit)
{
    uint index=t_Instances[hit.instance].firstGeometryIndex+hit.geometry;
    RtrGeometryAttributes mapping=t_GeometryBaselines[index];
    MaterialConstants material=RtrMaterial(t_Geometry[index],hit.primitive,mapping);
    return RtrSurfaceEmission(material,mapping,hit.uv);
}
float3 RtrOneBounce(RtrReceiver receiver)
{
    if(g.grid.w==0||receiver.diffuseWeight<=0)return 0;
    float3 axis=abs(receiver.normal.y)<.999?float3(0,1,0):float3(1,0,0);
    float3 tangent=RtrNormalize(cross(axis,receiver.normal)),bitangent=cross(receiver.normal,tangent),sum=0;
    for(uint i=0;i<g.grid.w;i++)
    {
        float radius=sqrt((float(i)+.5)/g.grid.w),angle=(float(i)+.5)*2.39996323;
        float3 direction=tangent*(radius*cos(angle))+bitangent*(radius*sin(angle))+receiver.normal*sqrt(max(0,1-radius*radius));
        RtrCount(3);RtrReceiver bounce;
#ifdef RTR_WORLD_AUDIT
        AuditSum(338,1);
#endif
        if(RtrTrace(receiver.position+receiver.geometricNormal*g.gi.z,direction,g.gi.x,4,bounce)){
            float3 outgoing=RtrSurfaceEmission(bounce);
            if(bounce.diffuseWeight>0)outgoing+=bounce.albedo*bounce.diffuseWeight*RtrIncident(bounce);
            sum+=outgoing*bounce.opacity*bounce.visibility;
        }
    }
    // Unit-albedo packets are composited against the current high-resolution
    // raster. Only omit the primary albedo, never the bounce material.
    float3 primaryAlbedo=(g.publication.w&0x08000000u)!=0?float3(1,1,1):receiver.albedo;
    return primaryAlbedo*receiver.diffuseWeight*sum*(g.gi.y/g.grid.w)*receiver.visibility*(1-receiver.fog);
}
#ifndef RTR_LIGHTING_EXTENSION
static float3 rtrDirectionalSpecular;
static float rtrSunClass;
#include "RtrRefinementGeometry.hlsli"

bool RtrSunIsPrimary()
{
    return g.sun.w>0 && (g.moon.w<=0 || g.sun.w*g.style.correction.z>=g.moon.w*g.style.correction.w);
}

#ifdef RTR_REGIONAL_DIRECT
void RtrStoreSunEvidence(uint2 pixel,bool valid,RtrReceiver receiver,uint writeMask)
#else
void RtrStoreSunEvidence(uint2 pixel,bool valid,RtrReceiver receiver)
#endif
{
#ifndef RTR_REGIONAL_DIRECT
    const uint writeMask=g.grid.z;
#endif
    // Keep zero-depth relief texels eligible: they can sit immediately beside
    // a deep intersection. Store geometric normals even on other receivers so
    // the classifier cannot mistake a material micro-normal for a sheet break.
    if((writeMask&512)!=0)
        u_ReliefDepth[pixel]=valid?RtrPackRefinementGeometry(receiver.geometricNormal,
            receiver.reliefTexture>=0&&receiver.opacity>=.99&&receiver.transmission<.01&&receiver.diffuseWeight>0
            ?receiver.reliefDepth:-1.):-1.;
    if((writeMask&(32|256))!=0){
        float4 evidence=valid&&rtrSunClass!=0?float4(receiver.distance*rtrSunClass,receiver.geometricNormal):0;
        if(valid&&rtrEmitterFace.x!=0)evidence=float4(0,rtrEmitterFace);
        u_SunEvidence[pixel]=evidence;
    }
}

float3 RtrDiffuseSkyBlocked(RtrReceiver receiver)
{
    // The host light map already handles deep interiors. Limit the additional
    // physically traced obscurance to sky-lit receivers which can show it.
    if(g.skyOcclusion.x<=0||receiver.baseline.y<=.05||receiver.baseline.x>=.92
        ||receiver.visibility*(1-receiver.fog)<=.01)return 0;
    // Two fixed samples of a zenith-bright diffuse dome. They are independent
    // of camera and frame number, so moving across a roof does not introduce
    // stochastic noise. Clip to published local caster reach on the host.
    static const float3 directions[2]={float3(.42,.8,.4289522),float3(-.42,.8,-.4289522)};
    float3 blocked=0;
    float weight=0;
#if defined(RTR_NO_LOCAL_LIGHTS) || defined(RTR_CONTOUR_GAIN_ONLY) || defined(RTR_SECONDARY_GRASS_GAIN) || defined(RTR_SHARED_SHADOW_TRAVERSAL)
    [loop]for(uint i=0;i<2;i++){
#else
    [unroll]for(uint i=0;i<2;i++){
#endif
        float cosine=max(0,dot(receiver.geometricNormal,directions[i]));
        if(cosine>0){
            RayDesc ray;ray.Origin=receiver.position+receiver.geometricNormal*g.gi.z;
            ray.Direction=directions[i];ray.TMin=g.gi.z;ray.TMax=max(g.gi.z,g.skyOcclusion.y);
            uint partial;
            float3 visibility;
#ifdef RTR_SPARSE_VISIBILITY
            [branch]if(!RtrReadVisibility(2+i,receiver.position,ray.Direction,ray.TMax,visibility)){
                rtrCacheableShadow=true;
#endif
                visibility=RtrShadowRaySample(ray,0,false,partial);
#ifdef RTR_SPARSE_VISIBILITY
                RtrRecordVisibility(2+i,visibility);
            }
#endif
            blocked+=cosine*(1-visibility);
            weight+=cosine;
        }
    }
    return g.skyOcclusion.x*blocked/max(.8,weight);
}

// Isotropic GGX, height-correlated Smith and Schlick Fresnel. The point-on-disk
// approximation evaluates the central direction, not a new visibility ray.
float3 RtrDirectionalReflection(RtrReceiver r,float3 view,float3 light)
{
    float NoL=dot(r.normal,light),NoV=dot(r.normal,view);
    if(NoL<=0||NoV<=0||dot(r.geometricNormal,light)<=0||dot(r.geometricNormal,view)<=0)return 0;
    float3 halfVector=RtrNormalize(view+light);
    float NoH=saturate(dot(r.normal,halfVector)),VoH=saturate(dot(view,halfVector));
    float alpha=max(.002,r.roughness*r.roughness),a2=alpha*alpha;
    float d=(1-NoH*NoH)+NoH*NoH*a2;
    float distribution=a2/(3.14159265*d*d);
    float visibility=.5/max(1e-6,NoL*sqrt(a2+(1-a2)*NoV*NoV)+NoV*sqrt(a2+(1-a2)*NoL*NoL));
    float f=1-VoH,f2=f*f;
    return (r.specularF0+(1-r.specularF0)*f2*f2*f)*(distribution*visibility*NoL);
}

void RtrStoreDirectionalSpecular(uint2 pixel,bool valid,float opacity)
{
    if((g.grid.z&16)!=0){
        float3 color=valid?rtrDirectionalSpecular:0;
        color=float3(isfinite(color.x)?clamp(color.x,0,65504):0,isfinite(color.y)?clamp(color.y,0,65504):0,isfinite(color.z)?clamp(color.z,0,65504):0);
        u_DirectionalSpecular[pixel]=float4(color,valid?opacity:0);
    }
}

float3 RtrReflectedLight(RtrReceiver hit,bool resolveLighting)
{
#ifdef RTR_WORLD_OPTICAL_LIBRARY
    // Both response modes trace the same receiver. Keep a single local-light
    // walk and a single directional query site, preserving sun-before-moon order.
    bool host=g.style.moonAndMode.w>=2;
    float3 local=hit.baseline.x*hit.baseline.x;
    float3 response=0;
    if(resolveLighting){
        float3 dynamic;bool covered;
        RtrLocalWithCoverage(hit,local,dynamic,covered,host,false,host,host);
        float3 sunVisibility=1,moonVisibility=1;
        bool skyResponds=!host||(hit.baseline.y!=0&&(g.style.moonAndMode.w<3||hit.baseline.x!=1));
        [loop]for(uint light=0;light<2;light++){
            float4 source=light==0?g.sun:g.moon;
            float cosine=max(dot(hit.normal,source.xyz),0);
            if(!skyResponds||source.w<=0||cosine<=0)continue;
            float3 visibility=RtrShadow(hit,source.xyz,1e20);
            if(!host)local+=(light==0?g.sunColor.rgb:g.style.moonAndMode.rgb)*source.w*cosine*visibility;
            else if(light==0)sunVisibility=visibility;else moonVisibility=visibility;
        }
        if(host)response=RtrHostLitResponse(hit,local,dynamic,covered,sunVisibility,moonVisibility,0);
    }else if(host)response=RtrHostResponseSampleRgb(hit.baseline);
    if(!host)return hit.baseline.y*g.fogControl.w+local;
    return lerp(response/12.92,pow((response+.055)/1.055,2.4),step(.04045,response));
#else
    if(g.style.moonAndMode.w>=2){
        // Native terrain color and the reflection must use the same host light
        // response. Physical sky luma alone omits the host's ambient fill.
        float3 response=RtrHostResponseSampleRgb(hit.baseline);
        [branch]if(resolveLighting){
            float3 local,dynamic;
            bool covered;
            RtrLocalWithCoverage(hit,local,dynamic,covered,true,false,true,true);
    float3 sunVisibility=1,moonVisibility=1;
            bool skyResponds=hit.baseline.y!=0 && (g.style.moonAndMode.w<3 || hit.baseline.x!=1);
#ifdef RTR_TERMINAL_PROBE
            skyResponds=skyResponds || rtrProbeSelected;
#endif
            if(skyResponds && g.sun.w>0&&dot(hit.normal,g.sun.xyz)>0) sunVisibility=RtrShadow(hit,g.sun.xyz,1e20);
            if(skyResponds && g.moon.w>0&&dot(hit.normal,g.moon.xyz)>0) moonVisibility=RtrShadow(hit,g.moon.xyz,1e20);
#ifdef RTR_TERMINAL_PROBE
            RTR_TERMINAL_PROBE(29,covered?1:0,float4(local,hit.baseline.x));
            RTR_TERMINAL_PROBE(30,0,float4(dynamic,hit.baseline.y));
            RTR_TERMINAL_PROBE(31,0,float4(sunVisibility,g.sun.w));
            RTR_TERMINAL_PROBE(32,0,float4(moonVisibility,g.moon.w));
#endif
            response=RtrHostLitResponse(hit,local,dynamic,covered,sunVisibility,moonVisibility,0);
        }
        return lerp(response/12.92,pow((response+.055)/1.055,2.4),step(.04045,response));
    }
    float local=hit.baseline.x*hit.baseline.x;
    float3 incident=hit.baseline.y*g.fogControl.w+local;
    if(resolveLighting) incident=hit.baseline.y*g.fogControl.w+RtrIncident(hit);
    return incident;
#endif
}

float3 RtrReflectedSurface(RtrReceiver hit,bool resolveLighting)
{
    float3 reflected=RtrSurfaceEmission(hit);
    if(hit.diffuseWeight>0)reflected+=hit.albedo*hit.diffuseWeight*RtrReflectedLight(hit,resolveLighting);
    return reflected;
}

float3 RtrFilmScene(float3 origin,float3 direction,float reach,float sky,bool resolveLighting)
{
    RtrReceiver hit;
    if(!RtrTrace(origin,direction,reach,RtrSecondarySurfaces,hit))return sky;
    float3 surface=RtrReflectedSurface(hit,resolveLighting);
    float coverage=(1-smoothstep(reach*.7,reach,hit.distance))*hit.opacity*hit.visibility;
    return lerp(sky,surface,coverage);
}

float3 RtrFilmEnvironment(RtrReceiver receiver,float3 view,float film,float filmRoughness,float wetF0,float NoV)
{
    float3 reflected=reflect(-view,receiver.normal);
    if(dot(reflected,receiver.geometricNormal)<=0)
        reflected=reflect(-view,receiver.geometricNormal);
    float zenith=saturate(reflected.y);
    float blur=filmRoughness*filmRoughness;
    // A broad lobe integrates the sky gradient and spreads grazing response across more angles.
    float sky=g.fogControl.w*lerp(lerp(.68,1.32,zenith),1.,blur);
    float grazing=1-NoV;
    float grazing2=grazing*grazing;
    float grazingPeak=grazing2*grazing2*grazing;
    float filmWeight=film*(wetF0+lerp((1-wetF0)*grazingPeak,.30*grazing2,blur));
    float3 radiance=sky;
    // Broad lobes keep nearby scene color with low contrast. Reuse one hit per
    // wet pixel; rough surfaces mix more of the stable sky environment into it.
    float sceneWeight=lerp(.38,.85,1-smoothstep(.22,.62,filmRoughness));
    [branch]if(sceneWeight*filmWeight>.003&&zenith>0){
        const float resolvedLightingRoughness=.42;
        float spread=smoothstep(resolvedLightingRoughness,.78,filmRoughness);
        float3 origin=receiver.position+receiver.geometricNormal*g.gi.z;
        float reach=lerp(16.,8.,spread);
        float3 scene=RtrFilmScene(origin,reflected,reach,sky,filmRoughness<resolvedLightingRoughness);
        radiance=lerp(sky,scene,sceneWeight);
    }
    return filmWeight*radiance;
}

#ifdef RTR_CONTOUR_GAIN_ONLY
static bool rtrSampleOpaqueFootprint=false;
static bool rtrSampleChromaticFootprint=false;
#endif
#ifdef RTR_WORLD_RECEIVER
static bool rtrWorldRefineDirectional=false;
static float rtrWorldSunConfidence=0;
#endif
float3 RtrDirectVisibility(RtrReceiver receiver,float3 direction,uint light)
{
#ifdef RTR_WORLD_TRIAL
    if(WorldTrial()==5||WorldTrial()==17)return 1;
#endif
#ifdef RTR_WORLD_AUDIT
    uint savedKind=auditKind;auditKind=2+light;auditSlot=0xffffffffu;
    RTR_TIME_BEGIN(diskSun,rtrTimingLane&&light==0)
    RTR_TIME_BEGIN(diskMoon,rtrTimingLane&&light!=0)
#endif
#ifdef RTR_CONTOUR_GAIN_ONLY
    if((g.fogControl.y>0||rtrSampleOpaqueFootprint||rtrSampleChromaticFootprint)&&((light==0)==RtrSunIsPrimary())){
        // Four fixed equal-area sectors of the emitter disc. Match its
        // second moment without reorienting the sample pattern with the eye.
        float3 u=RtrNormalize(cross(direction,abs(direction.y)<.95?float3(0,1,0):float3(1,0,0)));
        float3 v=cross(direction,u);float3 sum=0;
        [loop]for(uint k=0;k<4;++k){
            float3 offset=(k<2?u:v)*((k&1)?-.70710678:.70710678);
            RtrReceiver sample=receiver;
            if(rtrSampleOpaqueFootprint||rtrSampleChromaticFootprint){
                const float2 rotated[4]={float2(-.375,-.125),float2(.375,.125),float2(-.125,.375),float2(.125,-.375)};
                const float2 quadrants[4]={float2(-.25,-.25),float2(.25,.25),float2(-.25,.25),float2(.25,-.25)};
                float2 tap=rtrSampleChromaticFootprint?quadrants[k]:rotated[k];
                sample.position+=rtrReceiverDx*tap.x+rtrReceiverDy*tap.y;
            }
            sum+=RtrShadow(sample,RtrNormalize(direction+g.fogControl.y*offset),1e20);
        }
        return sum*.25;
    }
#endif
    float3 visibility;
#ifdef RTR_SPARSE_VISIBILITY
    [branch]if(RtrReadVisibility(light,receiver.position,direction,1e20,visibility))return visibility;
    rtrCacheableShadow=true;
#endif
    visibility=RtrShadow(receiver,direction,1e20);
#ifdef RTR_WORLD_RECEIVER
    const bool primary=(light==0)==RtrSunIsPrimary();
    if(primary){
        const float minimum=min(visibility.r,min(visibility.g,visibility.b));
        const float maximum=max(visibility.r,max(visibility.g,visibility.b));
        // Spend at most one additional shadow evaluation on this coarse cell.
        // Fractional visibility indicates real support from a caster footprint;
        // it does not reject this surface's already valid centre contribution.
        const float priority=saturate(4*minimum*(1-maximum));
        const float angularRadius=max(g.fogControl.y,0);
        if(rtrWorldRefineDirectional&&angularRadius>0&&priority>0){
            const float3 tangent=RtrNormalize(cross(direction,abs(direction.y)<.95?float3(0,1,0):float3(1,0,0)));
            const float3 offsetDirection=RtrNormalize(direction+tangent*(.5*angularRadius));
            const float3 extra=RtrShadow(receiver,offsetDirection,1e20);
            visibility=lerp(visibility,extra,.25*priority);
        }
        rtrWorldSunConfidence=1-priority;
    }
#endif
#ifdef RTR_SPARSE_VISIBILITY
    RtrRecordVisibility(light,visibility);
#endif
#ifdef RTR_WORLD_AUDIT
    RTR_TIME_END(diskSun,WorldSun) RTR_TIME_END(diskMoon,WorldMoon)
    AuditVisibilityBin(light==0?500:504,visibility);
    AuditDetail(14+min(light,1u),uint4(asuint(direction),AuditVisibility(visibility)));
    auditKind=savedKind;
#endif
#ifdef RTR_WORLD_RECEIVER
    rtrWorldPartialShadow|=!all(visibility==0)&&!all(visibility==1);
#endif
    return visibility;
}
void RtrResetDirectEvidence()
{
#ifdef RTR_SHADOW_RECTANGLE
    // A grass worker can process several distinct receivers in one invocation.
    rtrWallAxis=3;
#endif
    rtrDirectionalSpecular=0;
    rtrSunClass=0;
    rtrEmitterFace=0;
    rtrLocalKey=0;rtrLocalSide=0;rtrWatchLocal=false;rtrLitHint=0;rtrLitScore=0;
#ifdef RTR_POINT_SOURCE_TRACE
    rtrDirectEntered=true;
#endif
}
void RtrBeginLocalLighting(RtrReceiver receiver)
{
    rtrWatchLocal=(g.grid.z&256)!=0&&(receiver.coverageTraits&RtrPointEdgeReceiver)!=0&&dot(receiver.normal,receiver.geometricNormal)>.99999;
#ifdef RTR_POINT_SOURCE_TRACE
    rtrTagEnabled=rtrWatchLocal;
#endif
}

float3 RtrGainFromLocalLight(RtrReceiver receiver,float3 local,float3 dynamic,bool staticCovered)
{
        rtrWatchLocal=false;
        bool response=g.style.moonAndMode.w>=2;
        float3 sunVisibility=1,moonVisibility=1;
#ifdef RTR_SECONDARY_GRASS_GAIN
        // RtrHostLitResponse multiplies targetSky by baseline.y. In modes
        // 3/4 its entire shadow correction is also weighted by 1-baseline.x.
        // Only this packet pass can omit queries: it emits RGB, not sun tags.
        if(response && (receiver.baseline.y==0 || (g.style.moonAndMode.w>=3 && receiver.baseline.x==1))){
            rtrCoverageFiltering=false;
            return RtrHostResponseGain(receiver,local,dynamic,staticCovered,1,1,0);
        }
#endif
RTR_TIME_BEGIN(sunLight,rtrTimingLane)
#if defined(RTR_NO_LOCAL_LIGHTS) || defined(RTR_CONTOUR_GAIN_ONLY) || defined(RTR_SECONDARY_GRASS_GAIN) || defined(RTR_SHARED_SHADOW_TRAVERSAL)
        // Keep a single copy of the inline ray traversal in the directional
        // PSO. Unrolling two lights and four coverage taps greatly increases
        // driver compilation time without changing the set of rays.
        [loop]for(uint light=0;light<2;++light){
            const float4 source=light==0?g.sun:g.moon;
            if(source.w<=0||dot(receiver.normal,source.xyz)<=0)continue;
            const float3 visibility=RtrDirectVisibility(receiver,source.xyz,light);
            if(light==0)sunVisibility=visibility;else moonVisibility=visibility;
        }
#else
        if(g.sun.w>0&&dot(receiver.normal,g.sun.xyz)>0){
            sunVisibility=RtrDirectVisibility(receiver,g.sun.xyz,0);
        }
        if(g.moon.w>0&&dot(receiver.normal,g.moon.xyz)>0)moonVisibility=RtrDirectVisibility(receiver,g.moon.xyz,1);
#endif
        RTR_TIME_END(sunLight,RTR_DETAIL(SunShadow))
        RtrPhoton(84,local);
        RtrPhoton(85,dynamic);
        RtrPhoton(86,float3(staticCovered,receiver.baseline.x,receiver.baseline.y));
        if((g.grid.z&(32|256))!=0&&receiver.opacity>=.99&&(g.sun.w>0||g.moon.w>0)){
            bool useSun=RtrSunIsPrimary();
            float3 direction=useSun?g.sun.xyz:g.moon.xyz;
            if(dot(receiver.geometricNormal,direction)>.005&&dot(receiver.normal,direction)>0){
                float3 visibility=useSun?sunVisibility:moonVisibility;
                if(all(visibility==0))rtrSunClass=-1;
                else if(all(visibility==1))rtrSunClass=1;
            }
        }
#if !defined(RTR_CONTOUR_GAIN_ONLY) && !defined(RTR_SECONDARY_GRASS_GAIN)
        if((g.grid.z&16)!=0){
#ifndef RTR_DISPLAY_RECEIVER
            float3 view=RtrNormalize(g.cameraNear.xyz-receiver.position);
            float influence=saturate(receiver.visibility)*(1-saturate(receiver.fog));
            float NoV=dot(receiver.geometricNormal,view);
            [branch]if(g.fogControl.z>0&&receiver.opacity>=.99&&receiver.transmission<.01&&NoV>0&&influence>.01){
                float exposure=smoothstep(.04,.22,receiver.baseline.y)*smoothstep(.55,.95,receiver.geometricNormal.y);
                float wet=g.fogControl.z*exposure;
                [branch]if(wet>0){
                    // Roughness is the fallback proxy for absorption when the host has no porosity map.
                    float porosity=receiver.porosity>=0?receiver.porosity:receiver.roughness*receiver.roughness*(1-receiver.metalness);
                    float film=wet*lerp(1,.80,porosity);
                    float filmRoughness=receiver.roughness*lerp(1,.64,film);
                    float wetF0=lerp(.18,.065,smoothstep(.25,.85,receiver.roughness));
                    float roughnessScale=lerp(1,g.wetFilmResponse.z,smoothstep(g.wetFilmResponse.x,g.wetFilmResponse.y,receiver.roughness));
                    RTR_TIME_BEGIN(filmTime,rtrTimingLane) rtrDirectionalSpecular=RtrFilmEnvironment(receiver,view,film,filmRoughness,wetF0,saturate(NoV))*roughnessScale; RTR_TIME_END(filmTime,RTR_DETAIL(Film))
                    receiver.roughness=lerp(receiver.roughness,max(.16,filmRoughness),film);
                    receiver.specularF0=lerp(receiver.specularF0,wetF0,film);
                }
            }
            // Trace one reflected ray only for a resolved, polished authored surface.
            [branch]if(receiver.porosity>=0&&receiver.transmission<.01&&receiver.roughness<.48&&NoV>0&&influence>.01){
                float3 direction=reflect(-view,receiver.normal);
                float weight=(1-smoothstep(.16,.48,receiver.roughness))*(1-smoothstep(16.,36.,receiver.distance));
                float nv=1-saturate(dot(view,receiver.normal));
                float3 f=receiver.specularF0+(1-receiver.specularF0)*nv*nv*nv*nv*nv;
                [branch]if(dot(direction,receiver.geometricNormal)>0&&max(f.x,max(f.y,f.z))*weight>.02){
                    float3 scene=RtrFilmScene(receiver.position+receiver.geometricNormal*g.gi.z,direction,24.,0,false);
                    rtrDirectionalSpecular+=scene*f*weight;
                }
            }
#endif
            // This visibility also contributes to host diffuse response. Keep
            // it in the display-centre pass even though it emits no reflection.
            if(receiver.reliefDepth>0&&g.sun.w>0&&any(sunVisibility>0)){
                float reliefVisibility=RtrReliefVisibility(receiver,g.sun.xyz);
#ifdef RTR_PHOTON_X
                RtrPhoton(91,float3(reliefVisibility,receiver.reliefDepth,receiver.distance));
#endif
                sunVisibility*=reliefVisibility;
            }
#ifndef RTR_DISPLAY_RECEIVER
            if(g.sun.w>0&&any(sunVisibility>0))rtrDirectionalSpecular+=RtrDirectionalReflection(receiver,view,g.sun.xyz)*g.sunColor.rgb*sunVisibility*g.sun.w;
            if(g.moon.w>0&&any(moonVisibility>0))rtrDirectionalSpecular+=RtrDirectionalReflection(receiver,view,g.moon.xyz)*g.style.moonAndMode.rgb*moonVisibility*g.moon.w;
            rtrDirectionalSpecular*=influence;
#endif
        }
#ifdef RTR_PHOTON_X
        RtrPhoton(90,float3(sunVisibility.x,moonVisibility.x,receiver.fog));
#endif
#endif
        RTR_TIME_BEGIN(sky,rtrTimingLane) float3 skyBlocked=RtrDiffuseSkyBlocked(receiver); RTR_TIME_END(sky,RTR_DETAIL(Sky))
        RTR_TIME_BEGIN(response,rtrTimingLane)
#ifdef RTR_GRID_BATCH
        // Mode 3/4 uses a scalar baseline times a per-channel blocker.
        // Retain that basis only when the blocker is achromatic. A static
        // zero must still replace baked local light, hence the separate bit.
#ifdef RTR_PAGE_PIPELINE
        rtrResponsePair=0;
        if(response&&(world.bounceReady.w&32u)!=0&&g.style.moonAndMode.w>=3&&
           receiver.scattering==0&&receiver.diffuseWeight>0&&receiver.transmission==0&&g.fogControl.z==0){
            float3 loss=g.style.correction.z*g.sun.w*(1-sunVisibility)+
                g.style.correction.w*g.moon.w*g.style.moonAndMode.rgb*(1-moonVisibility)+skyBlocked;
            float3 level=staticCovered?local:dynamic;
            if(all(isfinite(level))&&all(isfinite(loss))&&all(loss>=0)&&all(loss<=65504)){
                rtrResponsePair=(f32tof16(saturate(level))&0x7fffu)|((f32tof16(loss)&0x7fffu)<<16);
                rtrResponsePair.x|=0x80000000u|(uint(staticCovered)<<15);
            }
        }
#else
        if((world.bounceReady.w&32u)!=0&&RtrCompactWorld()&&g.style.moonAndMode.w>=3&&
           receiver.scattering==0&&receiver.diffuseWeight>0&&receiver.transmission==0&&g.fogControl.z==0){
            float3 loss=g.style.correction.z*g.sun.w*(1-sunVisibility)+
                g.style.correction.w*g.moon.w*g.style.moonAndMode.rgb*(1-moonVisibility)+skyBlocked;
            float3 level=staticCovered?local:dynamic;
            if(all(isfinite(level))&&all(loss==loss.xxx)&&loss.x>=0&&loss.x<=2){
                uint3 rgb=uint3(round(saturate(level)*127));
                rtrWorldDiffuseBasis=0x80000000u|(uint(staticCovered)<<30)|(uint(round(loss.x*255.5))<<21)|
                    (rgb.z<<14)|(rgb.y<<7)|rgb.x;
            }
        }
#endif
#endif
        float3 gain=response?RtrHostResponseGain(receiver,local,dynamic,staticCovered,sunVisibility,moonVisibility,skyBlocked)
            :RtrStyleGain(g.style,receiver.baseline,receiver.visibility,receiver.fog,local,dynamic,g.sun.w,sunVisibility,g.moon.w,moonVisibility);
        if(!response)gain=max(g.style.limits.x,gain-skyBlocked*receiver.baseline.y*(1-receiver.baseline.x)*receiver.visibility*(1-receiver.fog));
        // Thin material returns a fraction of blocked diffuse light, not specular or emission.
        gain+=receiver.scattering*.5*max(0,1-gain)*abs(dot(receiver.normal,g.sun.xyz))*saturate(g.sun.w);
        RtrPhoton(87,gain);
        RtrPhoton(88,float3(sunVisibility.x,moonVisibility.x,skyBlocked.x));
        RtrPhoton(89,float3(receiver.visibility,receiver.fog,receiver.diffuseWeight));
        rtrCoverageFiltering=false;
        RTR_TIME_END(response,RTR_DETAIL(Response)) return gain;
}

float3 RtrDirectGain(RtrReceiver receiver)
{
    RtrResetDirectEvidence();
    if(g.style.moonAndMode.w==4&&receiver.diffuseWeight<=0)return 1;
#ifndef RTR_DIRECT_ONLY
    if((g.grid.z&1)==0){rtrCoverageFiltering=false;return 1;}
#endif
    float3 local=0,dynamic=0;
    bool staticCovered=false;
#ifndef RTR_NO_LOCAL_LIGHTS
#ifdef RTR_SECONDARY_GRASS_GAIN
    // The packet producer already rejected unmasked geometry. A masked
    // receiver cannot carry the opaque local-edge bit; no aperture lookup applies.
    rtrWatchLocal=false;
#else
    RtrBeginLocalLighting(receiver);
#endif
    bool response=g.style.moonAndMode.w>=2;
    RTR_TIME_BEGIN(loc,rtrTimingLane)
    RtrLocalWithCoverage(receiver,local,dynamic,staticCovered,true,true,response,response);
    RTR_TIME_END(loc,RTR_DETAIL(GainLocal))
#if defined(RTR_APERTURE_FIELD) && !RTR_APERTURE_BUILD && !defined(RTR_CONTOUR_GAIN_ONLY)
    // Host response uses exactly one of these two channels. Preserve its
    // support bit independently of energy (a shadowed static source counts).
    // This is a current-frame irradiance measurement. A cutout along the
    // light path affects the integral, not the validity of the measurement.
    if(dot(receiver.normal,receiver.geometricNormal)>.99999)
        rtrReceiverLighting=float4(saturate(staticCovered?local:dynamic),staticCovered?1:-1);
#endif
#endif
    RTR_TIME_BEGIN(dir,rtrTimingLane) float3 result=RtrGainFromLocalLight(receiver,local,dynamic,staticCovered); RTR_TIME_END(dir,RTR_DETAIL(GainDirectional)) return result;
}
void RtrEvaluateReceiver(RtrReceiver receiver,out float3 gain,out float3 indirect,
                         uint retain=0,float3 retainedSignal=float3(0,0,0))
{
#ifdef RTR_WORLD_RECEIVER
    // Only certified mask points with zero specular can enter this branch.
    // Clear all per-receiver state just as the full direct path would.
    [branch]if(retain==1u){
        RtrResetDirectEvidence();rtrCoverageFiltering=false;gain=retainedSignal;
    }else
#endif
    gain=RtrDirectGain(receiver);
#ifdef RTR_WORLD_AUDIT
    uint bounceStart=RtrTimingClock();
#endif
#ifdef RTR_WORLD_TRIAL
    trialList=0;
    if(WorldTrial()==6){indirect=0;return;}
#endif
#ifdef RTR_WORLD_RECEIVER
    [branch]if(retain==2u){indirect=retainedSignal;return;}
#endif
#ifdef RTR_WORLD_AUDIT
    auditKind=4;RTR_TIME_BEGIN(bounceAudit,rtrTimingLane)
#endif
    indirect=(g.grid.z&2)!=0?RtrOneBounce(receiver):0;
#ifdef RTR_WORLD_AUDIT
    RTR_TIME_END(bounceAudit,WorldBounce) auditKind=0;
#endif
#ifdef RTR_WORLD_AUDIT
    if(rtrTimingLane&&(g.grid.z&2)!=0){AuditWork(153);AuditSum(154,RtrTimingClock()-bounceStart);}
#endif
}
#else
#include RTR_LIGHTING_EXTENSION
#endif
#ifndef RTR_NATIVE_LIGHTING_LIBRARY
[numthreads(8,8,1)]
void main(uint2 pixel:SV_DispatchThreadID)
{
    if(any(pixel>=g.grid.xy))return;RtrSetSourcePixel(pixel);RtrCount(0);
    float2 ndc=(float2(pixel)+.5)/float2(g.grid.xy)*float2(2,-2)+float2(-1,1)+g.farJitter.yz;
    float4 nearView=mul(g.inverseClip,float4(ndc,g.cameraNear.w,1)),farView=mul(g.inverseClip,float4(ndc,g.farJitter.x,1));
    float3 direction=RtrNormalize(mul((float3x3)g.cameraToWorld,farView.xyz/farView.w-nearView.xyz/nearView.w));
    RtrReceiver receiver;float3 gain=1;bool valid=RtrTrace(g.cameraNear.xyz,direction,1e20,1,receiver);
#ifdef RTR_DIRECT_ONLY
    if(valid){RtrPrepareCoverage(receiver,pixel);gain=RtrDirectGain(receiver);}
    gain=float3(isfinite(gain.x)?clamp(gain.x,0,65504):1,isfinite(gain.y)?clamp(gain.y,0,65504):1,isfinite(gain.z)?clamp(gain.z,0,65504):1);
    u_Direct[pixel]=float4(gain,RtrDirectAlpha(valid,receiver.opacity));
    RtrStoreDirectionalSpecular(pixel,valid,receiver.opacity);
    RtrStoreSunEvidence(pixel,valid,receiver);
#else
    float3 indirect=0;
    if((g.grid.z&4)!=0)u_Geometry[pixel]=valid?float4(receiver.normal,receiver.distance):0;
    if((g.grid.z&8)!=0)u_Identity[pixel]=valid?uint4(receiver.instance,receiver.geometry,receiver.primitive,1):uint4(0xffffffff,0xffffffff,0xffffffff,0);
    if(valid){RtrCount(1);RtrPrepareCoverage(receiver,pixel);RtrEvaluateReceiver(receiver,gain,indirect);}
    gain=float3(isfinite(gain.x)?clamp(gain.x,0,65504):1,isfinite(gain.y)?clamp(gain.y,0,65504):1,isfinite(gain.z)?clamp(gain.z,0,65504):1);
    indirect=float3(isfinite(indirect.x)?clamp(indirect.x,0,65504):0,isfinite(indirect.y)?clamp(indirect.y,0,65504):0,isfinite(indirect.z)?clamp(indirect.z,0,65504):0);
    if((g.grid.z&1)!=0)u_Direct[pixel]=float4(gain,RtrDirectAlpha(valid,receiver.opacity));
    if((g.grid.z&2)!=0)u_Indirect[pixel]=float4(indirect,valid?receiver.opacity:0);
    RtrStoreDirectionalSpecular(pixel,valid,receiver.opacity);
    RtrStoreSunEvidence(pixel,valid,receiver);
    RtrFlushWork();
#endif
}
#endif // RTR_NATIVE_LIGHTING_LIBRARY
