#define RTR_NATIVE_LIGHTING_LIBRARY
#define RTR_NATIVE_EXTERIOR_MEDIUM
#define RTR_OPTICAL_TERMINAL_SHADOWS 1
#define RTR_WORK_STATISTICS 0

// Selected from the published light inventory, not the material or the camera.
// All active finite sources use the same per-channel maximum group, and there
// are no independent analytic emitters. Keep all per-source visibility tests.
#if RTR_OPTICAL_SINGLE_CHANNEL_GROUP
#define RTR_LIGHT_GROUP_CAPACITY 1
#define RTR_MAX_COMPOSITION 2
#define RTR_ANALYTIC_LIGHTS 0
#endif

#if RTR_DIELECTRIC_PASS == 1
#define RTR_DIELECTRIC_PROBE 1
RWByteAddressBuffer u_OpticalProbe : register(u16);
static bool rtrProbeSelected;
static uint rtrProbeCount;
static const uint RtrProbeLaneBytes=16u+32u*256u;
static uint rtrProbeBase;
static uint2 rtrTerminalProbePath;
static uint rtrProbePathSteps, rtrProbeContacts, rtrProbeTerminals, rtrProbeResumedBranches;
static uint rtrProbeShadowSamples, rtrProbeLightNodes, rtrProbeLightCandidates;
static const uint RtrProbeSignal = 16u;
static const uint RtrProbeRayWork = 34u;

void RtrWriteProbe(uint kind,uint3 detail,float4 value){
    if(!rtrProbeSelected)return;
    // Keep space for work, signal and pixel-footprint summaries after long paths.
    uint countOffset=rtrProbeBase+8u;
    bool summary=kind==RtrProbeRayWork||kind==RtrProbeSignal||kind==35u||kind==36u;
    if(rtrProbeCount>=252u&&!summary){
        u_OpticalProbe.Store(countOffset+4u,1);
        return;
    }
    uint offset=rtrProbeBase+16u+32u*rtrProbeCount++;
    u_OpticalProbe.Store4(offset,uint4(kind,detail));
    u_OpticalProbe.Store4(offset+16,asuint(value));
    u_OpticalProbe.Store(countOffset,rtrProbeCount);
}
void RtrResetProbeRay(){
    rtrProbeCount=0;
    rtrProbePathSteps=rtrProbeContacts=rtrProbeTerminals=rtrProbeResumedBranches=0;
    rtrProbeShadowSamples=rtrProbeLightNodes=rtrProbeLightCandidates=0;
}
void RtrCountOpticalProbeLighting(uint index){
    if(!rtrProbeSelected)return;
    if(index==2)++rtrProbeShadowSamples;
    else if(index==4)++rtrProbeLightNodes;
    else if(index==5)++rtrProbeLightCandidates;
}
void RtrWriteProbeResult(uint2 pixel,float4 signal){
    RtrWriteProbe(RtrProbeRayWork,uint3(rtrProbePathSteps,rtrProbeContacts,rtrProbeTerminals),
        float4(rtrProbeResumedBranches,rtrProbeShadowSamples,rtrProbeLightNodes,rtrProbeLightCandidates));
    RtrWriteProbe(RtrProbeSignal,uint3(pixel,0),signal);
}
#define RTR_PROBE(kind,detail,value) RtrWriteProbe(kind,detail,value)
#define RTR_TERMINAL_PROBE(kind,detail,value) RtrWriteProbe(kind,uint3(rtrTerminalProbePath,detail),value)
#define RTR_COUNT_OPTICAL_PROBE_LIGHTING(index) RtrCountOpticalProbeLighting(index)
#define RTR_PROBE_INCREMENT(counter) if(rtrProbeSelected)++counter
#else
#define RTR_PROBE(kind,detail,value)
#define RTR_PROBE_INCREMENT(counter)
#endif

#include "RtrNativeLighting.hlsl"
#include "RtrNativeOpticalQueries.hlsli"

RWTexture2D<float4> u_Dielectric : register(u15);
#ifdef RTR_WORLD_OPTICAL_LIBRARY
Texture2D<float4> t_DielectricSky : register(t5,space5);
#include "RtrWorldBounce.hlsli"
#else
Texture2D<float4> t_DielectricSky : register(t15);
#endif

static const uint RtrPathLimit = 24u;
static const uint RtrWorkLimit = 48u;
static const uint RtrDeferredLimit = 2u;
// Cull only the weaker lobe, and only when every RGB channel carries less
// than 1/128 of the incident path power. The dominant ray and TIR are unchanged.
static const float RtrMinSecondaryPower = 1.f / 128.f;

void RtrWriteOpticalSignal(uint2 pixel,float4 signal){
#if RTR_DIELECTRIC_PROBE
    RtrWriteProbeResult(pixel,signal);
#endif
    u_Dielectric[pixel]=signal;
}

float3 RtrOpticalEscapeRadiance(float3 direction)
{
    static const uint DielectricSkyFlag=1u<<7; // Matches RtrNativeLightingPass::DielectricSkyFlag.
    [branch]if((g.publication.w&DielectricSkyFlag)==0)return float3(g.skyOcclusion.zw,g.wetFilmResponse.w);
    static const float invPi=0.3183098861837907f;
    float longitude=any(direction.xz!=0)?atan2(direction.x,-direction.z):0;
    float2 uv=float2(0.5f+longitude*(0.5f*invPi),acos(clamp(direction.y,-1.f,1.f))*invPi);
    // Texture policy 2 is linear, with U wrapping and V clamping.
    return t_DielectricSky.SampleLevel(s_TexturePolicy2,uv,0).rgb;
}

