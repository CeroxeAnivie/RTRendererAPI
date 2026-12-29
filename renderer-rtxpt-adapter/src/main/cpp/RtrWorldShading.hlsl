#define RTR_WORLD_OPTICAL_LIBRARY
#define RTR_WORLD_INDEXED_SAMPLERS
#define RTR_SHARED_SHADOW_TRAVERSAL
#define RTR_WORLD_RECEIVER
#include "RtrNativeDielectric.hlsl"
#include "RtrWorldCoverage.hlsli"
#include "RtrWorldShadingShared.hlsli"

StructuredBuffer<RtrWorldEvidence> t_WorldEvidence : register(t0,space6);
Texture2D<float4> t_WorldFlux : register(t1,space6);
RWTexture2D<float4> u_WorldColor : register(u0,space6);
RWTexture2D<float> u_WorldDepth : register(u1,space6);

float RtrWorldFog(float distance,float2 range){
    if(distance<=range.x)return 0;
    if(distance>=range.y)return 1;
    return saturate((distance-range.x)/max(range.y-range.x,1e-6));
}
float RtrWorldFogWeight(float3 position){
    float3 delta=position-g.cameraNear.xyz;
    float cylinder=max(length(delta.xz),abs(delta.y));
    return saturate(max(RtrWorldFog(length(delta),g.fogRanges.xy),RtrWorldFog(cylinder,g.fogRanges.zw))*g.fogControl.x);
}
float3 RtrWorldLinear(float3 color){
    return lerp(color/12.92,pow(max((color+.055)/1.055,0),2.4),step(.04045,color));
}
float3 RtrWorldColorOf(RtrReceiver r,RtrWorldEvidence e,float3 flux){
    float3 response=g.style.moonAndMode.w>=2?
        (g.style.moonAndMode.w==4?RtrVertexBaselineResponse(r):RtrHostResponseSampleRgb(r.baseline)):
        (r.baseline.x*r.baseline.x+r.baseline.y*g.fogControl.w).xxx;
    if((e.ownerFlags.w&RtrWorldDirect)!=0)response*=e.direct.rgb;
    if(g.style.moonAndMode.w>=2)response=RtrWorldLinear(response);
    float3 radiance=r.albedo*r.diffuseWeight*response+RtrSurfaceEmission(r);
    if((e.ownerFlags.w&RtrWorldIndirect)!=0)radiance+=(e.indirect.rgb+flux)*r.albedo;
    if((e.ownerFlags.w&RtrWorldSpecular)!=0)radiance+=e.specular.rgb;
    return RtrWorldFinite(lerp(radiance,world.fogColor.rgb,RtrWorldFogWeight(r.position)*saturate(world.fogColor.a)),0);
}

