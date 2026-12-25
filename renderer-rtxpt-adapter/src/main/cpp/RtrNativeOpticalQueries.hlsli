#ifndef RTR_NATIVE_OPTICAL_QUERIES_HLSLI
#define RTR_NATIVE_OPTICAL_QUERIES_HLSLI

// Geometry and coincident-boundary traversal shared by optical transport passes.
#define RTR_DIELECTRIC_NATIVE_FRESNEL_INCLUDED
#include "RtrDielectricTransport.hlsli"

static const uint RtrMediumRole = 32u;
static const uint RtrReceiverRole = 1u;
static const uint RtrOpticalBlockerRole = 2u;
// Secondary optical rays start on a closed interface. Preserve nearby receivers
// and reject the generating triangle in the query instead of using the GI bias.
static const float RtrOpticalContinuationMin = 2e-5f;
static const uint RtrNoPreviousBoundary = 0xffffffffu;

struct RtrOpticalHit {
    uint instance, geometry, primitive, surface;
    float distance;
    float2 barycentrics;
    bool entering,blocked;
    float3x4 worldToObject;
};

bool RtrOpticalAcceptTerminal(uint instance,uint geometry,uint primitive,float2 barycentrics,bool frontFace,uint roles)
{
    uint surfaceRoles=roles&RtrSecondarySurfaces;
    if((surfaceRoles&RtrReceiverRole)!=0&&RtrAcceptCandidate(instance,geometry,primitive,barycentrics,frontFace,surfaceRoles))
        return true;
    if((roles&RtrOpticalBlockerRole)==0)return false;
    RtrInstance attributes=t_InstanceAttributes[instance];
    uint flags=uint(attributes.rolesVisibility.x);
    if((flags&RtrOpticalBlockerRole)==0||((flags&16u)==0&&!frontFace))return false;
    uint index=t_Instances[instance].firstGeometryIndex+geometry;
    GeometryData geom=t_Geometry[index];
    RtrGeometryAttributes mapping=t_GeometryBaselines[index];
    float ior;uint alphaTestSource;
    MaterialConstants material=RtrMaterial(geom,primitive,mapping,ior,alphaTestSource);
    float3 transmission;bool opaque;
    if(!RtrAcceptCandidateSurface(attributes,primitive,barycentrics,RtrOpticalBlockerRole,
        geom,mapping,material,alphaTestSource,1,0,0,transmission,opaque))return false;
    // A transmissive shadow proxy can share the boundary of a closed volume.
    // It must not terminate the ray or apply that boundary's transmission twice.
    return opaque||!any(transmission>0);
}

bool RtrFindOpticalHit(RayDesc ray,uint roles,out RtrOpticalHit hit,
    uint3 previousBoundary=uint3(RtrNoPreviousBoundary,0,0),bool reverseTerminalFacing=false)
{
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
    q.TraceRayInline(t_Scene,RAY_FLAG_NONE,RtrQueryMask(roles),ray);
    while(q.Proceed()){
        uint instance=q.CandidateInstanceIndex();
        uint instanceRoles=uint(t_InstanceAttributes[instance].rolesVisibility.x);
        if((instanceRoles&roles&RtrMediumRole)!=0){
            if(instance!=previousBoundary.x||q.CandidateGeometryIndex()!=previousBoundary.y||
                q.CandidatePrimitiveIndex()!=previousBoundary.z)q.CommitNonOpaqueTriangleHit();
        }else if(
            RtrOpticalAcceptTerminal(instance,q.CandidateGeometryIndex(),q.CandidatePrimitiveIndex(),
                q.CandidateTriangleBarycentrics(),q.CandidateTriangleFrontFace()!=reverseTerminalFacing,roles))
            q.CommitNonOpaqueTriangleHit();
    }
    hit=(RtrOpticalHit)0;
    if(q.CommittedStatus()!=COMMITTED_TRIANGLE_HIT)return false;
    hit.instance=q.CommittedInstanceIndex();hit.geometry=q.CommittedGeometryIndex();hit.primitive=q.CommittedPrimitiveIndex();
    hit.distance=q.CommittedRayT();hit.barycentrics=q.CommittedTriangleBarycentrics();hit.worldToObject=q.CommittedWorldToObject3x4();
    if((uint(t_InstanceAttributes[hit.instance].rolesVisibility.x)&RtrMediumRole)!=0){
        uint geometry=t_Instances[hit.instance].firstGeometryIndex+hit.geometry;
        hit.surface=RtrSurfaceIndex(t_GeometryBaselines[geometry],hit.primitive);
    }else if((roles&RtrOpticalBlockerRole)!=0)
        hit.blocked=!RtrAcceptCandidate(hit.instance,hit.geometry,hit.primitive,hit.barycentrics,
            q.CommittedTriangleFrontFace()!=reverseTerminalFacing,RtrReceiverRole);
    return true;
}