// Scale tangent slope continuously until the reflected ray is above the geometric
// horizon. Dropping the normal map at that horizon creates a step in Fresnel power.
float3 RtrLimitReflectionSlope(float3 view,float3 geometric,float3 mapped,float alignment)
{
    float incidence=dot(view,geometric);
    // Cycles' valid-specular-reflection bound keeps a mapped normal from sending a
    // bundle along a coplanar silhouette. Preserve true grazing incidence as it goes to zero.
    float minElevation=min(0.9f*incidence,0.01f);
    if(2*dot(view,mapped)*alignment-incidence>=minElevation)return mapped;
    float3 slope=mapped/alignment-geometric;
    float tilt=dot(view,slope);
    // Solve dot(reflect(-view, normalize(geometric + t*slope)), geometric)=minElevation.
    float distanceToLimit=incidence-minElevation;
    float root=sqrt(tilt*tilt+dot(slope,slope)*(incidence+minElevation)*distanceToLimit);
    float scale=saturate(distanceToLimit/max(root-tilt,1e-12f));
    return normalize(geometric+scale*slope);
}

RtrDielectricInterface RtrTraceInterface(RayDesc ray,RtrOpticalHit hit,float3 geometric,
    float incidentIor,float transmittedIor,uint path,uint depth)
{
    GeometryData geometry=t_Geometry[t_Instances[hit.instance].firstGeometryIndex+hit.geometry];
    bool labInterface=false;
    if(hit.surface!=0)labInterface=(t_SurfaceMaterials[hit.surface-1].policies.y&8)!=0;
    [branch]if(geometry.normalOffset!=0xffffffffu||labInterface){
        ByteAddressBuffer indices=t_Buffers[NonUniformResourceIndex(geometry.indexBufferIndex)];
        ByteAddressBuffer vertices=t_Buffers[NonUniformResourceIndex(geometry.vertexBufferIndex)];
        uint3 tri=indices.Load3(geometry.indexOffset+hit.primitive*12);
        float3 bary=float3(1-hit.barycentrics.x-hit.barycentrics.y,hit.barycentrics);
        float3 normal=hit.entering?geometric:-geometric;
        if(geometry.normalOffset!=0xffffffffu){
        normal=Unpack_RGB8_SNORM(vertices.Load(geometry.normalOffset+tri.x*4))*bary.x
            +Unpack_RGB8_SNORM(vertices.Load(geometry.normalOffset+tri.y*4))*bary.y
            +Unpack_RGB8_SNORM(vertices.Load(geometry.normalOffset+tri.z*4))*bary.z;
        normal=RtrNormalize(mul(normal,(float3x3)hit.worldToObject));
        }
        [branch]if(geometry.texCoord1Offset!=0xffffffffu && hit.surface!=0){
            RtrSurfaceMaterial surface=t_SurfaceMaterials[hit.surface-1];
            if((surface.material.flags&MaterialFlags_UseNormalTexture)!=0){
                float2 uv=RtrUv(vertices,geometry,tri.x)*bary.x+RtrUv(vertices,geometry,tri.y)*bary.y
                    +RtrUv(vertices,geometry,tri.z)*bary.z;
                if((surface.policies.y&8)!=0){
                    float3x3 xf=(float3x3)t_Instances[hit.instance].transform;
                    float3 p=RtrPosition(vertices,geometry,tri.x);
                    float2 st=RtrUv(vertices,geometry,tri.x);
                    float3 e1=mul(xf,RtrPosition(vertices,geometry,tri.y)-p),e2=mul(xf,RtrPosition(vertices,geometry,tri.z)-p);
                    float2 d1=RtrUv(vertices,geometry,tri.y)-st,d2=RtrUv(vertices,geometry,tri.z)-st;
                    float3 u,v;float relief;
                    uv=RtrReliefUv(surface.material.normalTextureIndex,uv,e1,e2,d1,d2,geometric,ray.Direction,hit.distance,u,v,relief);
                    float2 rg=RtrSampleTexture(surface.material.normalTextureIndex,uv,surface.policies.y).rg;
                    normal=RtrLabNormal(normal,e1,e2,d1,d2,rg);
                }else if(geometry.tangentOffset!=0xffffffffu)normal=RtrMappedNormal(vertices,geometry,tri,bary,(float3x3)t_Instances[hit.instance].transform,
                    normal,uv,surface.material,surface.policies.y,hit.instance);
            }
        }
        if(!hit.entering)normal=-normal;
#ifdef RTR_WORLD_OPTICAL_LIBRARY
        // Keep the true ray and volume even when fine interface detail is off.
        // Reduce sub-cell normal variation to the actual light-grid footprint.
        if((uint(world.minerals.w)&2u)==0&&any(world.view.xy!=g.grid.xy)){
            float2 rate=float2(g.grid.xy)/world.view.xy;
            normal=RtrNormalize(lerp(geometric,normal,min(rate.x,rate.y)));
        }
#endif
        float alignment=dot(normal,geometric);
        if(alignment>0.70710678f){
            normal=RtrLimitReflectionSlope(-ray.Direction,geometric,normal,alignment);
            RtrDielectricInterface result=RtrDielectricEvaluateInterface(ray.Direction,normal,incidentIor,transmittedIor);
            // The geometric volume still owns medium transitions and triangle traversal.
            if(dot(result.reflectedDirection,geometric)>0 && (result.totalInternalReflection
                || dot(result.transmittedDirection,geometric)<0)){
                RTR_PROBE(4,uint3(path,depth,2),float4(normal,hit.distance)); // i2=2 marks the optical normal.
                return result;
            }
        }
    }
    return RtrDielectricEvaluateInterface(ray.Direction,geometric,incidentIor,transmittedIor);
}