bool RtrWorldOwner(RtrWorldEvidence e,RtrReceiver r,uint required){
    return (e.ownerFlags.w&required)==required&&all(e.ownerFlags.xyz==uint3(r.instance,r.geometry,r.primitive));
}
bool RtrWorldSignalAgreement(RtrWorldEvidence a,RtrWorldEvidence b){
    const uint mask=RtrWorldDirect|RtrWorldIndirect|RtrWorldSpecular;
    if((a.ownerFlags.w&mask)!=(b.ownerFlags.w&mask)||a.direct.w!=b.direct.w)return false;
    // Geometry agreement alone is not evidence of a continuous shadow. A
    // mixed channel or an unresolved source edge retains the exact worker.
    if(any(abs(a.direct.rgb-b.direct.rgb)>.035*max(1,max(a.direct.rgb,b.direct.rgb))))return false;
    if(any(abs(a.indirect.rgb-b.indirect.rgb)>.045*max(.15,max(a.indirect.rgb,b.indirect.rgb))))return false;
    return !any(abs(a.specular.rgb-b.specular.rgb)>.03*max(.15,max(a.specular.rgb,b.specular.rgb)));
}
RtrWorldEvidence RtrWorldRead(RtrReceiver r,uint2 pixel,bool opaque){
#ifdef RTR_WORLD_TRIAL
    if(WorldTrial()==8)return (RtrWorldEvidence)0;
#endif
    RTR_TIME_BEGIN(lookup,rtrTimingLane)
#ifdef RTR_WORLD_AUDIT
    uint lookupStart=RtrTimingClock();auditRoute=1;AuditSum(60,1);
    auditReason=!opaque?61:62;
    if(!opaque)AuditSum(61,1);else if(all(g.grid.xy==world.view.xy))AuditSum(62,1);else AuditSum(63,1);
    AuditWave(160,opaque);
#endif
    if(opaque&&any(g.grid.xy!=world.view.xy)){
        uint2 cell=RtrWorldCell(pixel);
        uint2 center=RtrWorldCenter(cell);
#ifdef RTR_WORLD_AUDIT
        RTR_TIME_BEGIN(packetTime,rtrTimingLane)
#endif
        RtrWorldEvidence e=t_WorldEvidence[RtrWorldEvidenceIndex(cell)];
        bool extra=false;
        if((e.ownerFlags.w&RtrWorldExtra)!=0&&any(e.ownerFlags.xyz!=uint3(r.instance,r.geometry,r.primitive))){
            e=t_WorldEvidence[RtrWorldEvidenceIndex(cell)+g.grid.x*g.grid.y];
            extra=true;
#ifdef RTR_WORLD_AUDIT
            ++auditEvidence;AuditSum(455,1);
#endif
        }
        bool subset=(e.ownerFlags.w&RtrWorldSubset)!=0;
        bool member=true,edge=false;
        if(subset){
            uint2 lo=RtrWorldCellBegin(cell);
            center=lo+RtrWorldOffset((e.ownerFlags.w>>8)&15u);
            member=((e.ownerFlags.w>>16)&RtrWorldBit(pixel-lo))!=0;
            edge=member&&(e.ownerFlags.w&RtrWorldJoinedEdge)!=0&&all(e.ownerFlags.xy==uint2(r.instance,r.geometry))&&e.ownerFlags.z!=r.primitive;
            // The producer proved connectivity. Recheck the actual local
            // material/coverage at consumption; never infer it from one texel.
            if(member&&any(pixel!=center))member=RtrWorldCanShare(r);
        }
#ifdef RTR_WORLD_AUDIT
        RTR_TIME_END(packetTime,WorldPacket) ++auditEvidence;
        AuditU(32,e.ownerFlags);AuditF(33,e.direct);AuditF(34,e.indirect);AuditF(35,e.specular);AuditF(36,e.support);
        uint why=(e.ownerFlags.w&RtrWorldCurrent)==0?64u:(e.ownerFlags.w&RtrWorldOpaque)==0?65u:
            e.ownerFlags.x!=r.instance?66u:e.ownerFlags.y!=r.geometry?67u:!member||(e.ownerFlags.z!=r.primitive&&!edge)?68u:69u;
        auditReason=why;AuditOne(why);AuditU(28,uint4(center,why,RtrWorldEvidenceIndex(cell)));
        if(any(RtrWorldCell(center)!=cell))AuditSum(14,1);
        AuditWave(166,why==69);
#endif
        if(member&&(edge||RtrWorldOwner(e,r,RtrWorldCurrent|RtrWorldOpaque))){
            if(all(center==pixel)){
#ifdef RTR_WORLD_AUDIT
                if(extra)AuditSum(456,1);
                auditRoute=2;AuditSum(70,1);AuditWork(155);
                if(rtrTimingLane)AuditSum(156,RtrTimingClock()-lookupStart);
#endif
                RTR_TIME_END(lookup,WorldCenterHit)
                return e;
            }
            // This pixel has the same proven opaque triangle across its cell.
            // Break sharing on changed shading/baseline or incompatible adjacent
            // lighting. No texture/motion/visibility data survive another frame.
            float2 baseline=float2(e.indirect.w,e.specular.w);
            float3 centerDirection=RtrCameraDirection(RtrWorldLightingPosition(center));
            float denominator=dot(centerDirection,r.geometricNormal);
            float centerDistance=dot(r.position-g.cameraNear.xyz,r.geometricNormal)/denominator;
            float3 shift=r.position-(g.cameraNear.xyz+centerDirection*centerDistance);
#ifdef RTR_WORLD_AUDIT
            uint fail=uint((e.ownerFlags.w&RtrWorldSupport)==0)|(uint(!(centerDistance>0))<<1)|
                (uint(!(length(shift)<=e.support.w))<<2)|(uint(!(dot(e.support.xyz,r.normal)>.99999))<<3)|
                (uint(!(abs(baseline.x-r.baseline.x)<.008))<<4)|(uint(!(abs(baseline.y-r.baseline.y)<.008))<<5);
            AuditU(29,uint4(fail,asuint(denominator),asuint(centerDistance),asuint(length(shift))));
            AuditF(30,float4(dot(e.support.xyz,r.normal),abs(baseline-r.baseline),e.support.w));AuditF(31,float4(shift,0));
            if(fail!=0){auditReason=71+firstbitlow(fail);AuditOne(auditReason);}
            if((fail&1)==0){[unroll]for(uint b=1;b<6;b++)AuditSum(80+b,(fail>>b)&1u);}
            AuditWave(172,fail==0);
#endif
            if((e.ownerFlags.w&RtrWorldSupport)!=0&&centerDistance>0&&length(shift)<=e.support.w&&
                dot(e.support.xyz,r.normal)>.99999&&all(abs(baseline-r.baseline)<.008)){
                if(subset){
                    // Partial footprints cannot serve as interpolation bridges.
                    // Keep the native display pixel's material, depth and ID.
                    e.ownerFlags.z=r.primitive;
#ifdef RTR_WORLD_AUDIT
                    auditRoute=3;AuditSum(77,1);AuditSum(457,uint(!extra));AuditSum(458,uint(extra));if(edge)AuditSum(459,1);
#endif
                    RTR_TIME_END(lookup,WorldSupportHit)
                    return e;
                }
#ifdef RTR_WORLD_AUDIT
                RTR_TIME_BEGIN(neighborTime,rtrTimingLane) ++auditEvidence;
#endif
                int2 nearCell=int2(cell)+int2(sign(int2(pixel)-int2(center)));
                nearCell=clamp(nearCell,int2(0,0),int2(g.grid.xy)-1);
                RtrWorldEvidence n=t_WorldEvidence[RtrWorldEvidenceIndex(uint2(nearCell))];
                // A diagonal must not bridge a hole between two isolated cells.
                bool connected=nearCell.x==int(cell.x)||nearCell.y==int(cell.y);
                if(!connected){
#ifdef RTR_WORLD_AUDIT
                    AuditSum(389,1);
#endif
                    uint4 link=t_WorldEvidence[RtrWorldEvidenceIndex(uint2(nearCell.x,cell.y))].ownerFlags;
                    connected=all(link.xyz==e.ownerFlags.xyz)&&(link.w&(RtrWorldSupport|RtrWorldSubset))==RtrWorldSupport;
                }
                bool same=connected&&(n.ownerFlags.w&RtrWorldSubset)==0&&RtrWorldOwner(n,r,RtrWorldCurrent|RtrWorldSupport|RtrWorldOpaque)&&RtrWorldSignalAgreement(e,n);
                float weight=saturate(length(float2(pixel)-float2(center))/
                    max(1,length(float2(RtrWorldCenter(uint2(nearCell)))-float2(center))));
#ifdef RTR_WORLD_AUDIT
                auditRoute=same?4:3;AuditSum(77,1);AuditSum(78,uint(same));
                RTR_TIME_END(neighborTime,WorldNeighbor)
                if(!RtrWorldOwner(n,r,RtrWorldCurrent|RtrWorldSupport|RtrWorldOpaque))AuditSum(79,1);
                else if(!same)AuditSum(80,1);
                AuditU(37,uint4(nearCell,asuint(weight),uint(same)));AuditU(38,n.ownerFlags);
                AuditF(39,float4(max(abs(e.direct.r-n.direct.r),max(abs(e.direct.g-n.direct.g),abs(e.direct.b-n.direct.b))),
                    length(e.indirect.xyz-n.indirect.xyz),length(e.specular.xyz-n.specular.xyz),n.direct.w));
#endif
                if(same){
                    e.direct.rgb=lerp(e.direct.rgb,n.direct.rgb,weight);
                    e.indirect.rgb=lerp(e.indirect.rgb,n.indirect.rgb,weight);
                    e.specular.rgb=lerp(e.specular.rgb,n.specular.rgb,weight);
                }
                // An incompatible *neighbor* does not invalidate a confirmed
                // footprint integral. Keep this cell's own low-frequency value.
                RTR_TIME_END(lookup,WorldSupportHit)
                return e;
            }
        }
    }
#ifdef RTR_WORLD_AUDIT
    AuditSum(86,1);AuditWork(157);if(rtrTimingLane)AuditSum(158,RtrTimingClock()-lookupStart);
#endif
#ifdef RTR_WORLD_TRIAL
    if(WorldTrial()==2)return (RtrWorldEvidence)0;
#endif
    return RtrWorldEvaluate(r,pixel,true);
}

