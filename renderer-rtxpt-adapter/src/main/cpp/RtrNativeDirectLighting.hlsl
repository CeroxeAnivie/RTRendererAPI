// Receiver outputs without hemispherical GI. The optional indirect plane is
// initialized here for independent transport passes (e.g. dielectric flux).
#define RTR_DIRECT_ONLY 1
#define RTR_NATIVE_LIGHTING_LIBRARY
#ifdef RTR_PHOTON_X
#ifndef RTR_PHOTON_CELL_CAPACITY
#define RTR_PHOTON_CELL_CAPACITY 4096
#endif
#ifndef RTR_PHOTON_TRACE_WIDTH
#define RTR_PHOTON_TRACE_WIDTH 854
#endif
#define RTR_PHOTON_RESERVED_ROWS ((RTR_PHOTON_WIDTH*RTR_PHOTON_HEIGHT*RTR_PHOTON_CELL_CAPACITY+RTR_PHOTON_TRACE_WIDTH-1)/RTR_PHOTON_TRACE_WIDTH)
#endif
#include "RtrNativeLighting.hlsl"

#ifdef RTR_VISIBLE_SURFACE_INPUT
// Positive T: legacy plane hint. Negative T: raster primitive with this
// frame's draw row. No identity can be inferred from a depth match alone.
Texture2D<float4> t_VisibleSurface : register(t0,space5);
StructuredBuffer<uint2> t_RasterOwners : register(t1,space5);

bool RtrRasterReceiver(float4 witness,float3 direction,out RtrReceiver receiver)
{
    receiver=(RtrReceiver)0;
    if(!all(isfinite(witness))||!(-witness.x>g.gi.z)||witness.y<1||witness.y>16383||
       witness.z<0||witness.z>=65535||abs(witness.w)<1||abs(witness.w)>3||
       any(trunc(witness.yzw)!=witness.yzw)||any(g.farJitter.yz!=0))return false;
    uint draw=uint(witness.y),primitive=uint(witness.z);
    if(draw>t_RasterOwners[0].x)return false;
    uint2 owner=t_RasterOwners[draw];
    if(primitive>=owner.y||owner.x==0xffffffffu)return false;
    RtrInstance attr=t_InstanceAttributes[owner.x];
    if(!RtrFullOpaqueCoverage(attr)||(uint(attr.rolesVisibility.x)&1u)==0||attr.rolesVisibility.y!=1)return false;
    InstanceData inst=t_Instances[owner.x];
    // Solid section draws have translation-only instances. A different
    // transform must use DXR's world-to-object and face conventions instead.
    if(any(inst.transform[0].xyz!=float3(1,0,0))||any(inst.transform[1].xyz!=float3(0,1,0))||
       any(inst.transform[2].xyz!=float3(0,0,1)))return false;
    float3 translation=float3(inst.transform[0].w,inst.transform[1].w,inst.transform[2].w);
    GeometryData geom=t_Geometry[inst.firstGeometryIndex];
    RtrGeometryAttributes mapping=t_GeometryBaselines[inst.firstGeometryIndex];
    if(primitive>=mapping.triangles)return false;
    // Recover the actual ray/triangle intersection, not an interpolated
    // receiver between pixels. Use section-local differences for distant chunks.
    ByteAddressBuffer ib=t_Buffers[NonUniformResourceIndex(geom.indexBufferIndex)];
    ByteAddressBuffer vb=t_Buffers[NonUniformResourceIndex(geom.vertexBufferIndex)];
    uint3 tri=ib.Load3(geom.indexOffset+primitive*12);
    float3 a=RtrPosition(vb,geom,tri.x);
    float3 e=RtrPosition(vb,geom,tri.y)-a,f=RtrPosition(vb,geom,tri.z)-a;
    float3 p=cross(direction,f),s=(g.cameraNear.xyz-translation)-a,q=cross(s,e);
    float det=dot(e,p);
    if(!(abs(det)>1.e-6*length(e)*length(f))||((uint(attr.rolesVisibility.x)&8u)!=0&&det<=0))return false;
    float2 bary=float2(dot(s,p),dot(direction,q))/det;
    float t=dot(f,q)/det;
    float tolerance=max(1.e-4,t*1.91e-6);
    if(!all(isfinite(float3(bary,t)))||!(t>g.gi.z)||abs(t+witness.x)>tolerance||
       min(bary.x,bary.y)<=1.e-5||bary.x+bary.y>=.99999)return false;
    float3 n=RtrNormalize(cross(e,f));
    if(dot(n,direction)>0)n=-n;
    if(!(n[uint(abs(witness.w))-1]*sign(witness.w)>.99999))return false;
    float ior;uint alphaSource;
    MaterialConstants mat=RtrMaterial(geom,primitive,mapping,ior,alphaSource);
    if(alphaSource!=0||mat.domain!=MaterialDomain_Opaque||mat.transmissionFactor!=0||mat.opacity!=1||
       (mat.flags&(MaterialFlags_UseOpacityTexture|MaterialFlags_UseTransmissionTexture))!=0)return false;
    float3x4 inversePose=float3x4(1,0,0,-translation.x,0,1,0,-translation.y,0,0,1,-translation.z);
    receiver=RtrLoad(owner.x,0,primitive,bary,g.cameraNear.xyz,direction,t,inversePose);
    return (receiver.coverageTraits&RtrPointEdgeReceiver)!=0 && all(isfinite(receiver.position));
}
#endif