float3 RtrOpticalTerminal(RayDesc ray,RtrOpticalHit hit,uint path,uint depth,out float skyAccess,out float3 terminalAlbedo,out float3 terminalNormal)
{
    RtrReceiver receiver=RtrLoad(hit.instance,hit.geometry,hit.primitive,hit.barycentrics,
        ray.Origin,ray.Direction,hit.distance,hit.worldToObject);
    skyAccess=saturate(receiver.baseline.y);
    terminalAlbedo=receiver.albedo;
    terminalNormal=receiver.geometricNormal;
    uint index=t_Instances[hit.instance].firstGeometryIndex+hit.geometry;
    RtrGeometryAttributes mapping=t_GeometryBaselines[index];
    MaterialConstants material=RtrMaterial(t_Geometry[index],hit.primitive,mapping);
    float3 emission=RtrSurfaceEmission(material,mapping,receiver.uv);
#if RTR_DIELECTRIC_PROBE
    rtrTerminalProbePath=uint2(path,depth);
#else
    // A terminal without a diffuse return contributes its emission only. Do not trace
    // shadow rays whose result is multiplied by zero. Probes retain the incident-light record.
    [branch]if(receiver.diffuseWeight==0 || !any(receiver.albedo!=0))return emission;
#endif
    float3 incident=RtrReflectedLight(receiver,true);
    float3 lighting=(receiver.albedo*incident)*receiver.diffuseWeight;
    RTR_PROBE(20,uint3(path,depth,hit.primitive),float4(receiver.position,hit.distance));
    RTR_PROBE(21,uint3(path,depth,mapping.basePolicy),float4(receiver.uv,0,0));
    RTR_PROBE(22,uint3(path,depth,index),float4(receiver.albedo,receiver.diffuseWeight));
    RTR_PROBE(23,uint3(path,depth,index),float4(incident,0));
#if RTR_DIELECTRIC_PROBE
    if(rtrProbeSelected&&(material.flags&MaterialFlags_UseBaseOrDiffuseTexture)!=0){
        // Compare both filters at the exact same UV and preserve the address mode.
        uint address=mapping.basePolicy&3u;
        RTR_PROBE(26,uint3(path,depth,address|4u),RtrSampleTexture(material.baseOrDiffuseTextureIndex,receiver.uv,address|4u));
        RTR_PROBE(27,uint3(path,depth,address),RtrSampleTexture(material.baseOrDiffuseTextureIndex,receiver.uv,address));
    }
#endif
    RTR_PROBE(10,uint3(path,depth,index),float4(lighting,receiver.diffuseWeight));
    RTR_PROBE(11,uint3(path,depth,material.flags),float4(emission,0));
    return lighting+emission;
}

float3 RtrOpticalAttenuate(RtrDielectricMedium medium,bool exterior,float distance,float eta,uint path,uint depth,
                           float3 power,float skyAccess,inout float3 radiance)
{
    float3 transmittance;
    if(exterior){
        float t=exp(-g.exteriorMedium.w*distance);
        // Scatter before attenuating this lobe. The same radiance measure is used by its terminal.
        radiance+=power*(eta*eta)*(1-t)*g.exteriorMedium.rgb*skyAccess;
        transmittance=t.xxx;
    }else transmittance=RtrDielectricBeerLambert(medium,distance);
    RTR_PROBE(24,uint3(path,depth,0),float4(transmittance,distance));
    power*=transmittance;
    RTR_PROBE(25,uint3(path,depth,0),float4(power,medium.ior));
    return power;
}

struct RtrDeferredOpticalRay {
    float3 origin,direction;
    float3 power;
    RtrDielectricStack stack;
    uint depth;
    uint3 previousBoundary;
#if RTR_DIELECTRIC_PROBE
    uint path;
#endif
};

static float rtrTransmittedFlight;
static float4 rtrEntryPlane;
static float rtrPrimaryReceiverDistance;
// First interface and dominant-path topology are separate: coplanar rays
// can diverge abruptly at a pane's exit edge (including total reflection).
#if RTR_DIELECTRIC_PROBE
static bool rtrPrimaryTir;
#endif
#if RTR_DIELECTRIC_PASS == 3
static float4 rtrFirstExitPlane;
static uint rtrFootprintVolume;
static float rtrEntryEta;
static uint rtrExitMode;
// Consecutive total reflections between the two sides of a narrow pane arm.
// In unfolded space every wall has the first wall's normal and advances by width.
static uint rtrPaneBounceCount;
static float4 rtrPaneFirstWall,rtrPaneEscape;
static float rtrPaneWidth;
static bool rtrPanePath;
#endif

float3 RtrOpticalCameraDirection(float2 position,uint2 extent){
#ifdef RTR_WORLD_OPTICAL_LIBRARY
    return RtrWorldCameraRay(position);
#else
    float2 ndc=position/float2(extent)*float2(2,-2)+float2(-1,1)+g.farJitter.yz;
    float4 nearView=mul(g.inverseClip,float4(ndc,g.cameraNear.w,1)),farView=mul(g.inverseClip,float4(ndc,g.farJitter.x,1));
    return RtrNormalize(mul((float3x3)g.cameraToWorld,farView.xyz/farView.w-nearView.xyz/nearView.w));
#endif
}

// Only the coarse primary uses the just-written NORMAL_DISTANCE. Its 32-bit distance
// comes from the same camera ray and the same non-opaque receiver predicate. Never
// borrow a neighbouring grid ray for a viewport ray or a secondary path.
bool RtrPrimaryBlocked(RayDesc ray,float receiverDistance){
    if(receiverDistance>=0){
        if(receiverDistance==0)return false;
        float contact=RtrOpticalContactTolerance(max(receiverDistance,ray.TMax));
        if(abs(receiverDistance-ray.TMax)>contact)return receiverDistance<ray.TMax;
    }
    return RtrHasOpticalReceiver(ray);
}