bool RtrWorldNextList(uint head,RtrWorldLayer opaque,RtrWorldLayer previous,bool hasPrevious,out RtrWorldLayer next){
    next=(RtrWorldLayer)0;bool found=false;
    uint count,stride;t_WorldLayers.GetDimensions(count,stride);
    // Bound memory reads by allocated node count, not by a layer quota.
    [loop]for(uint k=0;head<count&&k<count;k++){
#ifdef RTR_WORLD_AUDIT
        AuditWork(159);
#endif
        RtrWorldLayer candidate=t_WorldLayers[head];head=candidate.next;
        if(candidate.coverage<=0||candidate.ids.x==RtrWorldNull)continue;
        if(opaque.ids.x!=RtrWorldNull&&candidate.ids.w<opaque.ids.w)continue;
        if(hasPrevious&&!RtrWorldLater(candidate,previous))continue;
        if(!found||RtrWorldLater(next,candidate)){next=candidate;found=true;}
    }
    return found;
}

bool RtrWorldNextRay(float3 direction,RtrWorldLayer opaque,RtrWorldLayer previous,bool hasPrevious,out RtrWorldLayer next){
    next=(RtrWorldLayer)0;bool found=false;
    uint rows,stride;t_WorldDrawMask.GetDimensions(rows,stride);
    RayDesc ray;ray.Origin=g.cameraNear.xyz;ray.Direction=direction;ray.TMin=0;ray.TMax=1e20;
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE|RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
    q.TraceRayInline(t_Scene,0,0xff,ray);
    [loop]while(q.Proceed()){
        uint3 id=uint3(q.CandidateInstanceIndex(),q.CandidateGeometryIndex(),q.CandidatePrimitiveIndex());
        if(id.x>=rows||all(id==opaque.ids.xyz))continue;
        const uint mask=t_WorldDrawMask[id.x];
        if((mask&1u)==0||((mask&2u)!=0&&!q.CandidateTriangleFrontFace()))continue;
        const float4 clip=RtrWorldClip(ray.Origin+q.CandidateTriangleRayT()*direction);
        if(clip.w<=0||clip.z<0||clip.z>clip.w)continue;
        float depth=clip.z/clip.w;
        // The opaque hardware winner stays authoritative. No list loss may
        // cause a transparent ray to borrow radiance from its rear side.
        if(opaque.ids.x!=RtrWorldNull&&depth<asfloat(opaque.ids.w))continue;
        RtrWorldLayer candidate;candidate.ids=uint4(id,asuint(depth));
        candidate.bary=q.CandidateTriangleBarycentrics();candidate.next=RtrWorldNull;
        if(hasPrevious&&!RtrWorldLater(candidate,previous))continue;
        if(found&&!RtrWorldLater(next,candidate))continue;
        bool solid;
        candidate.coverage=RtrWorldCoverage(id.x,id.y,id.z,candidate.bary,mask,solid);
        if(candidate.coverage>0&&!solid){next=candidate;found=true;}
    }
    return found;
}

