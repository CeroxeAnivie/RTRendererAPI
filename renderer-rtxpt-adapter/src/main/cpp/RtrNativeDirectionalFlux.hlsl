#define RTR_NATIVE_LIGHTING_LIBRARY
#define RTR_WORK_STATISTICS 0
#include "RtrNativeLighting.hlsl"
#include "RtrNativeTransmittedLight.hlsli"
#include "RtrFiniteOpticalEmission.hlsli"
#include "RtrOpticalFluxBins.hlsli"
#ifdef RTR_WORLD_FLUX
#include "RtrWorldShadingShared.hlsli"

// Native raster already answered the primary visibility question. Only an
// invalid opaque record requests the original full receiver query.
bool RtrWorldFluxPixel(uint2 pixel,float3 direction,out RtrReceiver receiver){
    RtrWorldLayer layer=RtrWorldOpaqueLayer(pixel);
    if(RtrWorldLoad(layer,direction,receiver))return true;
    if(layer.ids.x==RtrWorldNull)return false;
    if(!RtrTrace(g.cameraNear.xyz,direction,1e20,RtrReceiverRole,receiver))return false;
    return all(uint3(receiver.instance,receiver.geometry,receiver.primitive)==layer.ids.xyz);
}
bool RtrWorldFluxReceiver(float2 gridPosition,float3 direction,out RtrReceiver receiver){
    uint2 pixel=min(uint2(gridPosition*world.view.xy/g.grid.xy),world.view.xy-1);
    return RtrWorldFluxPixel(pixel,direction,receiver);
}
#endif

struct RtrDirectionalFluxJob {
    float4 originReach,stepXArea,stepY,direction;
    float4 fluxPerArea;
    uint4 extentSeed;
    int4 lattice;
};
struct RtrMediumProjection {
    float4 u,v,scale;
    uint4 bits[32];
};
struct RtrDirectionalFluxParameters {
    row_major float4x4 worldToClip;
    float4 scale,inverseScale;
    RtrDirectionalFluxJob jobs[32]; // two sources, at most 16 emission tiles each
    uint4 finite;
    uint4 grid; // finest bin extent, resolve phase, column packing
#ifdef RTR_WORLD_FLUX
    RtrMediumProjection coverage[5];
    uint4 fine[1024]; // two 256x256 projections, same domain and dilation
#endif
};
struct RtrOpticalTriangleEmitter {
    float4 originReach,edgeU,edgeV,normal,fluxPerSample;
    uint4 volumeSlots;
};
ConstantBuffer<RtrDirectionalFluxParameters> f : register(b1);
#ifdef RTR_AUDIT_FLUX
// v3 extension: 2 x 256 counters, 32 job records, 5 masks and 256 ray records.
static const uint fluxAuditBase=208896+2048*1280;
static uint fluxWitness=0;
void FluxEvent(uint key){
    uint64_t old;u_Work.InterlockedAdd64(fluxAuditBase+(f.finite.x?2048:0)+8*key,uint64_t(1),old);
}
void FluxSample(uint field,uint4 value){if(fluxWitness)u_Work.Store4(fluxWitness+16*field,value);}
void FluxLaunch(uint source,uint2 cell,RayDesc ray){
    RtrDirectionalFluxJob j=f.jobs[source];
    if(all(cell==0)){
        uint a=fluxAuditBase+4096+source*128;
        u_Work.Store4(a,uint4(world.view.zw,source,0x334a4f42));u_Work.Store4(a+16,j.extentSeed);
        u_Work.Store4(a+32,asuint(j.originReach));u_Work.Store4(a+48,asuint(j.stepXArea));
        u_Work.Store4(a+64,asuint(j.stepY));u_Work.Store4(a+80,asuint(j.direction));
        u_Work.Store4(a+96,asuint(j.fluxPerArea));u_Work.Store4(a+112,asuint(j.lattice));
    }
    uint tid=cell.x+cell.y*j.extentSeed.x;
    uint size=j.extentSeed.x*j.extentSeed.y;
    if(!source) [loop]for(uint part=tid;part<165;part+=size){
        uint k=part/33,i=part%33,base=fluxAuditBase+8192+560*k;
        if(!i){u_Work.Store4(base,asuint(f.coverage[k].u));u_Work.Store4(base+16,asuint(f.coverage[k].v));u_Work.Store4(base+32,asuint(f.coverage[k].scale));}
        else u_Work.Store4(base+48+16*(i-1),f.coverage[k].bits[i-1]);
    }
    uint index=(tid+world.view.z*2654435761u%size)%size;
    if(index<8){
        fluxWitness=fluxAuditBase+16384+128*(source*8+index);
        FluxSample(0,uint4(cell,source,0x33524159));FluxSample(1,asuint(float4(ray.Origin,ray.TMin)));
        FluxSample(2,asuint(float4(ray.Direction,ray.TMax)));
    }
    FluxEvent(64+source);FluxEvent(48+uint(source>=(f.finite.w>>1)));
}
#else
#define FluxEvent(key)
#define FluxSample(field,value)
#endif
#ifdef RTR_WORLD_FLUX
float3 RtrFluxCameraRay(float2 pixel);
// Always keep uncertain paths. A straight ray must intersect a medium
// before it can contribute. Bent paths are tested only at their *origin*.
bool RtrMayReachMedium(uint index,float3 p){
    float4 scale=f.coverage[index].scale;
    if(scale.z!=1||!all(isfinite(p))||max(abs(p.x),max(abs(p.y),abs(p.z)))*4e-6>scale.w)return true;
    float4 u=f.coverage[index].u,v=f.coverage[index].v;
    float2 cell=(float2(dot(p,u.xyz),dot(p,v.xyz))-float2(u.w,v.w))*scale.xy;
    if(!all(isfinite(cell)))return true;
    if(any(cell<0)||any(cell>=64))return false;
    uint2 xy=uint2(cell);
    uint word=xy.y*2+(xy.x>>5);
    if((f.coverage[index].bits[word>>2][word&3]&(1u<<(xy.x&31)))==0)return false;
    if(index>=2)return true;
    uint2 sub=uint2(cell*4);
    uint fineWord=min(index,1u)*2048+sub.y*8+(sub.x>>5);
    return (f.fine[fineWord>>2][fineWord&3]&(1u<<(sub.x&31)))!=0;
}