float4 RtrTraceDielectric(uint2 pixel,uint2 extent,float2 subpixel
#ifdef RTR_WORLD_OPTICAL_LIBRARY
    , RtrOpticalHit worldHit, bool directWorldHit, float worldReceiverDistance
#endif
)
{
    rtrTransmittedFlight=0;rtrEntryPlane=0;
    bool ballistic=true;
#if RTR_DIELECTRIC_PROBE
    bool primary=true;
    rtrPrimaryTir=false;
#endif
#if RTR_DIELECTRIC_PASS == 3
    rtrFirstExitPlane=0;rtrFootprintVolume=0;rtrEntryEta=0;rtrExitMode=0;
    rtrPaneBounceCount=0;rtrPaneFirstWall=0;rtrPaneEscape=0;rtrPaneWidth=0;rtrPanePath=true;
#endif
    RtrSetSourcePixel(pixel);
    RayDesc ray;
    ray.Origin=g.cameraNear.xyz;
    ray.Direction=RtrOpticalCameraDirection(float2(pixel)+.5+subpixel,extent);
    ray.TMin=g.gi.z;ray.TMax=1e20;
    bool immersed=g.cameraMediumSlots.x!=0&&g.cameraMediumSlots.x!=0xffffffffu;
    rtrPrimaryReceiverDistance=-1;
#ifdef RTR_WORLD_OPTICAL_LIBRARY
    if(!immersed)rtrPrimaryReceiverDistance=worldReceiverDistance;
#elif RTR_DIELECTRIC_PASS == 0
    if(!immersed&&(g.grid.z&4u)!=0&&RtrQueryFlags()==RAY_FLAG_FORCE_NON_OPAQUE)
        rtrPrimaryReceiverDistance=u_Geometry[pixel].w;
#endif
    RTR_PROBE(1,uint3(pixel,immersed),float4(ray.Origin,ray.TMin));
    RTR_PROBE(2,uint3(extent,0),float4(ray.Direction,0));
    RtrDielectricStack stack=RtrDielectricEmptyStack();
    [branch]if(immersed){
        [loop]for(uint i=0;i<RTR_DIELECTRIC_CAPACITY;++i){
            uint slot=g.cameraMediumSlots[i];
            if(slot==0xffffffffu)break;
            uint instance=slot-1;
            uint surface=RtrOpticalVolumeSurface(instance);
            if(surface==0||t_SurfaceMaterials[surface-1].mediumPriorityPlusOne==0||
                !RtrOpticalApply(stack,uint2(surface,instance),true)){
                RTR_PROBE(14,uint3(0,0,1),float4(0,0,0,0));
                return 0;
            }
        }
    }
    RtrOpticalHit hit;
#ifdef RTR_WORLD_OPTICAL_LIBRARY
    [branch]if(!immersed&&directWorldHit){hit=worldHit;}
    else
#endif
    [branch]if(immersed){
#ifdef RTR_WORLD_OPTICAL_LIBRARY
        if(directWorldHit){
            // The current opaque terminal is already known. Only a nearer
            // optical boundary can supersede it on the unbent camera segment.
            RayDesc visible=ray;visible.TMax=worldHit.distance+RtrOpticalContactTolerance(worldHit.distance);
            if(!RtrFirstMedium(visible,hit))hit=worldHit;
        }else
#endif
        if(!RtrFindOpticalHit(ray,RtrReceiverRole|RtrMediumRole,hit)){
            RTR_PROBE(14,uint3(0,0,2),float4(0,0,0,0));
            return 0;
        }
    }else{
        // Dedicated hardware mask lets ordinary pixels leave without traversing receiver geometry.
        RayDesc visible=ray;
        if(rtrPrimaryReceiverDistance>0)visible.TMax=rtrPrimaryReceiverDistance+RtrOpticalContactTolerance(rtrPrimaryReceiverDistance);
        if(!RtrFirstMedium(visible,hit)||hit.surface==0||t_SurfaceMaterials[hit.surface-1].mediumPriorityPlusOne==0){
            RTR_PROBE(14,uint3(0,0,3),float4(0,0,0,0));
            return 0;
        }
        RayDesc front=ray;front.TMax=hit.distance+RtrOpticalContactTolerance(hit.distance);
#if RTR_DIELECTRIC_PROBE
        RtrOpticalHit blocker;
        if(RtrFindOpticalHit(front,RtrReceiverRole,blocker)){
            RTR_PROBE(17,uint3(blocker.instance,blocker.geometry,blocker.primitive),float4(blocker.distance,hit.distance,0,0));
            return 0;
        }
#else
        if(RtrPrimaryBlocked(front,rtrPrimaryReceiverDistance))return 0;
#endif
    }

    float firstDistance=immersed?0:hit.distance;
    float straightDistance=0;
    float cameraIor=RtrDielectricActiveMedium(stack).ior;
    float3 power=1,radiance=0;
    bool resolved=false;
    uint work=0,depth=0,deferredCount=0;
    uint path=0;
#if RTR_DIELECTRIC_PROBE
    uint nextPath=1;
#endif
    RtrDeferredOpticalRay deferred[RtrDeferredLimit];
    bool hasHit=true;
    [loop]while(true){
        [loop]while(work<RtrWorkLimit&&depth<RtrPathLimit){
            ++work;
            RTR_PROBE_INCREMENT(rtrProbePathSteps);
            RtrDielectricMedium incident=RtrDielectricActiveMedium(stack);
            // The eta factors telescope; keep branch power in a common measure for pruning.
            float eta=cameraIor/incident.ior;
            if(!hasHit){
                if(firstDistance>0&&stack.count==0){
                    if(ballistic&&depth>=2)rtrTransmittedFlight=1e20;
                    float3 contribution=power*(eta*eta)*RtrOpticalEscapeRadiance(ray.Direction);
                    RTR_PROBE(13,uint3(path,depth,0),float4(contribution,eta));
                    radiance+=contribution;
                    resolved=true;
                }else{RTR_PROBE(14,uint3(path,depth,4),float4(power,stack.count));}
                break;
            }
            RTR_PROBE(3,uint3(hit.instance,hit.geometry,hit.primitive),float4(hit.distance,hit.barycentrics,hit.surface));
            bool boundary=hit.surface!=0&&t_SurfaceMaterials[hit.surface-1].mediumPriorityPlusOne!=0;
            float3 outward=0;
            RtrOpticalEvent event;
            if(boundary){
                outward=RtrOpticalOutward(hit.instance,hit.geometry,hit.primitive);
                hit.entering=dot(outward,ray.Direction)<0;
                RTR_PROBE(4,uint3(path,depth,hit.entering),float4(outward,hit.distance));
                RtrOpticalHit contact;
                // An outside primary ray already checked the contact in its front-receiver query.
                // Match the ray used to identify the boundary. Rebasing the
                // short contact interval can round past an opaque face at a seam.
                RTR_PROBE_INCREMENT(rtrProbeContacts);
                // A seam with identical media can increment depth while the
                // segment is still the unbent camera ray. Only the first real
                // interface admits surfaces owned by MC's entity pass.
                uint contactRoles=firstDistance>0&&depth>0?RtrSecondarySurfaces:(immersed?RtrReceiverRole:0u);
                if(!RtrOpticalGather(ray,hit,contactRoles,event,contact,true)){
                    RTR_PROBE(14,uint3(path,depth,5),float4(power,stack.count));
                    break;
                }
                if(contact.distance>0){
                    RTR_PROBE(19,uint3(contact.instance,contact.geometry,contact.primitive),
                        float4(contact.distance,hit.distance,contact.barycentrics));
                    hit=contact;
                    boundary=false;
                }
            }
            if(!boundary){
                if(firstDistance==0){
                    power=RtrOpticalAttenuate(incident,stack.count==0,hit.distance,eta,path,depth,power,1.,radiance);
                    return float4(power,-(straightDistance+hit.distance));
                }
                RTR_PROBE_INCREMENT(rtrProbeTerminals);
                float skyAccess;
                float3 bedAlbedo,bedNormal;
                float3 terminal=RtrOpticalTerminal(ray,hit,path,depth,skyAccess,bedAlbedo,bedNormal);
#ifdef RTR_WORLD_OPTICAL_LIBRARY
                // Sample real off-screen as well as visible bed hits. Air and
                // interface power are already in the path. Scatter is added
                // before Beer attenuation, bed diffuse is attenuated once.
                bool waterBed=false;
                [branch]if(ballistic&&stack.count>0&&hit.distance<12&&world.irradianceOrigin.w>0)
                    waterBed=any(t_InstanceAttributes[stack.entries[0].volumeId].surfaceVisibility.yz!=0);
                if(waterBed){
                    float3 bed=ray.Origin+ray.Direction*hit.distance;
                    float3 ambient=RtrIncidentField(bed-world.irradianceOrigin.xyz).rgb;
                    float3 fill=sqrt(saturate(bedAlbedo))*(ambient+RtrNearFill(bed,bedNormal,length(bed-g.cameraNear.xyz)));
                    float3 display=fill/(1+fill);
                    float3 diffuse=lerp(display/12.92,pow((display+.055)/1.055,2.4),step(.04045,display));
                    float fade=1-smoothstep(8.,12.,hit.distance);
                    terminal+=diffuse*fade;
                    radiance+=power*(eta*eta)*ambient*float3(.015,.09,.14)*(1-exp(-.22*hit.distance))*fade;
                }
#endif
                // The final air segment receives much less source light when it
                // terminates in a sheltered cavity. Extinction and the actual
                // terminal/reflected radiance are independent of this source term.
                // Immersed views use their published exterior unchanged.
                float source=immersed?1.:lerp(.07,1.,skyAccess);
                power=RtrOpticalAttenuate(incident,stack.count==0,hit.distance,eta,path,depth,power,source,radiance);
                float3 contribution=power*(eta*eta)*terminal;
                if(ballistic&&depth>=2&&stack.count==0)rtrTransmittedFlight=hit.distance;
                RTR_PROBE(12,uint3(path,depth,0),float4(contribution,eta));
                radiance+=contribution;
                resolved=true;
                break;
            }
            // An inferred camera medium is used only when the caller didn't supply containment.
            if(work==1&&g.cameraMediumSlots.x==0){
                bool valid=true;
                [loop]for(uint i=0;i<event.exitCount&&valid;++i)valid=RtrOpticalApply(stack,event.exits[i],true);
                if(!valid){
                    RTR_PROBE(14,uint3(path,depth,6),float4(power,stack.count));
                    break;
                }
                incident=RtrDielectricActiveMedium(stack);
                cameraIor=incident.ior;
                eta=1;
            }
            power=RtrOpticalAttenuate(incident,stack.count==0,hit.distance,eta,path,depth,power,1.,radiance);
            if(RtrUnpairedContinuation(hit.surface,event)){
                RTR_PROBE(33,uint3(path,depth,hit.entering),float4(ray.Origin+ray.Direction*hit.distance,hit.distance));
                if(firstDistance==0)return float4(power,-(straightDistance+hit.distance));
                // Environment at infinity survives only in unabsorbed wavelength bands.
                float3 extinction=t_SurfaceMaterials[hit.surface-1].extinction;
                float3 clearBands=float3(extinction.x==0,extinction.y==0,extinction.z==0);
                if(any(clearBands))radiance+=power*(eta*eta)*clearBands*RtrOpticalEscapeRadiance(ray.Direction);
                resolved=true;
                break;
            }
            RtrDielectricStack crossed;
            if(!RtrOpticalCross(stack,event,crossed)){
                RTR_PROBE(14,uint3(path,depth,7),float4(power,stack.count));
                break;
            }
            RtrDielectricMedium transmitted=RtrDielectricActiveMedium(crossed);
            RTR_PROBE(5,uint3(path,event.entryCount,event.exitCount),float4(incident.ior,transmitted.ior,stack.count,crossed.count));
            ray.Origin+=hit.distance*ray.Direction;
            ray.TMin=RtrOpticalContinuationMin;
            uint3 previousBoundary=uint3(hit.instance,hit.geometry,hit.primitive);
            ++depth;
            if(firstDistance==0){
                straightDistance+=hit.distance;
                // An identical medium across a section seam doesn't create a visible interface.
                bool exteriorChanged=g.exteriorMedium.w>0 && ((stack.count==0)!=(crossed.count==0));
                if(!exteriorChanged&&incident.ior==transmitted.ior&&all(incident.absorption==transmitted.absorption)){
                    stack=crossed;
                    hasHit=RtrFindOpticalHit(ray,RtrReceiverRole|RtrMediumRole,hit,previousBoundary);
                    continue;
                }
                firstDistance=straightDistance;
            }
            if(incident.ior!=transmitted.ior){
                float3 normal=hit.entering?outward:-outward;
                RtrDielectricInterface scatter=RtrTraceInterface(ray,hit,normal,incident.ior,transmitted.ior,path,depth);
                float reflectance=scatter.reflectance,transmittance=1.f-reflectance;
#if RTR_DIELECTRIC_PROBE
                if(primary&&scatter.totalInternalReflection)rtrPrimaryTir=true;
#endif
                bool reflect=reflectance>=transmittance;
#ifdef RTR_WORLD_AUDIT
                AuditOne(reflect?339u:340u);if(scatter.totalInternalReflection)AuditSum(341,1);
#endif
                if(work==1)rtrEntryPlane=float4(outward,dot(outward,ray.Origin-g.cameraNear.xyz));
#if RTR_DIELECTRIC_PASS == 3
                if(work==1&&!immersed&&!reflect&&hit.entering&&crossed.count==1&&
                   dot(normalize(refract(ray.Direction,normal,incident.ior/transmitted.ior)),scatter.transmittedDirection)>.999999){
                    rtrEntryEta=incident.ior/transmitted.ior;
                    rtrFootprintVolume=hit.instance;
                }
                if(work==2&&depth==2&&rtrEntryEta>0&&hit.instance==rtrFootprintVolume&&
                   !hit.entering&&stack.count==1&&crossed.count==0){
                    rtrFirstExitPlane=float4(outward,dot(outward,ray.Origin-g.cameraNear.xyz));
                    rtrExitMode=scatter.totalInternalReflection?2u:(!reflect?1u:0u);
                }
                if(rtrPanePath&&work==2+rtrPaneBounceCount&&abs(rtrEntryEta-1.f/1.52f)<.0001f&&
                   hit.instance==rtrFootprintVolume&&!hit.entering&&stack.count==1&&crossed.count==0){
                    float4 side=float4(outward,dot(outward,ray.Origin-g.cameraNear.xyz));
                    float3 geometricReflection=ray.Direction-2*dot(ray.Direction,normal)*normal;
                    if(scatter.totalInternalReflection&&dot(scatter.reflectedDirection,geometricReflection)>.999999){
                        if(rtrPaneBounceCount==0){
                            rtrPaneFirstWall=side;
                            rtrPanePath=abs(dot(side.xyz,rtrEntryPlane.xyz))<.001;
                        }else{
                            float orientation=(rtrPaneBounceCount&1u)!=0?-1.:1.;
                            float spacing=orientation*side.w-rtrPaneFirstWall.w;
                            rtrPanePath=dot(side.xyz,rtrPaneFirstWall.xyz)*orientation>.99999;
                            if(rtrPaneBounceCount==1){
                                rtrPaneWidth=abs(spacing);
                                rtrPanePath=rtrPanePath&&spacing<0&&abs(rtrPaneWidth-.125f)<.001f;
                            }else rtrPanePath=rtrPanePath&&abs(spacing+((rtrPaneBounceCount&1u)!=0?rtrPaneWidth:0.))<.001f;
                        }
                        ++rtrPaneBounceCount;
                    }else if(!reflect&&rtrPaneBounceCount>=2&&abs(dot(outward,rtrPaneFirstWall.xyz))<.001){
                        rtrPaneEscape=side;
                        rtrPanePath=false;
                    }else rtrPanePath=false;
                }
#endif
                if(reflect)ballistic=false;
                float3 secondary=power*min(reflectance,transmittance);
                RTR_PROBE(6,uint3(path,depth,scatter.totalInternalReflection),float4(reflectance,transmittance,incident.ior,transmitted.ior));
                RTR_PROBE(7,uint3(path,depth,0),float4(scatter.reflectedDirection,reflectance));
                RTR_PROBE(8,uint3(path,depth,0),float4(scatter.transmittedDirection,transmittance));
#if RTR_DIELECTRIC_PROBE
                if(rtrProbeSelected&&work==1){
                    // Record the previous per-pixel first-event decision for comparison only.
                    uint seed=(pixel.x+g.grid.x*pixel.y)*747796405u+2891336453u;
                    uint word=((seed>>((seed>>28u)+4u))^seed)*277803737u;
                    float draw=float(((word>>22u)^word)>>8u)*(1.f/16777216.f);
                    RTR_PROBE(18,uint3(path,depth,scatter.totalInternalReflection||draw<reflectance),float4(draw,reflectance,0,0));
                }
                uint deferredPath=0xffffffffu;
#endif
                // Follow the stronger lobe first and add the weaker lobe's radiance, not a
                // random choice between them. TIR has no transmission and never pushes a ray.
                if(deferredCount<RtrDeferredLimit&&max(secondary.x,max(secondary.y,secondary.z))>=RtrMinSecondaryPower){
                    RtrDeferredOpticalRay next;
                    next.origin=ray.Origin;
                    next.direction=normalize(reflect?scatter.transmittedDirection:scatter.reflectedDirection);
                    next.power=secondary;
                    if(reflect)next.stack=crossed;
                    else next.stack=stack;
                    next.depth=depth;
                    next.previousBoundary=previousBoundary;
#if RTR_DIELECTRIC_PROBE
                    next.path=nextPath++;
                    deferredPath=next.path;
#endif
                    deferred[deferredCount++]=next;
#ifdef RTR_WORLD_AUDIT
                    AuditOne(reflect?342u:343u);
#endif
                }
                ray.Direction=normalize(reflect?scatter.reflectedDirection:scatter.transmittedDirection);
                power*=max(reflectance,transmittance);
                RTR_PROBE(9,uint3(path,deferredPath,reflect),float4(power,depth));
                if(!reflect)stack=crossed;
            }else stack=crossed;
            hasHit=RtrFindOpticalHit(ray,RtrSecondarySurfaces|RtrMediumRole,hit,previousBoundary);
        }
        if(deferredCount==0||work>=RtrWorkLimit)break;
        RTR_PROBE_INCREMENT(rtrProbeResumedBranches);
        RtrDeferredOpticalRay next=deferred[--deferredCount];
        ballistic=false;
#if RTR_DIELECTRIC_PROBE
        primary=false;
#endif
        ray.Origin=next.origin;ray.Direction=next.direction;
        power=next.power;stack=next.stack;depth=next.depth;
#if RTR_DIELECTRIC_PROBE
        path=next.path;
        RTR_PROBE(15,uint3(path,depth,stack.count),float4(power,0));
#endif
        hasHit=RtrFindOpticalHit(ray,RtrSecondarySurfaces|RtrMediumRole,hit,next.previousBoundary);
    }
    if(work>=RtrWorkLimit||depth>=RtrPathLimit){
        RTR_PROBE(14,uint3(path,depth,8),float4(power,work));
    }
    // If none of the paths resolved, leave the host's raster color intact.
    return resolved?float4(radiance,firstDistance):0;
}