bool RtrWorldOpticalHit(RtrReceiver r,float3 direction,out RtrOpticalHit hit){
    hit=(RtrOpticalHit)0;
    if((uint(t_InstanceAttributes[r.instance].rolesVisibility.x)&RtrMediumRole)==0)return false;
    const uint surface=RtrSurfaceIndex(t_GeometryBaselines[t_Instances[r.instance].firstGeometryIndex+r.geometry],r.primitive);
    if(surface==0||t_SurfaceMaterials[surface-1].mediumPriorityPlusOne==0)return false;
    hit.instance=r.instance;hit.geometry=r.geometry;hit.primitive=r.primitive;hit.surface=surface;
    hit.barycentrics=r.barycentrics;hit.distance=r.distance;
    hit.entering=dot(RtrOpticalOutward(hit.instance,hit.geometry,hit.primitive),direction)<0;
    return RtrWorldInverse(hit.instance,hit.worldToObject);
}

float3 RtrWorldFluxAt(uint2 pixel,uint3 owner){
    uint2 cell=RtrWorldCell(pixel);uint2 size;t_WorldFlux.GetDimensions(size.x,size.y);
    if(any(cell>=size)||any(t_WorldIds[RtrWorldCenter(cell)].xyz!=owner))return 0;
    return t_WorldFlux[cell].rgb;
}