// Use the same triangle, interpolation and facing as RtrLoad. This gate
// must not infer an RT hit from the host's reversed depth or a previous view.
bool RtrFluxPaths(float2 center,out uint paths){
    paths=7;
    uint2 pixel=min(uint2(center*world.view.xy/g.grid.xy),world.view.xy-1);
    uint4 id=t_WorldIds[pixel];if(id.x==RtrWorldNull)return false;
    float2 bary=t_WorldBary[pixel];float3x4 inverse;
    if(!all(isfinite(bary))||any(bary<-.0001)||bary.x+bary.y>1.0001||id.w>asuint(1.f)||!RtrWorldInverse(id.x,inverse))return true;
    InstanceData inst=t_Instances[id.x];GeometryData geom=t_Geometry[inst.firstGeometryIndex+id.y];
    ByteAddressBuffer indices=t_Buffers[NonUniformResourceIndex(geom.indexBufferIndex)];
    ByteAddressBuffer vertices=t_Buffers[NonUniformResourceIndex(geom.vertexBufferIndex)];
    uint3 tri=indices.Load3(geom.indexOffset+id.z*12);
    float3 a=RtrPosition(vertices,geom,tri.x),b=RtrPosition(vertices,geom,tri.y),c=RtrPosition(vertices,geom,tri.z);
    precise float3 localHit=a+(bary.x*(b-a)+bary.y*(c-a));
    float3 p=mul(inst.transform,float4(localHit,1)),delta=p-g.cameraNear.xyz;
    if(!isfinite(length(delta))||!(dot(delta,RtrFluxCameraRay(center))>0))return true;
    float3 normal=RtrNormalize(cross(mul((float3x3)inst.transform,b-a),mul((float3x3)inst.transform,c-a)));
    if(!all(isfinite(normal))||dot(normal,normal)<.99)return true;
    float facing=dot(normal,RtrNormalize(delta));if(abs(facing)<1.e-5)return true;
    if(facing>0)normal=-normal;
    uint split=f.finite.w>>1;
    bool first=split>0&&dot(f.jobs[0].direction.xyz,normal)<1e-6;
    bool second=split<f.finite.z&&dot(f.jobs[min(split,31u)].direction.xyz,normal)<1e-6;
    if(!first&&!second){paths=0;return false;}
    paths=0;
    if(first&&RtrMayReachMedium(0,p))paths|=1;
    if(second&&RtrMayReachMedium(1,p))paths|=2;
    // The reverse planar query starts along the actual receiver normal.
    // Oblique normals cannot be rejected by any axis projection.
    uint axis=all(normal.yz==0)?2:all(normal.xz==0)?3:all(normal.xy==0)?4:5;
    if(axis==5||RtrMayReachMedium(min(axis,4u),p))paths|=4;
    return paths!=0;
}
#endif
bool RtrMaterialIndependentDiffuse(){return (f.finite.w&1u)!=0;}
RWTexture2DArray<uint> u_Flux : register(u16);
RWTexture2DArray<uint> u_FluxGuide : register(u18);
RWTexture2DArray<uint> u_ExactFlux : register(u17);
StructuredBuffer<RtrOpticalTriangleEmitter> t_TriangleEmitters : register(t16);

// Only the isolated DXIL records work. The first 12 bytes belong to the
// raster owner proof; never touch regional rectangles starting at byte 48.
#ifdef RTR_AUDIT_FLUX
void RtrFluxWork(uint index){
    uint lanes=WaveActiveCountBits(true);
    if(WaveIsFirstLane()){uint64_t old;u_Work.InterlockedAdd64(4096+8*((f.finite.x==0?400:424)+index),uint64_t(lanes),old);}
}
#elif defined(RTR_FLUX_WORK)
void RtrFluxWork(uint index){
    if(index<9u && f.finite.x==0 && (f.finite.y&1u)!=0){
        uint lanes=WaveActiveCountBits(true);
        if(WaveIsFirstLane()){uint unused;u_Work.InterlockedAdd(12u+4u*index,lanes,unused);}
    }
}
#else
#define RtrFluxWork(index)
#endif

float3 RtrFluxCameraRay(float2 pixel)
{
    float2 ndc=pixel/float2(g.grid.xy)*float2(2,-2)+float2(-1,1)+g.farJitter.yz;
    float4 nearView=mul(g.inverseClip,float4(ndc,g.cameraNear.w,1));
    float4 farView=mul(g.inverseClip,float4(ndc,g.farJitter.x,1));
    return RtrNormalize(mul((float3x3)g.cameraToWorld,farView.xyz/farView.w-nearView.xyz/nearView.w));
}

bool RtrFluxProject(float3 world,bool finite,out float2 pixel)
{
    float4 clip=mul(f.worldToClip,float4(world,1));
    float2 grid=((clip.xy/clip.w-g.farJitter.yz)*float2(.5,-.5)+.5)*float2(f.grid.xy);
    pixel=0;
    if(!(clip.w>0)||!all(isfinite(grid)))return false;
    if(finite&&(!all(grid>=0)||!all(grid<float2(f.grid.xy))))return false;
    pixel=grid;return true;
}

