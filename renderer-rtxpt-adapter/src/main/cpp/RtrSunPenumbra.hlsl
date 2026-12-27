#define RTR_NATIVE_LIGHTING_LIBRARY
#define RTR_SECONDARY_GRASS_GAIN 1
#define RTR_WORK_STATISTICS 0
#include "RtrNativeLighting.hlsl"
#include "RtrLightingBudgetPolicy.h"

Texture2D<float4> t_SunEvidence : register(t14);
RWTexture2D<float4> u_SunPenumbra : register(u14);
groupshared uint selected,selectedFit;
groupshared float4 evidence[256];
groupshared float4 selectedEdge; // screen-space boundary, unit direction toward sunlight
groupshared float2 selectedAxis;
groupshared float selectedOffset;
groupshared float3 selectedWorldStep;
groupshared float selectedRadius;

float3 ReceiverDirection(float2 pixel)
{
    float2 ndc=RtrLightingGridToNdc(pixel+.5,float2(g.grid.xy))+g.farJitter.yz;
    float4 nearView=mul(g.inverseClip,float4(ndc,g.cameraNear.w,1));
    float4 farView=mul(g.inverseClip,float4(ndc,g.farJitter.x,1));
    return RtrNormalize(mul((float3x3)g.cameraToWorld,farView.xyz/farView.w-nearView.xyz/nearView.w));
}
float3 ReceiverRelative(uint2 pixel,float distance){return ReceiverDirection(float2(pixel))*distance;}

float NearestOpaqueBlocker(float3 position,float3 normal,float3 lightDirection)
{
    RayDesc ray;
    ray.Origin=position+normal*g.gi.z;ray.Direction=lightDirection;ray.TMin=g.gi.z;ray.TMax=1e20;
    RayQuery<RAY_FLAG_NONE> query;query.TraceRayInline(t_Scene,RtrQueryFlags(),RtrQueryMask(2),ray);
    while(query.Proceed())if(query.CandidateType()==CANDIDATE_NON_OPAQUE_TRIANGLE){
        uint instance=query.CandidateInstanceIndex(),primitive=query.CandidatePrimitiveIndex();
        RtrInstance data=t_InstanceAttributes[instance];uint roles=uint(data.rolesVisibility.x);
        if((roles&2)==0||((roles&16)==0&&!query.CandidateTriangleFrontFace()))continue;
        uint index=t_Instances[instance].firstGeometryIndex+query.CandidateGeometryIndex();
        GeometryData geometry=t_Geometry[index];RtrGeometryAttributes mapping=t_GeometryBaselines[index];
        float ior;uint alphaTestSource;
        MaterialConstants material=RtrMaterial(geometry,primitive,mapping,ior,alphaTestSource);
        float3 transmission;bool opaque;
        if(RtrAcceptCandidateSurface(data,primitive,query.CandidateTriangleBarycentrics(),2,geometry,mapping,material,alphaTestSource,1,0,0,transmission,opaque)&&opaque)
            query.CommitNonOpaqueTriangleHit();
    }
    return query.CommittedStatus()==COMMITTED_TRIANGLE_HIT?max(0,query.CommittedRayT()-g.gi.z):0;
}

static const int2 offsets[4]={int2(1,0),int2(-1,0),int2(0,1),int2(0,-1)};

uint CellIndex(int2 cell){return uint(cell.y*16+cell.x);}
bool InTile(int2 cell){return all(cell>=0)&&all(cell<16);}
float4 Evidence(int2 cell){return evidence[CellIndex(cell)];}

bool ReceiverNeighbor(float4 a,float3 position,int2 other,int2 tileOrigin)
{
    if(!InTile(other))return false;
    float4 b=Evidence(other);
    if(b.x==0||dot(a.yzw,b.yzw)<=.995)return false;
    float3 delta=ReceiverRelative(uint2(tileOrigin+other),abs(b.x))-position;
    return abs(dot(delta,a.yzw))<.045*length(delta)+1e-5;
}