bool RtrWorldFallback(RtrWorldLayer visible,float3 direction,out RtrReceiver receiver){
    // A missing barycentric/transform witness permits a complete query, not
    // permission to replace the raster owner with an RT-only proxy.
    if(!RtrTrace(g.cameraNear.xyz,direction,1e20,RtrReceiverRole,receiver))return false;
    return all(uint3(receiver.instance,receiver.geometry,receiver.primitive)==visible.ids.xyz);
}

// Partition on a cheap prediction only. Each ticket is a pixel index, never a
// receiver or a color. The actual owner, layer and support tests still run at
// the destination pixel, so a bad prediction only costs scheduling efficiency.
groupshared uint rtrTilePixels[64];
groupshared uint rtrTileHeads[2];
uint2 RtrWorldOrder(uint2 pixel,uint lane){
    if(lane<2)rtrTileHeads[lane]=0;
    bool cheap=false;
    if(all(pixel<world.view.xy)&&t_WorldHeads[pixel]==RtrWorldNull){
        uint2 cell=RtrWorldCell(pixel);
        uint4 flags=t_WorldEvidence[RtrWorldEvidenceIndex(cell)].ownerFlags;
        cheap=(flags.w&RtrWorldSupport)!=0||all(pixel==RtrWorldCenter(cell));
    }
    GroupMemoryBarrierWithGroupSync();
    uint count=WaveActiveCountBits(cheap),active=WaveActiveCountBits(true);
    uint before=WavePrefixCountBits(cheap),rank=WavePrefixCountBits(true);
    uint first=0,last=0;
    if(WaveIsFirstLane()){
        InterlockedAdd(rtrTileHeads[0],count,first);
        InterlockedAdd(rtrTileHeads[1],active-count,last);
    }
    first=WaveReadLaneFirst(first);last=WaveReadLaneFirst(last);
    uint dst=cheap?first+before:64-last-(active-count)+rank-before;
    rtrTilePixels[dst]=lane;
    GroupMemoryBarrierWithGroupSync();
    uint src=rtrTilePixels[lane];
    return (pixel&~7u)+uint2(src%8,src/8);
}