float RtrFluxWorldPixelArea(float2 pixel,float2 pixelSpan,float3 relativePosition,float3 normal)
{
    float3 corner[4];
    const float d=dot(normal,relativePosition);
    [unroll]for(uint i=0;i<4;++i){
        const float3 direction=RtrFluxCameraRay(pixel+float2(i&1u,i>>1u)*pixelSpan);
        const float t=d/dot(normal,direction);
        if(!(t>0&&isfinite(t)))return 0;
        corner[i]=direction*t;
    }
    return .5f*(length(cross(corner[1]-corner[0],corner[2]-corner[0]))+
        length(cross(corner[1]-corner[3],corner[2]-corner[3])));
}

// Three RGB flux slices followed by the receiver-plane guide. The guide is
// built once per bin instead of tracing a visibility ray per splat tap.
static const uint RtrFluxGuideArea=0, RtrFluxGuidePlane=1, RtrFluxGuideNormal=2, RtrFluxGuideInstance=5;
static const uint RtrFluxExactPresent=3;

uint2 RtrFluxExactBin(uint2 pixel)
{
    return pixel*f.grid.xy/g.grid.xy;
}

float RtrFluxPlaneTolerance(float3 relativePosition)
{
    return max(g.gi.z,max(abs(relativePosition.x),max(abs(relativePosition.y),abs(relativePosition.z)))*1.9073486e-6f);
}

bool RtrSamePlanarNormal(float3 a,float3 b)
{
    const float3 delta=a-b;
    return dot(delta,delta)<1e-10f;
}

bool RtrFluxAdvanceLevel(inout uint2 extent,inout uint2 offset)
{
    if(all(extent==1))return false;
    offset+=f.grid.w!=0?uint2(extent.x,0):uint2(0,extent.y);
    extent=1+(extent-1)/4;
    return true;
}