uint EdgeCandidateMask(int2 cell)
{
    float4 center=Evidence(cell);
    if(center.x>=0)return 0;
    uint candidates=0;
    [unroll]for(uint i=0;i<4;i++){
        int2 q=cell+offsets[i];
        if(InTile(q)){float4 neighbor=Evidence(q);if(neighbor.x>0&&dot(center.yzw,neighbor.yzw)>.995)candidates|=1u<<i;}
    }
    return candidates;
}
bool FitEdge(int2 cell,int2 tileOrigin,uint candidates,out float2 axis,out float offset,out float3 worldStep)
{
    axis=0;offset=0;worldStep=0;
    float4 center=Evidence(cell);
    if(candidates==0)return false;
    float3 position=ReceiverRelative(uint2(tileOrigin+cell),-center.x),deltas[4];
    uint coplanar=0;
    [unroll]for(uint j=0;j<4;j++)if(candidates&(1u<<j)){
        int2 q=cell+offsets[j];
        float3 delta=ReceiverRelative(uint2(tileOrigin+q),Evidence(q).x)-position;
        if(abs(dot(delta,center.yzw))<.045*length(delta)+1e-5){
            axis+=float2(offsets[j]);deltas[j]=delta;coplanar|=1u<<j;
        }
    }
    // Opposite lit neighbors indicate a thin occluder, not a single edge.
    if(coplanar==3||coplanar==12||countbits(coplanar)>2||dot(axis,axis)<.5)return false;
    axis=normalize(axis);
    float weights=0;
    [unroll]for(uint k=0;k<4;k++)if(coplanar&(1u<<k)){
        float projection=dot(axis,float2(offsets[k]));
        worldStep+=deltas[k]*projection;
        offset+=.5*projection*projection;
        weights+=projection;
    }
    offset/=weights;
    return true;
}

#include "RtrSecondaryGrass.hlsli"
#include "RtrSunSegment.hlsli"

bool OptionalSunLink(uint2 pixel,uint axis){
    const uint cells=g.grid.x*g.grid.y, display=g.opticalViewport.x*g.opticalViewport.y;
    if(display<=cells)return false;
    const uint units=uint(uint64_t(cells)*(display-cells)/(uint64_t(RTR_OPTIONAL_LIGHTING_DIVISOR)*display));
    const uint links=2*cells;
    const uint quota=units/(RTR_OPTIONAL_SUN_SHARE_DIVISOR*RTR_OPTIONAL_SUN_EXTRA_PER_LINK);
    if(quota==0)return false;
    // Exactly quota links, even if every cell sees a crossing from both
    // directions. Rotate each row by a different phase to avoid stripes;
    // this permutation never depends on dispatch order or a frame counter.
    uint phase=(pixel.y*157u+axis*67u)%g.grid.x;
    uint ordinal=pixel.y*g.grid.x+(pixel.x+phase)%g.grid.x+axis*cells;
    return (uint64_t(ordinal+1)*quota)/links!=(uint64_t(ordinal)*quota)/links;
}