#ifndef RTR_WORLD_OPTICAL_LIBRARY
float4 RtrTraceViewportPixel(uint2 pixel){return RtrTraceDielectric(pixel,g.opticalViewport.xy,0.);}

#if RTR_DIELECTRIC_PASS < 2
RWTexture2D<float> u_DetailMask : register(u20);
[numthreads(8,8,1)]
void main(uint2 pixel:SV_DispatchThreadID)
{
    if(any(pixel>=g.grid.xy))return;
#if RTR_DIELECTRIC_PROBE
    rtrProbeSelected=all(pixel==u_OpticalProbe.Load2(0));
    RtrResetProbeRay();
    rtrProbeBase=0;
#endif
    float4 signal=RtrTraceDielectric(pixel,g.grid.xy,0.);RtrWriteOpticalSignal(pixel,signal);
    if(g.opticalViewport.w!=0){
        bool hidden=false;
        if(signal.a>0&&signal.a<8&&rtrTransmittedFlight>max(12.,4.*signal.a)){
            float2 ndc=(float2(pixel)+.5)/float2(g.grid.xy)*float2(2,-2)+float2(-1,1)+g.farJitter.yz;
            float4 a=mul(g.inverseClip,float4(ndc,g.cameraNear.w,1)),b=mul(g.inverseClip,float4(ndc,g.farJitter.x,1));
            RayDesc direct;direct.Origin=g.cameraNear.xyz;direct.Direction=normalize(mul((float3x3)g.cameraToWorld,b.xyz/b.w-a.xyz/a.w));
            direct.TMin=g.gi.z;direct.TMax=min(12.,rtrTransmittedFlight*.4);
            hidden=RtrPrimaryBlocked(direct,rtrPrimaryReceiverDistance);
        }
        u_DetailMask[pixel]=hidden?1:0;
    }
#if RTR_DIELECTRIC_PROBE
    if(rtrProbeSelected&&g.opticalViewport.z!=0){
        uint bytes;
        u_OpticalProbe.GetDimensions(bytes);
        if(bytes>=2*RtrProbeLaneBytes){
            rtrProbeBase=RtrProbeLaneBytes;
            float2 uv=asfloat(u_OpticalProbe.Load2(rtrProbeBase));
            RtrResetProbeRay();
            uint2 viewportPixel=min(uint2(uv*g.opticalViewport.xy),g.opticalViewport.xy-1);
            // Run the refinement ray even when this cell was not admitted. The
            // probe never writes the atlas or changes the production job list.
            float4 signal=RtrTraceViewportPixel(viewportPixel);
            RtrWriteProbeResult(viewportPixel,signal);
            // This reference exists only in the explicit viewport probe. It
            // estimates the pixel's box integral, not a larger spatial blur.
            // Don't overflow the path record with all 64 individual traces.
            float4 plane=rtrEntryPlane;
            rtrProbeSelected=false;
            float3 footprint=0,frontSurface=0;
            uint coverage=0,tir=0;
            [loop]for(uint j=0;j<64;++j){
                float2 offset=(float2(j&7u,j>>3u)+.5)/8.-.5;
                float4 sub=RtrTraceDielectric(viewportPixel,g.opticalViewport.xy,offset);
                footprint+=sub.rgb;
                if(sub.a>0&&signal.a>0&&dot(plane.xyz,rtrEntryPlane.xyz)>=.99999&&abs(plane.w-rtrEntryPlane.w)<=.003){
                    frontSurface+=sub.rgb;++coverage;tir+=rtrPrimaryTir?1u:0u;
                }
            }
            rtrProbeSelected=true;
            RTR_PROBE(35,uint3(viewportPixel,coverage),float4(frontSurface/max(1u,coverage),tir));
            RTR_PROBE(36,uint3(viewportPixel,64),float4(footprint/64.,signal.a));
        }
    }
#endif
}
#else
RWTexture2D<float4> u_Refinement : register(u17);
uint2 RtrAtlasPosition(uint index){return uint2(index%g.grid.x,index/g.grid.x);}
uint2 RtrRefinementStride(){return (g.opticalViewport.xy+g.grid.xy-1)/g.grid.xy;}
// The viewport contract limits each cell to 1..4 pixels per axis. Quota and
// trace must agree on how many *whole* cells fit in a 64-thread group.
uint RtrRefinementCellsPerGroup(uint2 stride){return 64u/(stride.x*stride.y);}
uint2 RtrViewportCellBegin(uint2 cell){return (2*cell*g.opticalViewport.xy+g.grid.xy-1)/(2*g.grid.xy);}
uint RtrMetadataTexels(){return (g.grid.x*g.grid.y+3)/4;}