// The exterior primary ray has no previous boundary. If the TLAS separates
// media, every triangle in this mask is a boundary, so hardware can select
// the nearest one without returning each candidate to the shader.
bool RtrFirstMedium(RayDesc ray,out RtrOpticalHit hit){
    if((g.publication.w&64u)==0)return RtrFindOpticalHit(ray,RtrMediumRole,hit);
    RayQuery<RAY_FLAG_FORCE_OPAQUE|RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
    q.TraceRayInline(t_Scene,0,RtrMediumRole,ray);while(q.Proceed()){}
    hit=(RtrOpticalHit)0;if(q.CommittedStatus()!=COMMITTED_TRIANGLE_HIT)return false;
    hit.instance=q.CommittedInstanceIndex();hit.geometry=q.CommittedGeometryIndex();hit.primitive=q.CommittedPrimitiveIndex();
    hit.distance=q.CommittedRayT();hit.barycentrics=q.CommittedTriangleBarycentrics();hit.worldToObject=q.CommittedWorldToObject3x4();
    hit.surface=RtrSurfaceIndex(t_GeometryBaselines[t_Instances[hit.instance].firstGeometryIndex+hit.geometry],hit.primitive);
    return true;
}

// Only existence is consumed here. Keep exactly the same facing, opacity and
// cutout test as the nearest-receiver query, but stop at the first match.
bool RtrHasOpticalReceiver(RayDesc ray){
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE|RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES|RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(t_Scene,0,RtrQueryMask(RtrReceiverRole),ray);
    while(q.Proceed())if(RtrAcceptCandidate(q.CandidateInstanceIndex(),q.CandidateGeometryIndex(),q.CandidatePrimitiveIndex(),
            q.CandidateTriangleBarycentrics(),q.CandidateTriangleFrontFace(),RtrReceiverRole))q.CommitNonOpaqueTriangleHit();
    return q.CommittedStatus()==COMMITTED_TRIANGLE_HIT;
}

float3 RtrOpticalOutward(uint instance,uint geometry,uint primitive)
{
    InstanceData data=t_Instances[instance];
    GeometryData geom=t_Geometry[data.firstGeometryIndex+geometry];
    ByteAddressBuffer indices=t_Buffers[NonUniformResourceIndex(geom.indexBufferIndex)];
    ByteAddressBuffer vertices=t_Buffers[NonUniformResourceIndex(geom.vertexBufferIndex)];
    uint3 tri=indices.Load3(geom.indexOffset+primitive*12);
    float3 a=RtrPosition(vertices,geom,tri.x);
    return normalize(cross(mul((float3x3)data.transform,RtrPosition(vertices,geom,tri.y)-a),
                           mul((float3x3)data.transform,RtrPosition(vertices,geom,tri.z)-a)));
}

uint RtrOpticalVolumeSurface(uint instance)
{
    return RtrSurfaceIndex(t_GeometryBaselines[t_Instances[instance].firstGeometryIndex],0);
}

RtrDielectricBoundary RtrOpticalBoundary(uint surface,uint instance)
{
    RtrSurfaceMaterial material=t_SurfaceMaterials[surface-1];
    RtrDielectricBoundary boundary;
    boundary.medium.absorption=material.extinction;boundary.medium.ior=material.indexOfRefraction;
    boundary.priority=(material.mediumPriorityPlusOne&0xffu)-1;
    // One homogeneous volume may have several surface materials. Use its
    // canonical row for tie-breaking and for matching entry, exit and camera seed.
    boundary.materialId=RtrOpticalVolumeSurface(instance);boundary.volumeId=instance;
    return boundary;
}

struct RtrOpticalEvent {
    uint2 entries[RTR_DIELECTRIC_CAPACITY],exits[RTR_DIELECTRIC_CAPACITY];
    uint entryCount,exitCount;
};

bool RtrUnpairedContinuation(uint surface,RtrOpticalEvent event)
{
    return (event.entryCount==0||event.exitCount==0)&&
        (t_SurfaceMaterials[surface-1].mediumPriorityPlusOne&0x100u)!=0;
}

bool RtrOpticalAppend(inout uint2 sides[RTR_DIELECTRIC_CAPACITY],inout uint count,uint2 side)
{
    [loop]for(uint i=0;i<count;++i)if(all(sides[i]==side))return true;
    if(count==RTR_DIELECTRIC_CAPACITY)return false;
    sides[count++]=side;
    return true;
}

float RtrOpticalContactTolerance(float distance)
{
    return max(2e-5,distance*1.9073486e-6);
}