// Own only the +X and +Y links. Adjacent cells read the same crossing even
// across work groups. Negative profiles encode a single bracket, positive
// profiles retain the nine actual visibility bits for long, multi-run links.
float4 SegmentEvidence(uint2 pixel,int2 cell,float4 center)
{
    if(center.x==0)return center;
    float side=sign(center.x);
    bool sun=RtrSunIsPrimary();
    float3 light=sun?g.sun.xyz:g.moon.xyz;
    float contribution=saturate(sun?g.sun.w*g.style.correction.z:g.moon.w*g.style.correction.w);
    float3 position=ReceiverRelative(pixel,abs(center.x));
    float2 profiles=0;
    float radius=0;
    [loop]for(uint axis=0;axis<2;axis++){
        int2 step=offsets[axis*2];
        float4 other=Evidence(cell+step);
        if(other.x==0||dot(center.yzw,other.yzw)<.995)continue;
        bool crossing=other.x*side<0;
        bool adjacent=Evidence(cell-step).x*side<0||Evidence(cell+2*step).x*side<0;
        // A complete shadow can fall between two lit taps with no adjacent edge.
        if(!RtrProbeSunLink(side>0,crossing,adjacent))continue;
        float3 end=ReceiverRelative(pixel+step,abs(other.x));
        float3 delta=end-position;
        if(abs(dot(delta,center.yzw))>.045*length(delta)+1e-5)continue;
        float span=length(cross(delta,light));
        bool multiple=span>1.;
        if(!crossing&&!multiple)continue;
        // Interpolate in screen space with reciprocal camera-space depth.
        float3 forward=mul((float3x3)g.cameraToWorld,float3(0,0,-1));
        float z0=dot(position,forward),z1=dot(end,forward);
        uint mask=other.x>0?256:0;
        const uint divisions=multiple?8u:128u;
        uint lo=0,hi=divisions;
        float blocker=0;
        // A bracket only needs to be finer than the display pixel and the
        // measured penumbra. Keep the seven interior witnesses of a multi-run
        // link: they establish coverage, not merely the sharpness of an edge.
        float displayAcross=float(g.opticalViewport[axis])/float(g.grid[axis]);
        float pixelTolerance=lerp(2.,1.,sqrt(contribution))/max(1.,8.*displayAcross);
        uint probes=multiple||OptionalSunLink(pixel,axis)?7u:4u;
        [loop]for(uint i=1;i<=probes;i++){
            uint k=multiple?i:(lo+hi)/2;
            float t=k*z0/((divisions-k)*z1+k*z0);
            float3 p=g.cameraNear.xyz+position+delta*t;
            float hit=NearestOpaqueBlocker(p,center.yzw,light);
            if(hit>0)blocker=hit;
            if(multiple){if(hit==0)mask|=1u<<k;}
            else{
                if((hit==0)==(side>0))lo=k;else hi=k;
                float penumbraTolerance=.0625*blocker*g.fogControl.y/max(span,1e-6);
                if(i>=3&&float(hi-lo)/128.<=max(pixelTolerance,penumbraTolerance))break;
            }
        }
        if(multiple){
            if(side>0)mask|=1u;
            if(mask==0||mask==511)continue;
            profiles[axis]=float(mask);
        }else profiles[axis]=-float((lo+hi+1)/2);
        if(blocker>0)radius=max(radius,blocker*g.fogControl.y/max(span,1e-6));
    }
    if(all(profiles==0))return float4(side,0,0,0);
    return float4(side*1.5,min(radius,3.),profiles);
}