#if RTR_DIELECTRIC_PASS == 2 || RTR_DIELECTRIC_PASS >= 4
Texture2D<float4> t_CoarseDielectric : register(t17);
Texture2D<float> t_DetailMask : register(t18);
RWByteAddressBuffer u_RefinementJobs : register(u18);
RWByteAddressBuffer u_RefinementDispatch : register(u19);
// The queue prefix stays compatible with the trace pass. Its tail holds one
// count per 256 coarse cells, converted in place to an exclusive prefix.
uint RtrTileCount(){return (RtrMetadataTexels()+63)/64;}
uint RtrTileWord(uint tile){return 4*(2+g.opticalViewport.z+g.opticalViewport.w+2*tile);}
#if RTR_DIELECTRIC_PASS == 2
groupshared uint rtrTileCount,rtrDetailCount;

float3 RtrEdgeMetric(float3 radiance){return sqrt(max(radiance,0)/(1+max(radiance,0)));}
static const float RtrRefinementRadianceThreshold=0.075f;

bool RtrBracketsDielectricEdge(float3 radiance[9], float3 metric[9]){
    const float contrastRatio = 2.5;
    const float darkTolerance = .001;
    [unroll]for(uint axis=0;axis<2;++axis){
        uint3 towardBright=0,towardDark=0;
        [unroll]for(uint k=0;k<3;++k){
            uint a=axis==0?k:3*k;
            uint b=a+(axis==0?6:2);
            float3 delta=metric[b]-metric[a];
            towardBright+=uint3((delta>RtrRefinementRadianceThreshold)&(radiance[b]>contrastRatio*radiance[a]+darkTolerance));
            towardDark+=uint3((delta<-RtrRefinementRadianceThreshold)&(radiance[a]>contrastRatio*radiance[b]+darkTolerance));
        }
        if(any(towardBright>=2)||any(towardDark>=2))return true;
    }
    return false;
}