// Every coincident cap belongs to the same interface. A receiver in that
// contact takes precedence: transport ends in the incident medium rather than
// crossing a topology-only cap into a zero-thickness gap behind the receiver.
bool RtrOpticalGather(RayDesc ray,RtrOpticalHit hit,uint terminalRoles,
    out RtrOpticalEvent event,out RtrOpticalHit contact,bool preserveRayOrigin=false,bool reverseTerminalFacing=false)
{
    event=(RtrOpticalEvent)0;
    contact=(RtrOpticalHit)0;
    if(hit.entering)event.entries[event.entryCount++]=uint2(hit.surface,hit.instance);
    else event.exits[event.exitCount++]=uint2(hit.surface,hit.instance);
    float tolerance=RtrOpticalContactTolerance(hit.distance);
    float start=max(ray.TMin,hit.distance-tolerance);
    ray.TMax=min(ray.TMax,hit.distance+tolerance);
    float originShift=0;
    if(preserveRayOrigin){
        // Keep the same object-space ray as the primary query. Rebasing can
        // round the origin onto (or past) the coincident boundary at large
        // world coordinates, losing the other side of a closed volume seam.
        ray.TMin=start;
    }else{
        // Long light rays use a short local interval for instance transforms.
        originShift=start;
        ray.Origin+=originShift*ray.Direction;
        ray.TMin=0;ray.TMax-=originShift;
    }
    RayQuery<RAY_FLAG_FORCE_NON_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
    q.TraceRayInline(t_Scene,RAY_FLAG_NONE,RtrQueryMask(RtrMediumRole|terminalRoles),ray);
    bool valid=true;
    while(q.Proceed()){
        uint instance=q.CandidateInstanceIndex();
        uint roles=uint(t_InstanceAttributes[instance].rolesVisibility.x);
        if((roles&RtrMediumRole)==0){
            if(terminalRoles!=0&&
                RtrOpticalAcceptTerminal(instance,q.CandidateGeometryIndex(),
                q.CandidatePrimitiveIndex(),q.CandidateTriangleBarycentrics(),q.CandidateTriangleFrontFace()!=reverseTerminalFacing,terminalRoles))
                q.CommitNonOpaqueTriangleHit();
            continue;
        }
        if(instance==hit.instance||!valid)continue;
        uint geometry=q.CandidateGeometryIndex(),primitive=q.CandidatePrimitiveIndex();
        uint surface=RtrSurfaceIndex(t_GeometryBaselines[t_Instances[instance].firstGeometryIndex+geometry],primitive);
        if(surface==0||t_SurfaceMaterials[surface-1].mediumPriorityPlusOne==0)continue;
        const float3 outward=RtrOpticalOutward(instance,geometry,primitive);
        const bool entering=dot(outward,ray.Direction)<0;
        if(entering){
            valid=RtrOpticalAppend(event.entries,event.entryCount,uint2(surface,instance));
        }else valid=RtrOpticalAppend(event.exits,event.exitCount,uint2(surface,instance));
    }
    if(q.CommittedStatus()!=COMMITTED_TRIANGLE_HIT)return valid;
    contact.instance=q.CommittedInstanceIndex();contact.geometry=q.CommittedGeometryIndex();contact.primitive=q.CommittedPrimitiveIndex();
    contact.distance=originShift+q.CommittedRayT();contact.barycentrics=q.CommittedTriangleBarycentrics();
    contact.worldToObject=q.CommittedWorldToObject3x4();
    if((terminalRoles&RtrOpticalBlockerRole)!=0)
        contact.blocked=!RtrAcceptCandidate(contact.instance,contact.geometry,contact.primitive,contact.barycentrics,
            q.CommittedTriangleFrontFace()!=reverseTerminalFacing,RtrReceiverRole);
    return true;
}

bool RtrOpticalApply(inout RtrDielectricStack stack,uint2 side,bool entering)
{
    RtrDielectricBoundary boundary=RtrOpticalBoundary(side.x,side.y);
    RtrDielectricTransition change=RtrDielectricPrepareTransition(stack,boundary,entering);
    if(change.status!=RTR_DIELECTRIC_READY)return false;
    RtrDielectricCommitCrossing(stack,boundary,change);
    return true;
}

bool RtrOpticalCross(RtrDielectricStack incident,RtrOpticalEvent event,out RtrDielectricStack transmitted)
{
    transmitted=incident;
    // A lone interface has no priority or coincidence to sort. A volume's
    // canonical surface is a function of its instance, including mixed face materials.
    if(event.entryCount==0 && event.exitCount==1 && incident.count==1){
        if(incident.entries[0].volumeId!=event.exits[0].y)return false;
        transmitted.count=0;return true;
    }
    if(event.entryCount==1 && event.exitCount==0 && incident.count==0){
        uint2 side=event.entries[0];
        transmitted.entries[0]=RtrOpticalBoundary(side.x,side.y);
        transmitted.count=1;return true;
    }
    [loop]for(uint i=0;i<event.exitCount;++i)
        if(!RtrOpticalApply(transmitted,event.exits[i],false))return false;
    [loop]for(uint i=0;i<event.entryCount;++i)
        if(!RtrOpticalApply(transmitted,event.entries[i],true))return false;
    return true;
}

#endif