[numthreads(8,8,1)]
void main(uint2 pixel:SV_DispatchThreadID
#ifdef RTR_INTERNAL_GPU_TIMING
    ,uint2 group:SV_GroupID,uint lane:SV_GroupIndex
#endif
)
{
#ifdef RTR_REGIONAL_DIRECT
    // The regional PSO is bound only with the regional constants. Dense
    // variants do not load this lane or execute an origin-dependent branch.
    uint offset=asuint(g.skyOcclusion.w);
    pixel+=uint2(offset&0xffffu,offset>>16);
    // The original signal mask selects shared shading inputs. This separate
    // value suppresses only stores to planes outside the dependency set.
    uint writeMask=asuint(g.skyOcclusion.z);
    // Even a perfectly stationary world cannot promote current-only coverage
    // to reusable evidence. A refresh visits only those lanes not already
    // written by one of the disjoint local dispatches. No history blending.
    if((writeMask&0x80000000u)!=0){
        if(any(pixel>=g.grid.xy))return;
        if(RtrDirectEvidenceCode(u_Direct[pixel].a)!=RtrEvidenceCurrentOnly)return;
        [loop]for(uint i=0;i<((writeMask>>16)&15u);++i){
            uint2 packed=u_Work.Load2(48+i*8);
            uint2 lo=uint2(packed.x&65535u,packed.x>>16),hi=uint2(packed.y&65535u,packed.y>>16);
            if(all((pixel>>3)>=lo)&&all((pixel>>3)<hi))return;
        }
        writeMask&=65535u;
    }
#else
    const uint writeMask=g.grid.z;
#endif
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
#ifdef RTR_PHOTON_GRID_WIDTH
    rtrFollowPhoton=rtrFollowPhoton&&all(g.grid.xy==uint2(RTR_PHOTON_GRID_WIDTH,RTR_PHOTON_GRID_HEIGHT));
#endif
    rtrPhotonRow=cell.x+cell.y*RTR_PHOTON_WIDTH;
    rtrPhotonCursor=0;rtrPhotonOverflow=0;rtrPhotonSample=0;
    RtrPhoton(1,float3(pixel,1));
    RtrPhoton(130,float3(g.grid.xy,RTR_PHOTON_RESERVED_ROWS));
    RtrPhoton(131,float3(g.grid.z,g.style.moonAndMode.w,g.farJitter.x));
    RtrPhoton(132,float3(g.farJitter.yz,0));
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
    RTR_TIME_BEGIN(trace,rtrTimingLane)
#ifdef RTR_VISIBLE_SURFACE_INPUT
    float4 witness=t_VisibleSurface.Load(int3(pixel,0));
    bool valid=false;
    [branch] if(witness.x<0)valid=RtrRasterReceiver(witness,direction,receiver);
    // Diagnostic-only counts on the actual producer. Count before tracing:
    // valid means no primary query; an ordinary hit after fallback does not.
    [branch] if(t_RasterOwners[0].y!=0){
        uint skipped=WaveActiveCountBits(valid),rejected=WaveActiveCountBits(!valid&&witness.x<0);
        uint queried=WaveActiveCountBits(!valid);
        if(WaveIsFirstLane()){
            uint unused;
            u_Work.InterlockedAdd(0,skipped,unused);
            u_Work.InterlockedAdd(4,queried,unused);
            u_Work.InterlockedAdd(8,rejected,unused);
        }
    }
    [branch] if(!valid)valid=RtrTrace(g.cameraNear.xyz,direction,1e20,1,receiver,false,witness.x>0?witness:float4(0,0,0,0));
#else
    bool valid=RtrTrace(g.cameraNear.xyz,direction,1e20,1,receiver);
#endif
    RTR_TIME_END(trace,LightingTrace)
    RtrPhoton(2,direction);
    RtrPhoton(3,float3(receiver.instance,receiver.geometry,receiver.primitive));
    RtrPhoton(4,receiver.position-g.cameraNear.xyz);
    RtrPhoton(5,receiver.normal);
    RtrPhoton(133,receiver.geometricNormal);
    RtrPhoton(134,float3(receiver.uv,receiver.distance));
    RtrPhoton(135,float3(receiver.barycentrics,receiver.coverageTraits));
#ifdef RTR_SPARSE_VISIBILITY
    RtrBeginVisibility(pixel,receiver);
#endif
#ifndef RTR_RECEIVER_SIGNALS_ONLY
    if((writeMask&1)!=0){
        float3 gain=1;
        if(valid){RTR_TIME_BEGIN(coverage,rtrTimingLane) RtrPrepareCoverage(receiver,pixel); RTR_TIME_END(coverage,LightingCoverage) RTR_TIME_BEGIN(gainTime,rtrTimingLane) gain=RtrDirectGain(receiver); RTR_TIME_END(gainTime,LightingGain)}
        RTR_TIME_BEGIN(directOut,rtrTimingLane)
#ifdef RTR_APERTURE_FIELD
        u_ReceiverLighting[pixel]=rtrReceiverLighting;
#endif
        gain=float3(isfinite(gain.x)?clamp(gain.x,0,65504):1,isfinite(gain.y)?clamp(gain.y,0,65504):1,isfinite(gain.z)?clamp(gain.z,0,65504):1);
        RtrPhotonEnd(gain);
#ifdef RTR_PHOTON_X
        // Reserve the photon event rectangle only in the isolated trace binary.
        if(pixel.y>=RTR_PHOTON_RESERVED_ROWS)
#endif
        {
            float4 direct=float4(gain,RtrDirectAlpha(valid,receiver.opacity));
            u_Direct[pixel]=direct;
        }
        RTR_TIME_END(directOut,LightingDirectOutput)
    }
    RTR_TIME_BEGIN(specularOut,rtrTimingLane)
#ifdef RTR_REGIONAL_DIRECT
    if((writeMask&16)!=0)
#endif
        RtrStoreDirectionalSpecular(pixel,valid,receiver.opacity);
    RTR_TIME_END(specularOut,LightingDirectionalSpecularOutput)
    RTR_TIME_BEGIN(evidenceOut,rtrTimingLane)
#ifdef RTR_REGIONAL_DIRECT
    RtrStoreSunEvidence(pixel,valid,receiver,writeMask);
#else
    RtrStoreSunEvidence(pixel,valid,receiver);
#endif
    RTR_TIME_END(evidenceOut,LightingSunEvidence)
#ifdef RTR_SPARSE_VISIBILITY
    RtrPublishVisibility(pixel,receiver);
#endif
#endif
    RTR_TIME_BEGIN(other,rtrTimingLane)
    if((writeMask&2)!=0)u_Indirect[pixel]=float4(0,0,0,valid?receiver.opacity:0);
    if((writeMask&4)!=0)u_Geometry[pixel]=valid?float4(receiver.normal,receiver.distance):0;
    if((writeMask&8)!=0)u_Identity[pixel]=valid?uint4(receiver.instance,receiver.geometry,receiver.primitive,1):uint4(0xffffffff,0xffffffff,0xffffffff,0);
    RTR_TIME_END(other,LightingOtherOutputs) RTR_TIME_END(frame,LightingTotal)
}