void RtrPrepareFluxReceiver(uint2 bin)
{
    uint2 extent=f.grid.xy,offset=0;
    if(any(bin>=extent)){
        if(f.finite.x!=0)return;
        [loop]while(RtrFluxAdvanceLevel(extent,offset)){
            if(any(bin<offset))return;
            if(all(bin-offset<extent))break;
        }
        if(any(bin-offset>=extent))return;
    }
    const uint2 local=bin-offset;
    float inverseArea=0;
    const float2 pixelSpan=float2(g.grid.xy)/float2(extent);
    RayDesc camera;
    camera.Origin=g.cameraNear.xyz;camera.Direction=RtrFluxCameraRay((float2(local)+.5f)*pixelSpan);
    camera.TMin=g.gi.z;camera.TMax=1e20;
#ifdef RTR_WORLD_FLUX
    RtrReceiver hit;
    if(RtrWorldFluxReceiver((float2(local)+.5f)*pixelSpan,camera.Direction,hit)){
        float3 normal=hit.geometricNormal;
        const float3 relativePosition=hit.position-camera.Origin;
#else
    RtrOpticalHit hit;
    if(RtrFindOpticalHit(camera,RtrReceiverRole,hit)){
        float3 normal=RtrOpticalOutward(hit.instance,hit.geometry,hit.primitive);
        const float3 relativePosition=hit.distance*camera.Direction;
#endif
        if(dot(normal,camera.Direction)>0)normal=-normal;
        const float area=RtrFluxWorldPixelArea(float2(local)*pixelSpan,pixelSpan,relativePosition,normal);
        if(area>0&&isfinite(area)){
            inverseArea=rcp(area);
            u_FluxGuide[uint3(bin,RtrFluxGuidePlane)]=asuint(dot(normal,relativePosition));
            u_FluxGuide[uint3(bin,RtrFluxGuideInstance)]=hit.instance;
            [unroll]for(uint i=0;i<3;++i)
                u_FluxGuide[uint3(bin,RtrFluxGuideNormal+i)]=asuint(normal[i]);
        }
    }
    u_FluxGuide[uint3(bin,RtrFluxGuideArea)]=asuint(inverseArea);
}

float RtrMatchFluxGuide(uint2 bin,uint instance,float3 relativePosition,float3 normal,float tolerance)
{
    float inverseArea=asfloat(u_FluxGuide[uint3(bin,RtrFluxGuideArea)]);
    if(!(inverseArea>0&&isfinite(inverseArea)))return 0;
    const bool directional=f.finite.x==0;
    const bool sameInstance=!directional&&instance==u_FluxGuide[uint3(bin,RtrFluxGuideInstance)];
    float3 binNormal;
    [unroll]for(uint i=0;i<3;++i)
        binNormal[i]=asfloat(u_FluxGuide[uint3(bin,RtrFluxGuideNormal+i)]);
    const float plane=asfloat(u_FluxGuide[uint3(bin,RtrFluxGuidePlane)]);
    return RtrFluxMatchesReceiver(directional,sameInstance,dot(normal,binNormal),
        dot(binNormal,relativePosition)-plane,tolerance)?inverseArea:0;
}

bool RtrDepositFluxFootprint(float2 pixel,uint2 extent,uint2 offset,float halfWidth,
    uint instance,float3 relativePosition,float3 normal,float tolerance,float3 power)
{
    const int2 begin=int2(clamp(floor(pixel-halfWidth),0,float2(extent)));
    const int2 end=int2(clamp(ceil(pixel+halfWidth),0,float2(extent)));
    const float inverseWidth=rcp(2.f*halfWidth);
    bool hasGuide=false;
    [loop]for(int y=begin.y;y<end.y;++y){
        const float wy=RtrFluxPixelWeight(y,pixel.y,halfWidth)*inverseWidth;
        [loop]for(int x=begin.x;x<end.x;++x){
            const float weight=wy*RtrFluxPixelWeight(x,pixel.x,halfWidth)*inverseWidth;
            const uint2 tap=uint2(x,y)+offset;
            if(weight>0&&RtrMatchFluxGuide(tap,instance,relativePosition,normal,tolerance)>0){
                RtrFluxWork(2);
#ifdef RTR_AUDIT_FLUX
                if(WaveActiveAllEqual(tap.x)&&WaveActiveAllEqual(tap.y)&&!WaveIsFirstLane())RtrFluxWork(3);
#endif
#ifdef RTR_FLUX_WORK
                if(f.finite.x==0 && (f.finite.y&1u)!=0 && WaveActiveAllEqual(tap.x)&&WaveActiveAllEqual(tap.y)){
                    uint followers=WaveActiveCountBits(true)-1u;
                    if(WaveIsFirstLane()&&followers!=0u){uint unused;u_Work.InterlockedAdd(24u,followers,unused);}
                }
#endif
                RtrOpticalFluxDeposit(u_Flux,tap,weight*power,f.scale.xyz,f.finite.x==0);
                hasGuide=true;
            }
        }
    }
    return hasGuide;
}

// A coarse guide can miss a narrow receiver even when a real output pixel
// sees it. Recover only the samples with no valid guide. Verify the receiver
// at the output pixel before storing flux so it cannot cross an occluder.
void RtrDepositExactFlux(float2 pixel,float halfWidth,uint instance,float3 position,float3 normal,float3 power)
{
    const int2 begin=int2(clamp(floor(pixel-halfWidth),0,float2(g.grid.xy)));
    const int2 end=int2(clamp(ceil(pixel+halfWidth),0,float2(g.grid.xy)));
    const float inverseWidth=rcp(2.f*halfWidth);
    const float plane=dot(normal,position);
    RayDesc camera;
    camera.Origin=g.cameraNear.xyz;camera.TMin=g.gi.z;
    [loop]for(int y=begin.y;y<end.y;++y){
        const float wy=RtrFluxPixelWeight(y,pixel.y,halfWidth)*inverseWidth;
        [loop]for(int x=begin.x;x<end.x;++x){
            const float weight=wy*RtrFluxPixelWeight(x,pixel.x,halfWidth)*inverseWidth;
            if(weight<=0)continue;
            const uint2 tap=uint2(x,y);
            camera.Direction=RtrFluxCameraRay(float2(tap)+.5f);
            const float distance=plane/dot(normal,camera.Direction);
            if(!(distance>camera.TMin&&isfinite(distance)))continue;
            const float tolerance=RtrFluxPlaneTolerance(distance*camera.Direction);
            camera.TMax=distance+tolerance;
            RtrFluxWork(4);
#ifdef RTR_WORLD_FLUX
            RtrReceiver visible;
            if(!RtrWorldFluxReceiver(float2(tap)+.5f,camera.Direction,visible)||visible.instance!=instance||
                abs(visible.distance-distance)>tolerance)continue;
            float3 visibleNormal=visible.geometricNormal;
#else
            RtrOpticalHit visible;
            if(!RtrFindOpticalHit(camera,RtrReceiverRole,visible)||visible.instance!=instance||
                abs(visible.distance-distance)>tolerance)continue;
            float3 visibleNormal=RtrOpticalOutward(visible.instance,visible.geometry,visible.primitive);
#endif
            if(dot(visibleNormal,camera.Direction)>0)visibleNormal=-visibleNormal;
            if(!RtrFluxMatchesPlane(dot(normal,visibleNormal),0,tolerance))continue;
            RtrFluxWork(5);
            RtrOpticalFluxDeposit(u_ExactFlux,tap,weight*power,f.scale.xyz,f.finite.x==0);
            InterlockedOr(u_Flux[uint3(RtrFluxExactBin(tap),RtrFluxExactPresent)],1u);
        }
    }
}

void RtrDepositOpticalFlux(RayDesc ray,float3 flux,float projectedArea,RtrDielectricStack stack,bool finite)
{
    RtrOpticalHit receiver;
    float3 hitPosition,travel,power,planarEntry;bool straight;
    // Cover blockers along the bent path for both source types. The reverse
    // directional shadow query only covers the segment before launch.
    const uint terminalRoles=RtrReceiverRole|RtrOpticalBlockerRole;
    // Directional straight paths are evaluated at the receiver. Diffuse
    // output mode only selects whether to apply albedo after resolving flux.
    const bool separateStraight=!finite;
#ifdef RTR_AUDIT_FLUX
    bool arrived=RtrTraceTransmittedLight(ray,stack,terminalRoles,receiver,hitPosition,travel,power,straight,planarEntry,separateStraight,false);
    FluxEvent(fluxTraceReason);if(fluxCrossings)FluxEvent(10);if(fluxReflections)FluxEvent(11);
    FluxSample(3,fluxFirst);FluxSample(4,uint4(fluxTraceReason,fluxCrossings,fluxReflections,straight));
    if(arrived){FluxSample(5,uint4(receiver.instance,receiver.geometry,receiver.primitive,receiver.surface));
        FluxSample(6,asuint(float4(hitPosition,projectedArea)));FluxSample(7,asuint(float4(power,1)));}
    if(!arrived)return;
#else
    if(!RtrTraceTransmittedLight(ray,stack,terminalRoles,receiver,hitPosition,travel,power,straight,planarEntry,separateStraight,false))return;
#endif
    if(separateStraight&&straight)return;
    FluxEvent(12);
    float2 pixel;
    if(!RtrFluxProject(hitPosition,finite,pixel))return;
    FluxEvent(13);
    RtrFluxWork(1);
    const float3 relativePosition=hitPosition-g.cameraNear.xyz;
    float3 normal=RtrOpticalOutward(receiver.instance,receiver.geometry,receiver.primitive);
    if(dot(normal,relativePosition)>0)normal=-normal;
    if(!finite&&RtrSamePlanarNormal(normal,planarEntry))return;
    FluxEvent(14);
    const float incidence=-dot(normal,travel);
    if(!(incidence>0))return;
    FluxEvent(15);
    const float tolerance=RtrFluxPlaneTolerance(relativePosition);
    [branch]if(finite){
        const float3 samplePower=flux*power;
        if(!RtrDepositFluxFootprint(pixel,f.grid.xy,0,.5f,receiver.instance,relativePosition,normal,tolerance,samplePower))
            RtrDepositExactFlux(pixel*float2(g.grid.xy)/float2(f.grid.xy),.5f,receiver.instance,relativePosition,normal,samplePower);
        return;
    }

    // Select the level that fits the directional reconstruction footprint.
    // Evaluate area on the terminal plane, then scale by the level's pixel span.
    uint2 extent=f.grid.xy,offset=0;
    const float2 pixelSpan=float2(g.grid.xy)/float2(extent);
    const float projectedReceiverArea=incidence*RtrFluxWorldPixelArea(
        (pixel-.5f)*pixelSpan,pixelSpan,relativePosition,normal);
    const float finestArea=float(f.grid.x)*float(f.grid.y);
    float halfWidth=RtrDirectionalFootprintHalfWidth(projectedArea,projectedReceiverArea);
    if(!(halfWidth>0.f&&isfinite(halfWidth)))return;
    const float exactHalfWidth=halfWidth*sqrt(pixelSpan.x*pixelSpan.y);
    // The bound limits taps, not energy. The final 1x1 level can represent a
    // still wider beam by depositing only the fraction within the viewport.
    static const float MaxHalfWidth=1.5f;
    [loop]while(halfWidth>MaxHalfWidth&&RtrFluxAdvanceLevel(extent,offset))
        halfWidth=RtrDirectionalFootprintHalfWidth(projectedArea,projectedReceiverArea*(finestArea/(float(extent.x)*float(extent.y))));
    const float2 center=pixel*(float2(extent)/float2(f.grid.xy));

    // Blend at the level boundary so tiny view changes do not switch the
    // entire sample's power from a fine footprint to its coarse neighbor.
    uint2 nextExtent=extent,nextOffset=offset;
    const float coarseWeight=halfWidth>1.25f&&RtrFluxAdvanceLevel(nextExtent,nextOffset)
        ?saturate((halfWidth-1.25f)/(MaxHalfWidth-1.25f)):0.f;
    const float2 coarseCenter=pixel*(float2(nextExtent)/float2(f.grid.xy));
    const float coarseHalfWidth=coarseWeight>0?RtrDirectionalFootprintHalfWidth(projectedArea,
        projectedReceiverArea*(finestArea/(float(nextExtent.x)*float(nextExtent.y)))):0.f;
    if((coarseWeight==1||any(center+halfWidth<=0)||any(center-halfWidth>=float2(extent)))&&
        (coarseWeight==0||any(coarseCenter+coarseHalfWidth<=0)||any(coarseCenter-coarseHalfWidth>=float2(nextExtent))))return;

    // The emission plane is just upstream of the medium bounds, not at the
    // boundary of the scene. Account for blockers on its light-facing side.
    RayDesc upstream=ray;upstream.Direction=-ray.Direction;
    FluxEvent(16);
    power*=RtrShadowRay(upstream);
    if(!any(power>0))return;
    FluxEvent(17);
    const float3 samplePower=flux*(projectedArea*power);
    bool hasGuide=false;
    if(coarseWeight<1)hasGuide=RtrDepositFluxFootprint(center,extent,offset,halfWidth,receiver.instance,relativePosition,
        normal,tolerance,samplePower*(1-coarseWeight));
    if(coarseWeight>0){
        bool hasCoarseGuide=RtrDepositFluxFootprint(coarseCenter,nextExtent,nextOffset,coarseHalfWidth,receiver.instance,
            relativePosition,normal,tolerance,samplePower*coarseWeight);
        hasGuide=hasGuide||hasCoarseGuide;
    }
    // The full-resolution fallback handles a missed receiver with bounded visibility work.
    if(hasGuide){FluxEvent(18);}
    if(!hasGuide){
        // Restrict visibility work to the central patch. Keep the original beam's
        // flux density when clipping its support to this smaller receiver footprint.
        const float halfWidthChecked=clamp(exactHalfWidth,.5f,MaxHalfWidth);
        const float spanFraction=min(1.f,halfWidthChecked/exactHalfWidth);
        RtrDepositExactFlux(pixel*pixelSpan,halfWidthChecked,receiver.instance,relativePosition,normal,
            samplePower*(spanFraction*spanFraction));
    }
}

void RtrDepositDirectionalFlux(uint group,uint2 lane)
{
    uint source=0,upper=f.finite.z-1;
    [loop]while(source<upper){
        uint middle=(source+upper)/2;
        if(group<f.jobs[middle].extentSeed.w)upper=middle;
        else source=middle+1;
    }
    const uint4 extentSeed=f.jobs[source].extentSeed;
    const uint localGroup=source>0?group-f.jobs[source-1].extentSeed.w:group;
    const uint groupsX=(extentSeed.x+7)/8;
    const uint2 cell=uint2(localGroup%groupsX,localGroup/groupsX)*8+lane;
    if(any(cell>=extentSeed.xy))return;
    RtrFluxWork(0);
    const float4 originReach=f.jobs[source].originReach,stepXArea=f.jobs[source].stepXArea;
    const int2 latticeCell=f.jobs[source].lattice.xy+int2(cell);
    RayDesc ray=RtrEmitDirectionalLatticeFlux(originReach.xyz,stepXArea.xyz,f.jobs[source].stepY.xyz,
        f.jobs[source].direction.xyz,latticeCell,extentSeed.z,g.gi.z,originReach.w);
#ifdef RTR_WORLD_FLUX
#ifdef RTR_AUDIT_FLUX
    FluxLaunch(source,cell,ray);
#endif
    if(!RtrMayReachMedium(uint(source>=(f.finite.w>>1)),ray.Origin)){
#ifdef RTR_AUDIT_FLUX
        RtrFluxWork(18);
        FluxEvent(96+source);FluxSample(4,uint4(10,0,0,0));
#endif
        return;
    }
#endif
    RtrDepositOpticalFlux(ray,f.jobs[source].fluxPerArea.xyz,stepXArea.w,RtrDielectricEmptyStack(),false);
#ifdef RTR_AUDIT_FLUX
    if(fluxCrossings)FluxEvent(128+source);
    if(!fluxTraceReason)FluxEvent(160+source);
#endif
}

float2 RtrFluxSamplePair(uint seed)
{
    const uint bits=RtrOpticalEmissionHash(seed);
    return (float2(bits&0xffffu,bits>>16u)+.5f)*(1.f/65536.f);
}

void RtrDepositTriangleFlux(uint2 cell)
{
#ifdef RTR_AUDIT_FLUX
    RtrFluxWork(0);
#endif
    const uint lane=cell.x+f.finite.y*cell.y;
    const RtrOpticalTriangleEmitter emitter=t_TriangleEmitters[lane%f.finite.x];
    if(emitter.originReach.w<=g.gi.z||!any(emitter.fluxPerSample.xyz>0))return;
    RtrDielectricStack stack=RtrDielectricEmptyStack();
    [unroll]for(uint i=0;i<RTR_DIELECTRIC_CAPACITY;++i){
        const uint instance=emitter.volumeSlots[i];
        if(instance==0xffffffffu)continue;
        const uint surface=RtrOpticalVolumeSurface(instance);
        if(surface==0||t_SurfaceMaterials[surface-1].mediumPriorityPlusOne==0||
            !RtrOpticalApply(stack,uint2(surface,instance),true))return;
    }
    const RtrFiniteOpticalEmissionSample sample=RtrSampleFiniteTriangleEmission(emitter.originReach.xyz,
        emitter.edgeU.xyz,emitter.edgeV.xyz,emitter.normal.xyz,emitter.fluxPerSample.xyz,
        RtrFluxSamplePair(2u*lane),RtrFluxSamplePair(2u*lane+1u),g.gi.z,emitter.originReach.w);
    RtrDepositOpticalFlux(sample.ray,sample.flux,1,stack,true);
}

struct RtrFluxBilinearTaps {
    uint2 bins[4];
    uint3 values[4];
    float2 fraction;
    uint nonzero;
};

RtrFluxBilinearTaps RtrLoadFluxTaps(float2 uv,uint2 extent,uint2 offset)
{
    const float2 sample=uv*float2(extent)-.5f;
    const int2 base=int2(floor(sample));
    RtrFluxBilinearTaps taps;
    taps.fraction=frac(sample);
    taps.nonzero=0;
    [unroll]for(uint i=0;i<4;++i){
        taps.bins[i]=uint2(clamp(base+int2(i&1u,i>>1u),0,int2(extent)-1))+offset;
        taps.values[i]=RtrOpticalFluxLoad(u_Flux,taps.bins[i]);
        taps.nonzero|=taps.values[i].x|taps.values[i].y|taps.values[i].z;
    }
    return taps;
}

float3 RtrReconstructFlux(RtrFluxBilinearTaps taps,uint instance,float3 relativePosition,float3 normal,
    float tolerance,bool merged)
{
    float weightSum=0;
    float3 flux=0;
    [unroll]for(uint i=0;i<4;++i){
        const float weight=((i&1u)!=0?taps.fraction.x:1-taps.fraction.x)*(i>=2?taps.fraction.y:1-taps.fraction.y);
        const float inverseArea=RtrMatchFluxGuide(taps.bins[i],instance,relativePosition,normal,tolerance);
        if(inverseArea>0){
            // Zero-energy bins still carry a shadow signal. Only different
            // receiver planes (or finite-light receiver instances) are excluded.
            flux+=merged?asfloat(taps.values[i])*weight:float3(taps.values[i])*(weight*inverseArea);
            weightSum+=weight;
        }
    }
    if(weightSum<=0)return 0;
    return merged?flux/weightSum:flux*(f.inverseScale.xyz/weightSum);
}

void RtrMergeDirectionalLevels(uint2 bin)
{
    if(any(bin>=f.grid.xy))return;
    const float inverseArea=asfloat(u_FluxGuide[uint3(bin,RtrFluxGuideArea)]);
    float3 flux=0;
    if(inverseArea>0){
        const uint instance=u_FluxGuide[uint3(bin,RtrFluxGuideInstance)];
        float3 normal;
        [unroll]for(uint i=0;i<3;++i)
            normal[i]=asfloat(u_FluxGuide[uint3(bin,RtrFluxGuideNormal+i)]);
        const float2 uv=(float2(bin)+.5f)/float2(f.grid.xy);
        const float3 camera=RtrFluxCameraRay(uv*float2(g.grid.xy));
        const float plane=asfloat(u_FluxGuide[uint3(bin,RtrFluxGuidePlane)]);
        const float3 position=camera*(plane/dot(normal,camera));
        const float tolerance=RtrFluxPlaneTolerance(position);
        flux=float3(RtrOpticalFluxLoad(u_Flux,bin))*(f.inverseScale.xyz*inverseArea);
        uint2 extent=f.grid.xy,offset=0;
        [loop]while(RtrFluxAdvanceLevel(extent,offset)){
            const RtrFluxBilinearTaps taps=RtrLoadFluxTaps(uv,extent,offset);
            if(taps.nonzero!=0)flux+=RtrReconstructFlux(taps,instance,position,normal,tolerance,false);
        }
    }
    // One thread per finest bin. Coarser bins are read-only in this pass,
    // so the finest RGB slices can be repurposed without a second texture.
    [unroll]for(uint c=0;c<3;++c)u_Flux[uint3(bin,c)]=asuint(flux[c]);
}

float3 RtrStraightDirectionalSource(RtrReceiver receiver,uint first,uint end)
{
    if(first==end)return 0;
    // A source shares its axes, lattice spacing and incident light across all
    // tiles. The host partitions disjoint half-open rectangles after snapping.
    const RtrDirectionalFluxJob source=f.jobs[first];
    const float3 direction=source.direction.xyz;
    const float cosine=-dot(direction,receiver.geometricNormal);
    if(cosine<=0)return 0;
    const float2 cell=float2(dot(receiver.position,source.stepXArea.xyz),
        dot(receiver.position,source.stepY.xyz))/source.stepXArea.w;
    uint tile=first;
    [loop]for(;tile<end;++tile){
        const float2 lower=float2(f.jobs[tile].lattice.xy);
        if(all(cell>=lower)&&all(cell<lower+float2(f.jobs[tile].extentSeed.xy)))break;
    }
    if(tile==end)return 0;

    const float4 originReach=f.jobs[tile].originReach;
    const float along=dot(receiver.position-originReach.xyz,direction);
    if(along<=g.gi.z)return 0;
    const float tolerance=RtrFluxPlaneTolerance(receiver.position);
    RayDesc ray;ray.Origin=receiver.position-along*direction;ray.Direction=direction;
    ray.TMin=g.gi.z;ray.TMax=along+tolerance;
    RtrOpticalHit hit;float3 position,travel,power,planarEntry;bool straight;
    if(!RtrTraceTransmittedLight(ray,RtrDielectricEmptyStack(),RtrReceiverRole|RtrOpticalBlockerRole,
            hit,position,travel,power,straight,planarEntry,true,true)||hit.instance!=receiver.instance||hit.geometry!=receiver.geometry
            ||any(abs(position-receiver.position)>tolerance))return 0;
    ray.Direction=-direction;ray.TMax=originReach.w;
    return source.fluxPerArea.xyz*(power*cosine)*RtrShadowRay(ray);
}

// Discover the volume immediately above a receiver without displacing the
// physical path. Along the normal, the first interior boundary seeds the
// reverse traversal even when the volume is partitioned into several meshes.
bool RtrFindPlanarReceiverMedium(RtrReceiver receiver,out RtrDielectricStack stack)
{
    stack=RtrDielectricEmptyStack();
    RayDesc probe;
    probe.Origin=receiver.position;probe.Direction=receiver.geometricNormal;
    probe.TMin=RtrOpticalContinuationMin;probe.TMax=1e20f;
    RtrOpticalHit side;
    return RtrFindOpticalHit(probe,RtrMediumRole,side)&&side.surface!=0&&
        dot(probe.Direction,RtrOpticalOutward(side.instance,side.geometry,side.primitive))>0&&
        RtrOpticalApply(stack,uint2(side.surface,side.instance),true);
}

float3 RtrPlanarDirectionalSource(RtrReceiver receiver,RtrDielectricStack stack,uint first,uint end)
{
    if(first==end)return 0;
    const RtrDirectionalFluxJob source=f.jobs[first];
    const float3 normal=receiver.geometricNormal;
    const float cosine=-dot(source.direction.xyz,normal);
    const float3 tangent=source.direction.xyz+cosine*normal;
    const RtrDielectricMedium medium=RtrDielectricActiveMedium(stack);
    if(cosine<=0||medium.ior==1.f||dot(tangent,tangent)<=1e-12f)return 0;
    const RtrDielectricInterface scatter=RtrDielectricEvaluateInterface(source.direction.xyz,normal,1.f,medium.ior);
    if(scatter.totalInternalReflection)return 0;

    RayDesc ray;
    ray.Origin=receiver.position;ray.Direction=-RtrNormalize(scatter.transmittedDirection);
    ray.TMin=RtrOpticalContinuationMin;ray.TMax=1e20f;
    uint3 previous=uint3(RtrNoPreviousBoundary,0,0);
    float distance=0;
    static const uint TerminalRoles=RtrReceiverRole|RtrOpticalBlockerRole;
    [loop]for(uint crossing=0;crossing<24;++crossing){
        RtrOpticalHit side;
        // Test one-sided blockers as seen by the incoming light. Medium
        // crossings still use the actual direction of traversal.
        if(!RtrFindOpticalHit(ray,RtrMediumRole|TerminalRoles,side,previous,true)||side.surface==0)return 0;
        const float3 outward=RtrOpticalOutward(side.instance,side.geometry,side.primitive);
        side.entering=dot(outward,ray.Direction)<0;
        RtrOpticalEvent event;
        RtrOpticalHit contact;
        if(!RtrOpticalGather(ray,side,TerminalRoles,event,contact,true,true)||contact.distance>0||
            RtrUnpairedContinuation(side.surface,event))return 0;
        RtrDielectricStack crossed;
        if(!RtrOpticalCross(stack,event,crossed))return 0;
        distance+=side.distance;
        ray.Origin+=side.distance*ray.Direction;
        previous=uint3(side.instance,side.geometry,side.primitive);
        const RtrDielectricMedium next=RtrDielectricActiveMedium(crossed);
        if(next.ior==medium.ior&&all(next.absorption==medium.absorption)){
            stack=crossed;
            continue;
        }
        if(side.entering||next.ior!=1.f||any(next.absorption)||!RtrSamePlanarNormal(normal,outward))return 0;
        ray.Direction=-source.direction.xyz;
        RtrOpticalHit upstream;
        if(RtrFindOpticalHit(ray,RtrMediumRole,upstream,previous))return 0;
        const float3 power=RtrDielectricSegmentTransmittance(stack,distance)*(1.f-scatter.reflectance);
        return source.fluxPerArea.xyz*(power*cosine)*RtrShadowRay(ray);
    }
    return 0;
}

void RtrResolveDirectionalFlux(uint2 pixel)
{
#ifdef RTR_AUDIT_FLUX
    if(f.grid.z==1)RtrFluxWork(9);
    if(f.grid.z==2)RtrFluxWork(10);
#endif
    [branch]if(f.grid.z==1){RtrPrepareFluxReceiver(pixel);return;}
    [branch]if(f.grid.z==2){RtrMergeDirectionalLevels(pixel);return;}
    if(any(pixel>=g.grid.xy))return;
#ifdef RTR_FLUX_MISS
    // Only a same-frame, full primary traversal using the identical camera
    // ray and role can prove a miss. No guide/filtered, sparse or prior hits.
    [branch] if(f.finite.x==0 && (f.finite.y&2u)!=0){
        uint4 identity=u_Identity[pixel];
        if(all(identity==uint4(0xffffffffu,0xffffffffu,0xffffffffu,0u))){RtrFluxWork(6);return;}
    }
#endif
    const float2 center=float2(pixel)+.5f;
    RtrReceiver receiver;
    const RtrFluxBilinearTaps taps=RtrLoadFluxTaps(center/float2(g.grid.xy),f.grid.xy,0);
    uint3 exact=0;
    [branch]if(u_Flux[uint3(RtrFluxExactBin(pixel),RtrFluxExactPresent)]!=0)
        exact=RtrOpticalFluxLoad(u_ExactFlux,pixel);
    const bool separateAlbedo=RtrMaterialIndependentDiffuse();
    const bool analyticDirectional=f.finite.x==0;
#ifdef RTR_AUDIT_FLUX
    RtrFluxWork(11);
    if(taps.nonzero==0&&!any(exact))RtrFluxWork(12);
    if(any(exact))RtrFluxWork(13);
#endif
    if(!analyticDirectional&&taps.nonzero==0&&!any(exact))return;
    uint paths=7;
#ifdef RTR_WORLD_FLUX
    // Empty deposited bins alone cannot eliminate straight or planar light.
    // A nonempty bin also keeps off-screen refracted paths unconditionally.
    [branch]if(analyticDirectional&&taps.nonzero==0&&!any(exact)){
        if(!RtrFluxPaths(center,paths)){
#ifdef RTR_AUDIT_FLUX
            RtrFluxWork(19);
#endif
            return;
        }
    }
#endif
    RtrFluxWork(7);
    FluxEvent(20+paths);
#ifdef RTR_WORLD_FLUX
    // Guide rays have their own lattice. Final resolve, however, belongs to
    // exactly the same integer raster sample (including ties) as lighting.
    uint2 anchor=RtrWorldCenter(pixel);
    if(!RtrWorldFluxPixel(anchor,RtrFluxCameraRay(RtrWorldLightingPosition(anchor)),receiver))return;
#else
    if(!RtrTrace(g.cameraNear.xyz,RtrFluxCameraRay(center),1e20,RtrReceiverRole,receiver))return;
#endif
    if(analyticDirectional&&receiver.diffuseWeight<=0)return;
#ifdef RTR_AUDIT_FLUX
    RtrFluxWork(14);
#endif
    const float3 relativePosition=receiver.position-g.cameraNear.xyz;
    // Reconstruct irradiance on the visible receiver plane, then apply the
    // output pixel's own material when the requested signal includes albedo.
    float3 flux=0;
    if(taps.nonzero!=0)flux=RtrReconstructFlux(taps,receiver.instance,relativePosition,receiver.geometricNormal,
        RtrFluxPlaneTolerance(relativePosition),f.finite.x==0);
    if(any(exact))flux+=RtrOpticalFluxResolve(exact,f.inverseScale.xyz,
        RtrFluxWorldPixelArea(float2(pixel),float2(1,1),relativePosition,receiver.geometricNormal));
    [branch]if(analyticDirectional){
#ifdef RTR_AUDIT_FLUX
        if(any(flux>0))RtrFluxWork(15);
#endif
        const uint sourceSplit=f.finite.w>>1;
#ifdef RTR_AUDIT_FLUX
        if(paths&1){float3 straight0=RtrStraightDirectionalSource(receiver,0,sourceSplit);flux+=straight0;if(any(straight0>0)){FluxEvent(28);}}
        if(paths&2){float3 straight1=RtrStraightDirectionalSource(receiver,sourceSplit,f.finite.z);flux+=straight1;if(any(straight1>0)){FluxEvent(29);}}
#else
        if(paths&1)flux+=RtrStraightDirectionalSource(receiver,0,sourceSplit);
        if(paths&2)flux+=RtrStraightDirectionalSource(receiver,sourceSplit,f.finite.z);
#endif
        RtrDielectricStack medium;
        if((paths&4)!=0){
        if(RtrFindPlanarReceiverMedium(receiver,medium)){
#ifdef RTR_AUDIT_FLUX
            RtrFluxWork(16);
#endif
#ifdef RTR_AUDIT_FLUX
            float3 plane0=RtrPlanarDirectionalSource(receiver,medium,0,sourceSplit);
            float3 plane1=RtrPlanarDirectionalSource(receiver,medium,sourceSplit,f.finite.z);
            flux+=plane0;flux+=plane1;
            if(any(plane0>0)){FluxEvent(30);}if(any(plane1>0)){FluxEvent(31);}
#else
            flux+=RtrPlanarDirectionalSource(receiver,medium,0,sourceSplit);
            flux+=RtrPlanarDirectionalSource(receiver,medium,sourceSplit,f.finite.z);
#endif
        }
        }
    }
    const float inversePi=0.3183098861837907f;
    const float3 albedo=separateAlbedo?float3(1,1,1):receiver.albedo;
    float3 radiance=flux*(albedo*(inversePi*receiver.diffuseWeight))*receiver.visibility*(1-receiver.fog);
    if(!all(isfinite(radiance))){FluxEvent(32);return;}
#ifdef RTR_AUDIT_FLUX
    if(!any(radiance>0))RtrFluxWork(17);
#endif
    if(any(radiance>0)){RtrFluxWork(8);}
#ifdef RTR_WORLD_FLUX
    if(!any(radiance>0))return; // never erase the other source's contribution
#endif
    float4 value=u_Indirect[pixel];
    u_Indirect[pixel]=float4(min(value.rgb+max(radiance,0),65504),receiver.opacity);
}
