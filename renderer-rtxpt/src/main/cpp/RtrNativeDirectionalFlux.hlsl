#define RTR_NATIVE_LIGHTING_LIBRARY
#define RTR_WORK_STATISTICS 0
#include "RtrNativeLighting.hlsl"
#include "RtrNativeTransmittedLight.hlsli"
#include "RtrFiniteOpticalEmission.hlsli"
#include "RtrOpticalFluxBins.hlsli"

struct RtrDirectionalFluxJob {
    float4 originReach,stepXArea,stepY,direction;
    float4 fluxPerArea;
    uint4 extentSeed;
};
struct RtrDirectionalFluxParameters {
    row_major float4x4 worldToClip;
    float4 scale,inverseScale;
    RtrDirectionalFluxJob jobs[2];
    uint4 finite;
    uint4 grid; // finest bin extent, resolve phase, column packing
};
struct RtrOpticalTriangleEmitter {
    float4 originReach,edgeU,edgeV,normal,fluxPerSample;
    uint4 volumeSlots;
};
ConstantBuffer<RtrDirectionalFluxParameters> f : register(b1);
RWTexture2DArray<uint> u_Flux : register(u16);
StructuredBuffer<RtrOpticalTriangleEmitter> t_TriangleEmitters : register(t16);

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

bool RtrSameFluxReceiver(RtrOpticalHit hit,RtrOpticalHit visible,float3 normal,float3 cameraDirection)
{
    if(hit.instance!=visible.instance)return false;
    if(hit.geometry==visible.geometry&&hit.primitive==visible.primitive)return true;
    const uint first=t_Instances[hit.instance].firstGeometryIndex;
    const RtrGeometryAttributes a=t_GeometryBaselines[first+hit.geometry];
    const RtrGeometryAttributes b=t_GeometryBaselines[first+visible.geometry];
    const uint aSurface=hit.primitive<a.triangles?RtrSurfaceIndex(a,hit.primitive):0;
    const uint bSurface=visible.primitive<b.triangles?RtrSurfaceIndex(b,visible.primitive):0;
    if(aSurface!=bSurface||(!aSurface&&t_Geometry[first+hit.geometry].materialIndex!=t_Geometry[first+visible.geometry].materialIndex))
        return false;
    float3 planeNormal=RtrOpticalOutward(visible.instance,visible.geometry,visible.primitive);
    if(dot(planeNormal,cameraDirection)>0)planeNormal=-planeNormal;
    return dot(normal,planeNormal)>.99999f;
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
static const uint RtrFluxGuideArea=3, RtrFluxGuidePlane=4, RtrFluxGuideNormal=5, RtrFluxGuideIdentity=8;

uint3 RtrFluxReceiverKey(uint instance,uint geometry,uint primitive)
{
    const uint index=t_Instances[instance].firstGeometryIndex+geometry;
    const RtrGeometryAttributes mapping=t_GeometryBaselines[index];
    const uint surface=primitive<mapping.triangles?RtrSurfaceIndex(mapping,primitive):0;
    return uint3(instance,surface,surface==0?t_Geometry[index].materialIndex:0);
}

float RtrFluxPlaneTolerance(float3 relativePosition)
{
    return max(g.gi.z,max(abs(relativePosition.x),max(abs(relativePosition.y),abs(relativePosition.z)))*1.9073486e-6f);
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
    RtrOpticalHit hit;
    if(RtrFindOpticalHit(camera,RtrReceiverRole,hit)){
        float3 normal=RtrOpticalOutward(hit.instance,hit.geometry,hit.primitive);
        if(dot(normal,camera.Direction)>0)normal=-normal;
        const float3 relativePosition=hit.distance*camera.Direction;
        const float area=RtrFluxWorldPixelArea(float2(local)*pixelSpan,pixelSpan,relativePosition,normal);
        if(area>0&&isfinite(area)){
            inverseArea=rcp(area);
            const uint3 key=RtrFluxReceiverKey(hit.instance,hit.geometry,hit.primitive);
            u_Flux[uint3(bin,RtrFluxGuidePlane)]=asuint(dot(normal,relativePosition));
            [unroll]for(uint i=0;i<3;++i){
                u_Flux[uint3(bin,RtrFluxGuideNormal+i)]=asuint(normal[i]);
                u_Flux[uint3(bin,RtrFluxGuideIdentity+i)]=key[i];
            }
        }
    }
    u_Flux[uint3(bin,RtrFluxGuideArea)]=asuint(inverseArea);
}

float RtrMatchFluxGuide(uint2 bin,uint3 key,float3 relativePosition,float3 normal,float tolerance)
{
    float inverseArea=asfloat(u_Flux[uint3(bin,RtrFluxGuideArea)]);
    if(!(inverseArea>0&&isfinite(inverseArea)))return 0;
    float3 binNormal;
    [unroll]for(uint i=0;i<3;++i){
        if(key[i]!=u_Flux[uint3(bin,RtrFluxGuideIdentity+i)])return 0;
        binNormal[i]=asfloat(u_Flux[uint3(bin,RtrFluxGuideNormal+i)]);
    }
    const float plane=asfloat(u_Flux[uint3(bin,RtrFluxGuidePlane)]);
    return RtrFluxMatchesPlane(dot(normal,binNormal),dot(binNormal,relativePosition)-plane,tolerance)?inverseArea:0;
}

void RtrDepositDirectionalFootprint(float2 pixel,uint2 extent,uint2 offset,float halfWidth,
    uint3 key,float3 relativePosition,float3 normal,float tolerance,float3 power)
{
    const int2 begin=int2(clamp(floor(pixel-halfWidth),0,float2(extent)));
    const int2 end=int2(clamp(ceil(pixel+halfWidth),0,float2(extent)));
    const float inverseWidth=rcp(2.f*halfWidth);
    [loop]for(int y=begin.y;y<end.y;++y){
        const float wy=RtrFluxPixelWeight(y,pixel.y,halfWidth)*inverseWidth;
        [loop]for(int x=begin.x;x<end.x;++x){
            const float weight=wy*RtrFluxPixelWeight(x,pixel.x,halfWidth)*inverseWidth;
            const uint2 tap=uint2(x,y)+offset;
            if(weight>0&&RtrMatchFluxGuide(tap,key,relativePosition,normal,tolerance)>0)
                RtrOpticalFluxDeposit(u_Flux,tap,weight*power,f.scale.xyz);
        }
    }
}

void RtrDepositFiniteFootprint(float2 pixel,RtrOpticalHit receiver,float3 hitPosition,float3 normal,float3 power)
{
    const float halfWidth=.5f;
    const int2 begin=max(0,int2(floor(pixel-halfWidth)));
    const int2 end=min(int2(f.grid.xy),int2(ceil(pixel+halfWidth)));
    RayDesc camera;
    camera.Origin=g.cameraNear.xyz;camera.TMin=g.gi.z;camera.TMax=1e20;
    [loop]for(int y=begin.y;y<end.y;++y){
        const float wy=RtrFluxPixelWeight(y,pixel.y,halfWidth);
        [loop]for(int x=begin.x;x<end.x;++x){
            const int2 tap=int2(x,y);
            const float weight=wy*RtrFluxPixelWeight(x,pixel.x,halfWidth);
            if(weight<=0)continue;
            camera.Direction=RtrFluxCameraRay(float2(tap)+.5f);
            // Restrict the visibility ray to the proposed receiving plane.
            // A nearer cutout or a different material must never borrow flux.
            const float t=dot(hitPosition-camera.Origin,normal)/dot(camera.Direction,normal);
            if(!(t>camera.TMin&&isfinite(t)))continue;
            const float tolerance=max(g.gi.z,t*1.9073486e-6f);
            camera.TMax=t+tolerance;
            RtrOpticalHit visible;
            if(!RtrFindOpticalHit(camera,RtrReceiverRole,visible)||abs(visible.distance-t)>tolerance||
                !RtrSameFluxReceiver(receiver,visible,normal,camera.Direction))continue;
            RtrOpticalFluxDeposit(u_Flux,uint2(tap),weight*power,f.scale.xyz);
        }
    }
}

void RtrDepositOpticalFlux(RayDesc ray,float3 flux,float projectedArea,RtrDielectricStack stack,bool finite)
{
    RtrOpticalHit receiver;
    float3 hitPosition,travel,power;
    const uint terminalRoles=RtrReceiverRole|(finite?RtrOpticalBlockerRole:0);
    if(!RtrTraceTransmittedLight(ray,stack,terminalRoles,receiver,hitPosition,travel,power))return;
    float2 pixel;
    if(!RtrFluxProject(hitPosition,finite,pixel))return;
    const float3 relativePosition=hitPosition-g.cameraNear.xyz;
    float3 normal=RtrOpticalOutward(receiver.instance,receiver.geometry,receiver.primitive);
    if(dot(normal,relativePosition)>0)normal=-normal;
    const float incidence=-dot(normal,travel);
    if(!(incidence>0))return;
    [branch]if(finite){
        RtrDepositFiniteFootprint(pixel,receiver,hitPosition,normal,flux*power);
        return;
    }

    // Select a grid that can represent the whole projected emission cell
    // without squeezing its power into the finest taps. Evaluate area on
    // the terminal plane, then scale by the pixel spans of each level.
    uint2 extent=f.grid.xy,offset=0;
    const float2 pixelSpan=float2(g.grid.xy)/float2(extent);
    const float projectedReceiverArea=incidence*RtrFluxWorldPixelArea(
        (pixel-.5f)*pixelSpan,pixelSpan,relativePosition,normal);
    const float finestArea=float(f.grid.x)*float(f.grid.y);
    float halfWidth=RtrFluxFootprintHalfWidth(projectedArea,projectedReceiverArea);
    if(!(halfWidth>0.f&&isfinite(halfWidth)))return;
    // The bound limits taps, not energy. The final 1x1 level can represent a
    // still wider beam by depositing only the fraction within the viewport.
    static const float MaxHalfWidth=1.5f;
    [loop]while(halfWidth>MaxHalfWidth&&RtrFluxAdvanceLevel(extent,offset))
        halfWidth=RtrFluxFootprintHalfWidth(projectedArea,projectedReceiverArea*(finestArea/(float(extent.x)*float(extent.y))));
    const float2 center=pixel*(float2(extent)/float2(f.grid.xy));
    const uint3 key=RtrFluxReceiverKey(receiver.instance,receiver.geometry,receiver.primitive);
    const float tolerance=RtrFluxPlaneTolerance(relativePosition);

    // Blend at the level boundary so tiny view changes do not switch the
    // entire sample's power from a fine footprint to its coarse neighbor.
    uint2 nextExtent=extent,nextOffset=offset;
    const float coarseWeight=halfWidth>1.25f&&RtrFluxAdvanceLevel(nextExtent,nextOffset)
        ?saturate((halfWidth-1.25f)/(MaxHalfWidth-1.25f)):0.f;
    const float2 coarseCenter=pixel*(float2(nextExtent)/float2(f.grid.xy));
    const float coarseHalfWidth=coarseWeight>0?RtrFluxFootprintHalfWidth(projectedArea,
        projectedReceiverArea*(finestArea/(float(nextExtent.x)*float(nextExtent.y)))):0.f;
    if((coarseWeight==1||any(center+halfWidth<=0)||any(center-halfWidth>=float2(extent)))&&
        (coarseWeight==0||any(coarseCenter+coarseHalfWidth<=0)||any(coarseCenter-coarseHalfWidth>=float2(nextExtent))))return;

    // The emission plane is just upstream of the medium bounds, not at the
    // boundary of the scene. Account for blockers on its light-facing side.
    RayDesc upstream=ray;upstream.Direction=-ray.Direction;
    power*=RtrShadowRay(upstream);
    if(!any(power>0))return;
    const float3 samplePower=flux*(projectedArea*power);
    if(coarseWeight<1)RtrDepositDirectionalFootprint(center,extent,offset,halfWidth,key,relativePosition,
        normal,tolerance,samplePower*(1-coarseWeight));
    if(coarseWeight>0)RtrDepositDirectionalFootprint(coarseCenter,nextExtent,nextOffset,coarseHalfWidth,key,
        relativePosition,normal,tolerance,samplePower*coarseWeight);
}

void RtrDepositDirectionalFlux(uint2 cell,uint source)
{
    RtrDirectionalFluxJob job=f.jobs[source];
    if(any(cell>=job.extentSeed.xy))return;
    RtrDirectionalEmissionTile tile;
    tile.origin=job.originReach.xyz;tile.stepX=job.stepXArea.xyz;tile.stepY=job.stepY.xyz;
    tile.direction=job.direction.xyz;tile.extent=job.extentSeed.xy;tile.seed=job.extentSeed.z;
    RayDesc ray=RtrEmitDirectionalFlux(tile,cell,g.gi.z,job.originReach.w);
    RtrDepositOpticalFlux(ray,job.fluxPerArea.xyz,job.stepXArea.w,RtrDielectricEmptyStack(),false);
}

float2 RtrFluxSamplePair(uint seed)
{
    const uint bits=RtrOpticalEmissionHash(seed);
    return (float2(bits&0xffffu,bits>>16u)+.5f)*(1.f/65536.f);
}

void RtrDepositTriangleFlux(uint2 cell)
{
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

float3 RtrReconstructFlux(RtrFluxBilinearTaps taps,uint3 key,float3 relativePosition,float3 normal,
    float tolerance,bool merged)
{
    float weightSum=0;
    float3 flux=0;
    [unroll]for(uint i=0;i<4;++i){
        const float weight=((i&1u)!=0?taps.fraction.x:1-taps.fraction.x)*(i>=2?taps.fraction.y:1-taps.fraction.y);
        const float inverseArea=RtrMatchFluxGuide(taps.bins[i],key,relativePosition,normal,tolerance);
        if(inverseArea>0){
            // Zero-energy bins still carry a shadow signal. Only different
            // receivers are excluded from reconstruction.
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
    const float inverseArea=asfloat(u_Flux[uint3(bin,RtrFluxGuideArea)]);
    float3 flux=0;
    if(inverseArea>0){
        float3 normal;uint3 key;
        [unroll]for(uint i=0;i<3;++i){
            normal[i]=asfloat(u_Flux[uint3(bin,RtrFluxGuideNormal+i)]);
            key[i]=u_Flux[uint3(bin,RtrFluxGuideIdentity+i)];
        }
        const float2 uv=(float2(bin)+.5f)/float2(f.grid.xy);
        const float3 camera=RtrFluxCameraRay(uv*float2(g.grid.xy));
        const float plane=asfloat(u_Flux[uint3(bin,RtrFluxGuidePlane)]);
        const float3 position=camera*(plane/dot(normal,camera));
        const float tolerance=RtrFluxPlaneTolerance(position);
        flux=float3(RtrOpticalFluxLoad(u_Flux,bin))*(f.inverseScale.xyz*inverseArea);
        uint2 extent=f.grid.xy,offset=0;
        [loop]while(RtrFluxAdvanceLevel(extent,offset)){
            const RtrFluxBilinearTaps taps=RtrLoadFluxTaps(uv,extent,offset);
            if(taps.nonzero!=0)flux+=RtrReconstructFlux(taps,key,position,normal,tolerance,false);
        }
    }
    // One thread per finest bin. Coarser bins are read-only in this pass,
    // so the finest RGB slices can be repurposed without a second texture.
    [unroll]for(uint c=0;c<3;++c)u_Flux[uint3(bin,c)]=asuint(flux[c]);
}

void RtrResolveDirectionalFlux(uint2 pixel)
{
    [branch]if(f.grid.z==1){RtrPrepareFluxReceiver(pixel);return;}
    [branch]if(f.grid.z==2){RtrMergeDirectionalLevels(pixel);return;}
    if(any(pixel>=g.grid.xy))return;
    const float2 center=float2(pixel)+.5f;
    RtrReceiver receiver;
    float3 flux=0;
    [branch]if(f.finite.x!=0){
        const uint3 energy=RtrOpticalFluxLoad(u_Flux,pixel);
        if(!any(energy)||!RtrTrace(g.cameraNear.xyz,RtrFluxCameraRay(center),1e20,RtrReceiverRole,receiver))return;
        flux=RtrOpticalFluxResolve(energy,f.inverseScale.xyz,
            RtrFluxWorldPixelArea(float2(pixel),1,receiver.position-g.cameraNear.xyz,receiver.geometricNormal));
    }else{
        const RtrFluxBilinearTaps taps=RtrLoadFluxTaps(center/float2(g.grid.xy),f.grid.xy,0);
        if(taps.nonzero==0||!RtrTrace(g.cameraNear.xyz,RtrFluxCameraRay(center),1e20,RtrReceiverRole,receiver))return;
        const uint3 key=RtrFluxReceiverKey(receiver.instance,receiver.geometry,receiver.primitive);
        const float3 relativePosition=receiver.position-g.cameraNear.xyz;
        flux=RtrReconstructFlux(taps,key,relativePosition,receiver.geometricNormal,
            RtrFluxPlaneTolerance(relativePosition),true);
    }
    const float inversePi=0.3183098861837907f;
    float3 radiance=flux*(receiver.albedo*(inversePi*receiver.diffuseWeight))*receiver.visibility*(1-receiver.fog);
    if(!all(isfinite(radiance)))return;
    float4 value=u_Indirect[pixel];
    u_Indirect[pixel]=float4(min(value.rgb+max(radiance,0),65504),receiver.opacity);
}
