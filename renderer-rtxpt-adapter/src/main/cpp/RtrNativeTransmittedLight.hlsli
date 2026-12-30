#ifndef RTR_NATIVE_TRANSMITTED_LIGHT_HLSLI
#define RTR_NATIVE_TRANSMITTED_LIGHT_HLSLI

#include "RtrNativeOpticalQueries.hlsli"
#ifdef RTR_AUDIT_FLUX
static uint fluxTraceReason=0,fluxCrossings=0,fluxReflections=0;
static uint4 fluxFirst=0;
#define RTR_FLUX_EXIT(code) {fluxTraceReason=code;return false;}
#else
#define RTR_FLUX_EXIT(code) return false
#endif

// Trace the transmitted branch of an emitted flux sample. Unlike camera
// radiance, flux already represents the sample's projected area, so a crossing
// multiplies it by the Fresnel power fraction, not by a radiance eta squared.
// A reflected branch is excluded here except at total internal reflection.
bool RtrTraceTransmittedLight(RayDesc ray,RtrDielectricStack stack,uint terminalRoles,out RtrOpticalHit receiver,out float3 position,
    out float3 incidentDirection,out float3 powerFraction,out bool straight,out float3 planarEntry,
    bool classifyStraight,bool requireStraight)
{
    static const uint MaxInterfaces=24u;
    receiver=(RtrOpticalHit)0;position=0;incidentDirection=0;powerFraction=0;
    float3 power=1;
    bool transited=false;
    straight=true;
    planarEntry=0;
    uint3 previousBoundary=uint3(RtrNoPreviousBoundary,0,0);
    [loop]for(uint step=0;step<=MaxInterfaces;++step){
        RtrOpticalHit hit;
#ifdef RTR_AUDIT_FLUX
        if(!RtrFindOpticalHit(ray,terminalRoles|RtrMediumRole,hit,previousBoundary))RTR_FLUX_EXIT(1);
        if(hit.blocked)RTR_FLUX_EXIT(2);
#else
        if(!RtrFindOpticalHit(ray,terminalRoles|RtrMediumRole,hit,previousBoundary)||hit.blocked)return false;
#endif
        float3 outward=0;
        RtrOpticalEvent event;
        if(hit.surface!=0){
            if(t_SurfaceMaterials[hit.surface-1].mediumPriorityPlusOne==0)RTR_FLUX_EXIT(3);
#ifdef RTR_AUDIT_FLUX
            if(!fluxCrossings)fluxFirst=uint4(hit.instance,hit.geometry,hit.primitive,hit.surface);
            ++fluxCrossings;
#endif
            outward=RtrOpticalOutward(hit.instance,hit.geometry,hit.primitive);
            hit.entering=dot(outward,ray.Direction)<0;
            RtrOpticalHit contact;
            if(!RtrOpticalGather(ray,hit,terminalRoles,event,contact)||contact.blocked)RTR_FLUX_EXIT(4);
            if(contact.distance>0)hit=contact;
        }
        power*=RtrDielectricSegmentTransmittance(stack,hit.distance);
        if(!any(power>0))RTR_FLUX_EXIT(5);
        const float3 hitPosition=ray.Origin+hit.distance*ray.Direction;
        if(hit.surface==0){
            if(!transited)RTR_FLUX_EXIT(6);
            receiver=hit;position=hitPosition;incidentDirection=ray.Direction;powerFraction=power;
            return true;
        }
        if(step==MaxInterfaces||RtrUnpairedContinuation(hit.surface,event))RTR_FLUX_EXIT(7);
        RtrDielectricStack crossed;
        if(!RtrOpticalCross(stack,event,crossed))RTR_FLUX_EXIT(8);
        const RtrDielectricMedium before=RtrDielectricActiveMedium(stack),after=RtrDielectricActiveMedium(crossed);
        const float3 normal=hit.entering?outward:-outward;
        const RtrDielectricInterface scatter=RtrDielectricEvaluateInterface(ray.Direction,normal,before.ior,after.ior);
        const bool changed=before.ior!=after.ior||any(before.absorption!=after.absorption);
        if(classifyStraight&&(changed||scatter.totalInternalReflection)){
            // A single entry from vacuum followed by unchanged media has a
            // unique inverse on a parallel receiver. Other paths still splat.
            planarEntry=!transited&&straight&&!scatter.totalInternalReflection&&hit.entering&&
                before.ior==1.f&&!any(before.absorption)&&after.ior!=1.f ? normal : 0;
        }
        // A bundle remains eligible for the analytic receiver query only if
        // no interface changed its direction, even if a later exit undoes a bend.
        if(classifyStraight&&straight){
            const float3 sine=cross(normal,ray.Direction);
            if(scatter.totalInternalReflection||(before.ior!=after.ior&&dot(sine,sine)>1e-12f)){
                straight=false;
                if(requireStraight)return false;
            }
        }
        // Ignore the generating triangle without skipping nearby receivers or
        // the opposite face of a thin medium. Keep ray t in world units.
        previousBoundary=uint3(hit.instance,hit.geometry,hit.primitive);
        ray.Origin=hitPosition;
        ray.TMin=RtrOpticalContinuationMin;
        ray.TMax-=hit.distance;
        if(ray.TMax<=ray.TMin)RTR_FLUX_EXIT(9);
        if(scatter.totalInternalReflection){
#ifdef RTR_AUDIT_FLUX
            ++fluxReflections;
#endif
            ray.Direction=RtrNormalize(scatter.reflectedDirection);
        }else{
            power*=1-scatter.reflectance;
            ray.Direction=RtrNormalize(scatter.transmittedDirection);
            stack=crossed;
            transited|=changed;
        }
    }
    return false;
}

#undef RTR_FLUX_EXIT
#endif