float4 RtrSunContour(uint2 pixel,uint2 local,uint lane,uint2 group)
{
    bool inside=all(pixel<g.grid.xy);
    if(g.fogControl.y<=0||(g.sun.w<=0&&g.moon.w<=0)){
        float4 face=t_SunEvidence.Load(int3(pixel,0));
        return face.x==0&&face.y<=-5?face:0;
    }
    // Halo lets an edge just outside the output tile influence both sides.
    // Four coalesced evidence loads/lane, no intermediate texture or extra pass.
    RTR_TIME_BEGIN(evidenceLoad,rtrTimingTile&&lane==0)
    int2 tileOrigin=int2(group)*8-4;
    // RtrStoreSunEvidence writes signed distance and a world normal. Bit
    // 256 requests contour processing, not a different producer layout.
    [unroll]for(uint row=0;row<4;row++){
        uint index=lane+row*64;
        int2 q=tileOrigin+int2(index&15,index>>4);
        float4 value=0;
        if(all(q>=0)&&all(q<int2(g.grid.xy)))value=t_SunEvidence.Load(int3(q,0));
        evidence[index]=value;
    }
    if(lane==0)selected=0xffffffff;
    GroupMemoryBarrierWithGroupSync();
    RTR_TIME_END(evidenceLoad,EdgeEvidence)
    // The packed cutout owner can still replace an empty interior packet.
    // Its wire dimensions must not choose the ordinary shadow algorithm.
    if((g.grid.z&256)!=0&&all(g.opticalViewport.xy>=g.grid.xy)&&any(g.opticalViewport.xy>g.grid.xy)){
        int2 sampleCell=int2(local)+4;
        return inside?SegmentEvidence(pixel,sampleCell,Evidence(sampleCell)):0;
    }
    RTR_TIME_BEGIN(scan,rtrTimingTile&&lane==0)
    uint laneBest=0xffffffff;
    [unroll]for(uint row=0;row<4;row++){
        uint index=lane+row*64;
        int2 cell=int2(index&15,index>>4);
        uint candidateMask=all(cell>0)&&all(cell<15)?EdgeCandidateMask(cell):0;
        if(candidateMask!=0){
            int2 fromCenter=abs(cell*2-15);
            laneBest=min(laneBest,(uint(fromCenter.x+fromCenter.y)<<8)|index);
        }
    }
    if(laneBest!=0xffffffff)InterlockedMin(selected,laneBest);
    GroupMemoryBarrierWithGroupSync();
    RTR_TIME_END(scan,EdgeCandidateScan)
    int2 cell=int2(local)+4;
    float4 center=Evidence(cell);
    float state=sign(center.x);
    if(selected==0xffffffff)return center.x==0?center:float4(state,0,0,0);
    if(lane==0){
        int2 owner=int2(selected&15,(selected>>4)&15);
        float2 axis;float offset;float3 worldStep;
        RTR_TIME_BEGIN(fit,rtrTimingTile)
        selectedFit=FitEdge(owner,tileOrigin,EdgeCandidateMask(owner),axis,offset,worldStep)?1:0;
        RTR_TIME_END(fit,EdgeFirstFit)
        if(selectedFit!=0){selectedAxis=axis;selectedOffset=offset;selectedWorldStep=worldStep;}
    }
    GroupMemoryBarrierWithGroupSync();
    if(selectedFit==0){
        RTR_TIME_BEGIN(fallback,rtrTimingTile&&lane==0)
        if(lane==0)selected=0xffffffff;
        GroupMemoryBarrierWithGroupSync();
        uint laneBest=0xffffffff;
        [unroll]for(uint row=0;row<4;row++){
            uint index=lane+row*64;int2 fallbackCell=int2(index&15,index>>4);
            uint candidateMask=all(fallbackCell>0)&&all(fallbackCell<15)?EdgeCandidateMask(fallbackCell):0;
            if(candidateMask!=0){float2 fallbackAxis;float fallbackOffset;float3 fallbackStep;
                RTR_TIME_BEGIN(fallbackFit,rtrTimingLane)
                bool accepted=FitEdge(fallbackCell,tileOrigin,candidateMask,fallbackAxis,fallbackOffset,fallbackStep);
                RTR_TIME_END(fallbackFit,EdgeGrassFallbackFit)
                if(accepted){
                    int2 fromCenter=abs(fallbackCell*2-15);
                    laneBest=min(laneBest,(uint(fromCenter.x+fromCenter.y)<<8)|index);
                }
            }
        }
        uint waveBest=WaveActiveMin(laneBest);
        if(WaveIsFirstLane()&&waveBest!=0xffffffff)InterlockedMin(selected,waveBest);
        GroupMemoryBarrierWithGroupSync();
        RTR_TIME_END(fallback,EdgeFallbackScan)
    }
    if(lane==0){
        bool fitted=selectedFit!=0||selected!=0xffffffff;
        int2 owner=fitted?int2(selected&15,(selected>>4)&15):int2(0,0);
        float2 axis;float offset;float3 worldStep;
        if(fitted&&selectedFit!=0){axis=selectedAxis;offset=selectedOffset;worldStep=selectedWorldStep;}
        else if(fitted){RTR_TIME_BEGIN(fallbackWinner,rtrTimingTile)
            fitted=FitEdge(owner,tileOrigin,EdgeCandidateMask(owner),axis,offset,worldStep);
            RTR_TIME_END(fallbackWinner,EdgeFallbackWinnerFit)
        }
        selectedRadius=0;
        selectedEdge=0;
        if(fitted){
            RTR_TIME_BEGIN(radius,rtrTimingTile)
            float4 edge=Evidence(owner);
            float2 ownerPixel=float2(tileOrigin+owner);
            float3 position=ReceiverDirection(ownerPixel)*-edge.x;
            float3 neighbor=ReceiverDirection(ownerPixel+float2(-axis.y,axis.x));
            float planeDenominator=dot(neighbor,edge.yzw);
            selectedEdge=float4(float2(owner)+axis*offset,axis);
            if(abs(planeDenominator)>1e-5){
                float planeDistance=dot(position,edge.yzw)/planeDenominator;
                float3 tangent=neighbor*planeDistance-position;
                // Measure displacement perpendicular to the projected contour in
                // the light's cross section, not raw world or camera distance.
                float3 lightDirection=RtrSunIsPrimary()?g.sun.xyz:g.moon.xyz;
                float3 contourNormal=cross(tangent,lightDirection);
                float contourLength=length(contourNormal);
                if(planeDistance>0&&contourLength>1e-6){
                    float scale=abs(dot(worldStep,contourNormal))/contourLength;
                    if(scale>1e-6){
                        RTR_TIME_BEGIN(blockerTime,rtrTimingTile)
                        float blocker=NearestOpaqueBlocker(g.cameraNear.xyz+position,edge.yzw,lightDirection);
                        RTR_TIME_END(blockerTime,EdgeBlocker)
                        // Bounded by the evidence halo, not the display resolution.
                        selectedRadius=min(3.0,blocker*g.fogControl.y/scale);
#ifdef RTR_ADAPTIVE_VISIBILITY
                        selectedRadius*=.70;
#endif
                    }
                }
            }
            RTR_TIME_END(radius,EdgeRadius)
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if(!inside)return 0;
    if(center.x==0)return center;
    RTR_TIME_BEGIN(validate,rtrTimingLane)
    float4 output=float4(state,0,0,0);
    float2 axis=selectedEdge.zw;
    float distance=dot(float2(cell)-selectedEdge.xy,axis);
    if(state!=0&&selectedRadius>0&&distance*state>=0&&abs(distance)<=selectedRadius+.75){
        float2 boundary=float2(cell)-axis*distance;
        int2 dark=int2(floor(boundary+.5));
        int2 step=abs(axis.x)>=abs(axis.y)?int2(int(sign(axis.x)),0):int2(0,int(sign(axis.y)));
        if(dot(float2(dark)-boundary,axis)>=0)dark-=step;
        int2 lit=dark+step;
        // Validate that the local contour and its receivers agree with the
        // representative. Do not smear across a hole, depth break or other edge.
        if(InTile(dark)&&InTile(lit)&&Evidence(dark).x<0&&Evidence(lit).x>0){
            float3 position=ReceiverRelative(pixel,abs(center.x));
            int2 owner=int2(selected&15,(selected>>4)&15);
            if(ReceiverNeighbor(center,position,owner,tileOrigin)&&ReceiverNeighbor(center,position,dark,tileOrigin)
                &&ReceiverNeighbor(center,position,lit,tileOrigin)){
                output.y=selectedRadius;
                // BA carry the edge normal plus signed distance. Bias by the
                // current side so the vector is nonzero even at the boundary.
                output.zw=axis*(distance+4*state);
            }
        }
    }
    RTR_TIME_END(validate,EdgeValidate)
    return output;
}

#if defined(RTR_GRASS_QUEUE_CLASSIFY) || defined(RTR_GRASS_QUEUE_SHADE)
#include "RtrGrassQueue.hlsli"
#else
// Compact eligible owners locally. The queue and partial results live only for this tile.
groupshared uint ownerCount,ownerLane[64];
#ifdef RTR_UNIFORM_GRASS_PACKET
groupshared uint uniformCount;
#endif
groupshared float4 ownerGeometry[64],grassPackets[64];
#ifdef RTR_TILE_SAMPLE_WORKERS
// Only the unseeded single-group shader uses independent per-sample workers.
// Stride 9 keeps each owner's packet contiguous and is coprime with 32 banks.
groupshared float3 tileSamples[64*9];
#else
groupshared float3 grassSamples[63];
#endif
[numthreads(8,8,1)]
void main(uint2 pixel:SV_DispatchThreadID,uint2 local:SV_GroupThreadID,uint lane:SV_GroupIndex,uint2 group:SV_GroupID)
{
#ifdef RTR_INTERNAL_GPU_TIMING
    RtrTimingSelect(group,lane);
#endif
    RTR_TIME_BEGIN(total,rtrTimingTile&&lane==0)
    RTR_TIME_BEGIN(clockPair,rtrTimingTile&&lane==0)
    RTR_TIME_END(clockPair,EdgeClockPair)
    RTR_TIME_BEGIN(contourTime,rtrTimingTile&&lane==0)
    float4 contour=RtrSunContour(pixel,local,lane,group);
    RTR_TIME_END(contourTime,EdgeContour)
    RTR_TIME_BEGIN(queue,rtrTimingTile&&lane==0)
    bool inside=all(pixel<g.grid.xy);
    bool empty=all(contour==0);
    // A uniform dark sun state still receives local lights. Keep dark/lit
    // boundary witnesses intact for neighbouring penumbra reconstruction.
    bool darkInterior=all(contour==float4(-1,0,0,0));
    if(darkInterior){
        int2 cell=int2(local)+4;
        [unroll]for(uint i=0;i<4;i++)if(Evidence(cell+offsets[i]).x>0)darkInterior=false;
    }
    if(lane==0)ownerCount=0;
#ifdef RTR_UNIFORM_GRASS_PACKET
    if(lane==0)uniformCount=0;
#endif
    GroupMemoryBarrierWithGroupSync();
    bool owner=false;float4 primary=0;uint slot=0;
    if(inside&&(empty||darkInterior))owner=RtrGrassOwner(pixel,primary);
    if(owner){
#ifdef RTR_UNIFORM_GRASS_PACKET
        // Both ends of the existing array are allocated before the original
        // barrier. There is no dependent second wave of light-tree work.
        if(RtrUniformGrass(pixel,primary)){InterlockedAdd(uniformCount,1,slot);slot=63-slot;}
        else
#endif
        {InterlockedAdd(ownerCount,1,slot);}
        ownerLane[slot]=lane;ownerGeometry[slot]=primary;
    }
    GroupMemoryBarrierWithGroupSync();
    RTR_TIME_END(queue,EdgeOwnerQueue)
    uint totalOwners=ownerCount;
#ifdef RTR_UNIFORM_GRASS_PACKET
    totalOwners+=uniformCount;
#endif
    if(totalOwners!=0){
#ifdef RTR_TILE_SAMPLE_WORKERS
        RTR_TIME_BEGIN(samples,rtrTimingTile&&lane==0)
        for(uint sample=lane;sample<totalOwners*9;sample+=64){
            bool uniformLight=false;
#ifdef RTR_ADAPTIVE_VISIBILITY
            // One dense stream of five measured sites per owner, followed by
            // cheap coverage-only rays. No intermediate barrier or repair queue.
            uint count=ownerCount*5;
            uint job=sample/5,site=2*(sample%5);
#ifdef RTR_UNIFORM_GRASS_PACKET
            // Group the flat centres with the other expensive samples. A
            // coverage-only wave never has to wait for a single shaded lane.
            if(sample>=count){
                uint i=sample-count;
                if(i<uniformCount){job=63-i;site=4;uniformLight=true;}
                else if(i<uniformCount+ownerCount*4){i-=uniformCount;job=i/4;site=2*(i%4)+1;}
                else {i-=uniformCount+ownerCount*4;job=63-i/8;site=(i%8)+uint((i%8)>=4);uniformLight=true;}
            }
#else
            if(sample>=count){job=(sample-count)/4;site=2*((sample-count)%4)+1;}
#endif
            uint source=ownerLane[job];
#else
            uint job=sample/9,source=ownerLane[job];
            uint site=sample%9;
#endif
            uint2 p=group*8+uint2(source%8,source/8);
            RTR_TIME_BEGIN(prepare,rtrTimingLane)
            RtrGrassCell cell=RtrGrassPrepare(p,ownerGeometry[job]);
            RTR_TIME_END(prepare,EdgeGrassPrepare)
            tileSamples[job*9+site]=RtrGrassGain(cell,site,uniformLight);
        }
        GroupMemoryBarrierWithGroupSync();
        RTR_TIME_END(samples,EdgeSampleWork)
        if(owner){
            RTR_TIME_BEGIN(pack,rtrTimingLane)
            float3 gains[9];
            [unroll]for(uint bit=0;bit<9;bit++)gains[bit]=tileSamples[slot*9+bit];
#ifdef RTR_ADAPTIVE_VISIBILITY
#ifdef RTR_UNIFORM_GRASS_PACKET
            if(slot>=ownerCount){
                // Do not paint across an actual hole. If the display centre is
                // missing, use the original same-blade receiver only at hits.
                float3 measured=gains[4].x>=0?gains[4]:u_Direct[pixel].xyz;
                [unroll]for(uint i=0;i<9;i++)if(gains[i].x==-2)gains[i]=measured;
            }
#endif
            // Only interpolate along a validated edge of the same plane. A
            // discontinuity leaves an empty code for the plane-aware resolve.
            [unroll]for(uint i=1;i<9;i+=2){
                uint stride=(i==1||i==7)?1:3;
                float3 a=gains[i-stride],b=gains[i+stride],c=gains[4];
                if(gains[i].x==-2&&min(a.x,b.x)>=0&&all(abs(a-b)<.07)&&
                    (c.x<0||all(abs(.5*(a+b)-c)<.07)))gains[i]=.5*(a+b);
            }
#endif
            float4 packet=RtrGrassPack(gains);
            RTR_TIME_END(pack,EdgePack)
            if(packet.x!=0)contour=packet;
        }
#else
        bool split=ownerCount<=7; // 7*9 sample workers fit in one 64-thread group.
#ifdef RTR_CONTOUR_LIGHT_SET
        // Seeded light traversal carries winner IDs between the nine samples.
        // Keep them on one worker, in order, whenever the source tree is populated.
        split=split&&uint(t_Sources[0].position.x)==0;
#endif
        uint job=split?lane/9:lane;
        if(job<ownerCount){
            uint source=ownerLane[job];uint2 p=group*8+uint2(source%8,source/8);
            RtrGrassCell cell=RtrGrassPrepare(p,ownerGeometry[job]);
            float3 gains[9];uint count=split?1:9;
            [loop]for(uint i=0;i<count;i++)gains[i]=RtrGrassGain(cell,split?lane%9:i);
            if(split)grassSamples[lane]=gains[0];else grassPackets[job]=RtrGrassPack(gains);
        }
        GroupMemoryBarrierWithGroupSync();
        if(owner){
            float4 packet;
            if(split){float3 gains[9];[unroll]for(uint bit=0;bit<9;bit++)gains[bit]=grassSamples[slot*9+bit];packet=RtrGrassPack(gains);}
            else packet=grassPackets[slot];
            if(packet.x!=0)contour=packet;
        }
#endif
    }
    RTR_TIME_BEGIN(outputTime,rtrTimingLane)
    if(inside)u_SunPenumbra[pixel]=contour;
    RTR_TIME_END(outputTime,EdgeOutput)
    RTR_TIME_END(total,EdgeTotal)
}

#endif // queued or tile-local grass execution