bool RtrNeedsRefinement(uint2 cell,float4 center){
    if(center.a<0)return false; // Straight opaque receivers have a separate resolve.
    float3 reference=RtrEdgeMetric(center.rgb);
    float3 lo=reference,hi=reference;
    float3 radiance[9],metric[9];
    bool complete=true;
    [loop]for(int dy=-1;dy<=1;++dy){
        [unroll]for(int dx=-1;dx<=1;++dx){
            if(dx==0&&dy==0)continue;
            int2 neighbor=int2(cell)+int2(dx,dy);
            uint tap=uint((dy+1)*3+dx+1);
            if(any(neighbor<0)||any(neighbor>=int2(g.grid.xy))){
                complete=false;
                radiance[tap]=0;metric[tap]=0;
                continue;
            }
            float4 other=t_CoarseDielectric.Load(int3(neighbor,0));
            if((center.a>0)!=(other.a>0))return true;
            float3 next=RtrEdgeMetric(other.rgb);
            if(center.a>0&&any(abs(reference-next)>RtrRefinementRadianceThreshold))return true;
            lo=min(lo,next);hi=max(hi,next);
            radiance[tap]=max(other.rgb,0);metric[tap]=next;
        }
    }
    // A cell whose centre lands between both sides can pass the centre-only
    // test, then abruptly switch to exact rays as it moves. Ask for two
    // parallel contrast witnesses so a smooth gradient or lone tap cannot
    // consume the nearby cells' refinement budget.
    radiance[4]=max(center.rgb,0);metric[4]=reference;
    return center.a>0&&complete&&any(hi-lo>RtrRefinementRadianceThreshold)
        &&RtrBracketsDielectricEdge(radiance,metric);
}