[numthreads(8,8,1)]
void main(uint2 pixel:SV_DispatchThreadID,uint lane:SV_GroupIndex){
#ifdef RTR_WORLD_AUDIT
    uint orderStart=RtrTimingClock();
#endif
#ifdef RTR_WORLD_TRIAL
    if(WorldTrial()==9){
        if(all(pixel<world.view.xy)){
            uint4 owner=t_WorldIds[pixel];u_WorldColor[pixel]=float4(0,0,0,owner.x!=RtrWorldNull);
            u_WorldDepth[pixel]=owner.x==RtrWorldNull?0:asfloat(owner.w);
        }
        return;
    }
    // H never dispatches the grid producer, so there are no ordering flags to read.
    if(WorldTrial()!=8 && WorldTrial()!=11)
#endif
    if(any(g.grid.xy!=world.view.xy))pixel=RtrWorldOrder(pixel,lane);
    if(any(pixel>=world.view.xy))return;
#ifdef RTR_INTERNAL_GPU_TIMING
    RtrTimingSelect(pixel/8,(pixel.y%8)*8+pixel.x%8);
#ifdef RTR_WORLD_AUDIT
    if(rtrTimingLane)RtrTimingEnd(WorldTileOrder,orderStart);
#endif
    RTR_TIME_BEGIN(pair,rtrTimingLane) RTR_TIME_END(pair,WorldClockPair)
#endif
    RTR_TIME_BEGIN(total,rtrTimingLane)
    const float3 direction=RtrCameraDirection(RtrWorldLightingPosition(pixel));
    const RtrWorldLayer opaque=RtrWorldOpaqueLayer(pixel);
    const uint head=t_WorldHeads[pixel];
#ifdef RTR_WORLD_AUDIT
    AuditStart(pixel,world.view.xy,world.view.z);AuditU(10,uint4(RtrWorldCenter(RtrWorldCell(pixel)),world.view.w,head));
    auditHasLayer=head!=RtrWorldNull;
    AuditU(56,uint4(world.view.xy,pixel));AuditU(57,opaque.ids);
    AuditWave(178,head!=RtrWorldNull);if(head==RtrWorldOverflow)AuditSum(87,1);
    if(head!=RtrWorldNull)AuditSum(88,1);
#endif
    RtrWorldLayer previous=(RtrWorldLayer)0;
    bool hasPrevious=false,hasDepth=false;
    float transmittance=1,depth=0;
    float3 color=0;
    float3 immersedTransmission=1;
    const bool opticalEnabled=(g.grid.z&64u)!=0;
    const bool immersed=opticalEnabled&&g.cameraMediumSlots.x!=0&&g.cameraMediumSlots.x!=RtrWorldNull;
#ifdef RTR_WORLD_TRIAL
    // J and O compare exactly the same opaque subset. J removes the complex
    // code at compile time; O retains it in the ordinary trial executable.
    if((WorldTrial()==10||WorldTrial()==15)&&(immersed||head!=RtrWorldNull)){
        u_WorldColor[pixel]=0;u_WorldDepth[pixel]=0;return;
    }
#endif
#ifdef RTR_TRIAL_OPAQUE
    RtrReceiver simple;
    if(opaque.ids.x!=RtrWorldNull&&(RtrWorldLoad(opaque,direction,simple)||RtrWorldFallback(opaque,direction,simple))){
        RtrWorldEvidence e=RtrWorldRead(simple,pixel,true);
        u_WorldColor[pixel]=float4(RtrWorldColorOf(simple,e,RtrWorldFluxAt(pixel,opaque.ids.xyz)),1);
        u_WorldDepth[pixel]=asfloat(opaque.ids.w);
    }else{u_WorldColor[pixel]=0;u_WorldDepth[pixel]=0;}
    return;
#else
    // DXIL inlines the entire receiver and dielectric integrators. Keep one
    // call site of each, including for a submerged camera and a solid-only ray.
    bool cameraSegment=immersed;
    [loop]while(transmittance>0){
        RtrWorldLayer layer=opaque;
        bool partial=false;
        if(head!=RtrWorldNull){
            RTR_TIME_BEGIN(layers,rtrTimingLane)
            if(head==RtrWorldOverflow)partial=RtrWorldNextRay(direction,opaque,previous,hasPrevious,layer);
            else partial=RtrWorldNextList(head,opaque,previous,hasPrevious,layer);
            RTR_TIME_END(layers,WorldLayerSearch)
            if(!partial)layer=opaque;
        }
        if(!cameraSegment&&layer.ids.x==RtrWorldNull)break;
#ifdef RTR_WORLD_AUDIT
        ++auditLayer;AuditSum(89,1);if(partial)AuditSum(90,1);
#endif
        RtrReceiver r;
        RtrWorldLayer source=layer;
        if(cameraSegment)source=opaque;
        RTR_TIME_BEGIN(loadWorld,rtrTimingLane)
        bool valid=RtrWorldLoad(source,direction,r);
        RTR_TIME_END(loadWorld,WorldLoad)
        if(!cameraSegment&&!valid){
            RTR_TIME_BEGIN(recover,rtrTimingLane)
            valid=RtrWorldFallback(source,direction,r);
#ifdef RTR_WORLD_AUDIT
            AuditSum(91,1);if(!valid)AuditSum(92,1);
#endif
            RTR_TIME_END(recover,WorldRecovery)
        }
        RtrOpticalHit hit=(RtrOpticalHit)0;
        bool trace=cameraSegment,direct=false;
        if(cameraSegment){
            if(valid){
                hit.instance=r.instance;hit.geometry=r.geometry;hit.primitive=r.primitive;
                hit.barycentrics=r.barycentrics;hit.distance=r.distance;
                direct=RtrWorldInverse(r.instance,hit.worldToObject);
            }
        }else if(valid){
            if(!hasDepth){depth=asfloat(layer.ids.w);hasDepth=true;}
            if(opticalEnabled&&!immersed&&head!=RtrWorldNull){
                trace=RtrWorldOpticalHit(r,direction,hit);
                if(!trace&&uint(t_InstanceAttributes[r.instance].rolesVisibility.x)==256u){
                    // Display-only water uses a different mesh row from its volume.
                    RayDesc aperture;aperture.Origin=g.cameraNear.xyz;aperture.Direction=direction;
                    const float tolerance=RtrOpticalContactTolerance(r.distance);
                    aperture.TMin=max(g.gi.z,r.distance-tolerance);
                    aperture.TMax=r.distance+tolerance;
                    trace=RtrFirstMedium(aperture,hit)&&hit.surface!=0&&t_SurfaceMaterials[hit.surface-1].mediumPriorityPlusOne!=0;
                }
                direct=trace;
            }
        }
#ifdef RTR_WORLD_AUDIT
        AuditWave(184,trace);
#endif
        if(trace){
#ifdef RTR_WORLD_AUDIT
            AuditSum(93,1);
#endif
            RTR_TIME_BEGIN(optics,rtrTimingLane)
#ifdef RTR_WORLD_AUDIT
            auditKind=5;
#endif
            float4 signal=RtrTraceDielectric(pixel,world.view.xy,0,hit,direct,-1);
#ifdef RTR_WORLD_AUDIT
            auditKind=0;
#endif
            RTR_TIME_END(optics,WorldOptical)
            if(cameraSegment){
                if(signal.a>0){
                    u_WorldColor[pixel]=float4(RtrWorldFinite(signal.rgb,0),1);
                    u_WorldDepth[pixel]=layer.ids.x!=RtrWorldNull?asfloat(layer.ids.w):0;
#ifdef RTR_WORLD_AUDIT
                    AuditFinish(float4(RtrWorldFinite(signal.rgb,0),1),layer.ids.x!=RtrWorldNull?asfloat(layer.ids.w):0);
#endif
                    RTR_TIME_END(total,WorldTotal)
                    return;
                }
                if(signal.a<0)immersedTransmission=saturate(signal.rgb);
                cameraSegment=false;
                continue;
            }
            if(signal.a>0){
                const float covered=saturate(layer.coverage);
                color+=transmittance*covered*RtrWorldFinite(signal.rgb,0);
                transmittance*=1-covered;
                previous=layer;hasPrevious=true;
                continue;
            }
        }
        if(valid){
            float alpha=saturate(layer.coverage);
            float passed=1-alpha;
            if(partial)passed+=alpha*saturate(r.transmission);
            RTR_TIME_BEGIN(readWorld,rtrTimingLane)
            RtrWorldEvidence evidence=RtrWorldRead(r,pixel,!partial&&head==RtrWorldNull);
            RTR_TIME_END(readWorld,WorldRead)
#ifdef RTR_WORLD_AUDIT
            AuditWave(198,auditRoute==1);AuditWave(204,auditRoute==2);AuditWave(210,auditRoute>=3);
            AuditU(58,uint4(evidence.ownerFlags.xyz,evidence.ownerFlags.w));
#endif
            RTR_TIME_BEGIN(compose,rtrTimingLane)
#ifdef RTR_WORLD_AUDIT
            RTR_TIME_BEGIN(fluxTime,rtrTimingLane)
#endif
            float3 flux=partial?0:RtrWorldFluxAt(pixel,uint3(r.instance,r.geometry,r.primitive));
#ifdef RTR_WORLD_AUDIT
            RTR_TIME_END(fluxTime,WorldFlux)
            if(!partial)AuditSum(390,1);
            if(any(flux>0)){
                auditHasFlux=true;AuditSum(391,1);
                float3 fd=abs(RtrWorldColorOf(r,evidence,flux)-RtrWorldColorOf(r,evidence,0))*immersedTransmission*(transmittance*alpha);
                float peakFlux=max(fd.r,max(fd.g,fd.b));AuditOne(392+(peakFlux==0?0u:peakFlux<.001?1u:peakFlux<.01?2u:3u));
            }
            AuditF(59,float4(flux,transmittance*alpha));
            // Compare using this receiver's own material and flux. The shadow
            // result is never substituted into the displayed color or depth.
            if(auditRoute==1&&!partial&&head==RtrWorldNull&&any(g.grid.xy!=world.view.xy)){
                RtrWorldEvidence refPacket=t_WorldEvidence[RtrWorldEvidenceIndex(RtrWorldCell(pixel))];
                if(RtrWorldOwner(refPacket,r,RtrWorldCurrent|RtrWorldOpaque)){
                    if((refPacket.ownerFlags.w&7u)!=(evidence.ownerFlags.w&7u))AuditSum(94,1);
                    else{
                        float3 actual=RtrWorldColorOf(r,evidence,flux),proxy=RtrWorldColorOf(r,refPacket,flux);
                        float3 delta=abs(actual-proxy)*immersedTransmission*(transmittance*alpha);
                        float error=max(delta.x,max(delta.y,delta.z));
                        AuditSum(95,1);AuditF(37,float4(actual,error));AuditF(38,float4(proxy,refPacket.direct.w));AuditF(39,float4(delta,evidence.direct.w));
                        AuditOne(216+(!isfinite(error)?7u:error==0?0u:error<.001?1u:error<.004?2u:error<.01?3u:error<.03?4u:error<.1?5u:6u));
                    }
                }
            }
#endif
            color+=transmittance*alpha*RtrWorldColorOf(r,evidence,flux)*immersedTransmission;
            transmittance*=passed;
            RTR_TIME_END(compose,WorldCompose)
        }
        if(!partial)break;
        previous=layer;hasPrevious=true;
    }
#ifdef RTR_WORLD_AUDIT
    RTR_TIME_BEGIN(storeTime,rtrTimingLane)
#endif
    u_WorldColor[pixel]=float4(RtrWorldFinite(color,0),1-transmittance);
    u_WorldDepth[pixel]=depth;
#ifdef RTR_WORLD_AUDIT
    RTR_TIME_END(storeTime,WorldOutput)
    AuditFinish(float4(RtrWorldFinite(color,0),1-transmittance),depth);
#endif
    RTR_TIME_END(total,WorldTotal)
#endif
}