[numthreads(64,1,1)]
void main(uint2 thread:SV_DispatchThreadID,uint local:SV_GroupIndex){
    uint header=thread.x+thread.y*65536u;
    if((header>>6)>=RtrTileCount())return;
    if(local==0){rtrTileCount=0;rtrDetailCount=0;}
    GroupMemoryBarrierWithGroupSync();
    uint eligible=0,details=0;
    if(header<RtrMetadataTexels()){
        float4 pointers=0;
        [unroll]for(uint lane=0;lane<4;++lane){
            uint index=header*4+lane;
            if(index>=g.grid.x*g.grid.y)break;
            uint2 cell=RtrAtlasPosition(index);
            if(g.opticalViewport.w!=0&&t_DetailMask.Load(int3(cell,0))>0){++details;pointers[lane]=2;continue;}
            if(!RtrNeedsRefinement(cell,t_CoarseDielectric.Load(int3(cell,0))))continue;
            ++eligible;pointers[lane]=1;
        }
        u_Refinement[RtrAtlasPosition(header)]=pointers;
    }
    uint count=WaveActiveSum(eligible);
    if(WaveIsFirstLane())InterlockedAdd(rtrTileCount,count);
    count=WaveActiveSum(details);if(WaveIsFirstLane())InterlockedAdd(rtrDetailCount,count);
    GroupMemoryBarrierWithGroupSync();
    if(local==0)u_RefinementJobs.Store2(RtrTileWord(header>>6),uint2(rtrTileCount,rtrDetailCount));
}
#else
#include "RtrRefinementAllocation.hlsli"
#endif
#else
ByteAddressBuffer t_RefinementJobs : register(t16);
#include "RtrDielectricDetail.hlsli"
#endif
#endif
#endif // !RTR_WORLD_OPTICAL_LIBRARY
