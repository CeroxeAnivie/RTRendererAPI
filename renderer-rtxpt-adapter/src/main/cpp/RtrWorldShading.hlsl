#define RTR_WORLD_OPTICAL_LIBRARY
#define RTR_WORLD_INDEXED_SAMPLERS
#define RTR_SHARED_SHADOW_TRAVERSAL
#define RTR_WORLD_RECEIVER
#include "RtrNativeDielectric.hlsl"
#include "RtrWorldCoverage.hlsli"
#include "RtrWorldShadingShared.hlsli"

StructuredBuffer<uint4> t_WorldEvidence : register(t0,space6);
#ifdef RTR_PAGE_CLASSIFY
static uint4 rtrPageHeader;
#endif
RtrWorldEvidence RtrPacketHeader(uint index){
    RtrWorldEvidence e=(RtrWorldEvidence)0;
    e.ownerFlags=t_WorldEvidence[RtrPacketStart(index)];
#ifdef RTR_WORLD_AUDIT
    PressurePacket(index,false);
    if(!focusReference){FocusUniform(40,1);FocusUniform(41,16);}
#endif
    return e;
}
void RtrPacketValues(uint index,inout RtrWorldEvidence e){
#ifdef RTR_WORLD_AUDIT
    PressurePacket(index,true);
    if(!focusReference){FocusUniform(43,1);FocusUniform(41,RtrCompactWorld()?48:64);}
#endif
    uint at=RtrPacketStart(index);
    e.support=asfloat(t_WorldEvidence[at+1]);
    e.specular=asfloat(t_WorldEvidence[at+2]);uint4 direct=t_WorldEvidence[at+3];
#ifdef RTR_PAGE_PIPELINE
    uint3 responsePair=t_WorldEvidence[at+2].xyz;
    if(responsePair.x&0x80000000u){e.responsePair=responsePair;e.specular.xyz=0;}
#endif
    if(RtrCompactWorld()){
#ifdef RTR_DISPLAY_TILE
        e.basis=direct.w;
#endif
        e.direct=float4(RtrUnpackResponse(direct.x),asfloat(direct.y));
        e.indirect=float4(0,0,0,asfloat(direct.z));
    }else{e.direct=asfloat(direct);e.indirect=asfloat(t_WorldEvidence[at+4]);}
}
#ifdef RTR_WORLD_AUDIT
RtrWorldEvidence RtrReadPacket(uint index){
    RtrWorldEvidence e=RtrPacketHeader(index);RtrPacketValues(index,e);return e;
}
#endif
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
    float environment=world.liquid.w>0?0:RtrWorldFog(length(delta),g.fogRanges.xy);
    return saturate(max(environment,RtrWorldFog(cylinder,g.fogRanges.zw))*g.fogControl.x);
}
float3 RtrWorldLinear(float3 color){
    return lerp(color/12.92,pow(max((color+.055)/1.055,0),2.4),step(.04045,color));
}
float3 RtrWorldDisplay(float3 value){
    return lerp(value*12.92,1.055*pow(max(0,value),1./2.4)-.055,step(.0031308,value));
}
float3 RtrWorldEdge(float3 radiance,float fade){
    float weight=saturate(fade*world.fogColor.a);
    if(weight<=0)return radiance;
    return RtrWorldLinear(lerp(RtrWorldDisplay(saturate(radiance)),RtrWorldDisplay(world.fogColor.rgb),weight));
}
float3 RtrWorldOpticalDisplay(float3 radiance,bool water,bool stained,float distance,float3 direction){
    // Apply once to the path sum, never per bounce or to the background.
    float peak=max(radiance.x,max(radiance.y,radiance.z));
    if(water){
        if(peak>.72)radiance*=(.72+.15*(1-exp(-((peak-.72)/.70))))/peak;
    }else if(stained&&world.irradianceOrigin.w>0){
        if(g.exteriorMedium.w>0&&distance>8&&distance<96){
            float3 eye=g.cameraNear.xyz-world.irradianceOrigin.xyz,segment=direction*distance;
            float eyeSky=RtrIncidentField(eye).a;
            float mean=.25*eyeSky+.5*RtrIncidentField(eye+.5*segment).a+.25*RtrIncidentField(eye+.875*segment).a;
            float ratio=lerp(.035,1.,mean*mean)/lerp(.035,1.,eyeSky*eyeSky);
            float support=smoothstep(8.,24.,distance)*(1-smoothstep(80.,96.,distance));
            float3 eyeAir=(1-exp(-g.exteriorMedium.w*distance))*g.exteriorMedium.rgb;
            radiance-=min(radiance,eyeAir)*support*(1-saturate(ratio));
            peak=max(radiance.x,max(radiance.y,radiance.z));
        }
        float toe=saturate(1-peak/.08);
        radiance*=1+.03*toe*toe/(.001+peak);
    }
    // Attenuation and in-scattering are already integrated by the optical path.
    float fade=RtrWorldFog(distance*max(length(direction.xz),abs(direction.y)),g.fogRanges.zw);
    if(g.exteriorMedium.w<=0)fade=max(fade,RtrWorldFog(distance,g.fogRanges.xy));
    return RtrWorldEdge(saturate(radiance),fade*g.fogControl.x);
}
float3 RtrRainFilm(RtrReceiver r,float3 display){
    if(world.weather.z<=.01||r.geometricNormal.y<.93||r.distance>=32||r.opacity<1||r.transmission>0)return display;
    int3 block=int3(floor(r.position-float3(0,.002,0)));int2 chunk=block.xz>>4;
    int2 slot=chunk-5*int2(floor(float2(chunk)/5));int start=33*(slot.y*5+slot.x);
    uint4 loc=world.columns[start];if(!loc.z||any(asint(loc.xy)!=chunk))return display;
    int col=(block.z&15)*16+(block.x&15);uint pair=world.columns[start+1+(col>>3)][(col>>1)&3];
    if(block.y<int((pair>>((col&1)*16))&65535)-32768)return display;
    float2 p=fmod(r.position.xz,512.)*(6.28318530718/512.),warp=sin(p.yx*float2(16,13));
    float shape=.58*sin(dot(p,float2(29,24))+warp.x)+.27*sin(dot(p,float2(69,-37))+warp.y)+.15*cos(dot(p,float2(14,70)));
    float puddle=smoothstep(.24,.68,shape);
    float film=lerp(.60,1.,puddle)*(1-smoothstep(24.,32.,r.distance))*world.weather.z*(1-.8*max(0,r.porosity));
    float fresnel=.02+.48*pow(1-saturate(dot(r.geometricNormal,RtrNormalize(g.cameraNear.xyz-r.position))),3);
    float2 uv=p*float2(571,733)+warp.yx*1.3;float phase=world.weather.w*(6.28318530718/256.);
    float ripple=sin(uv.x+sin(uv.y)-phase*701)*sin(uv.y+phase*520)*(1-smoothstep(.07,.3,r.distance/32.));
    float3 overcast=float3(.41,.49,.55)*(.43+.57*max(world.daylight.y,0));
    return lerp(display,display*(.72-.10*puddle)+overcast*fresnel*(.85+.15*ripple),film);
}
float3 RtrWorldLabSurface(RtrReceiver r,float3 response,float3 emission){
    float3 eye=RtrNormalize(g.cameraNear.xyz-r.position);
    float sky=world.daylight.w*r.skyLevel,ndl=dot(r.normal,world.daylight.xyz);
    float face=dot(r.geometricNormal,world.daylight.xyz);
    float shade=0;
    if(r.reliefDepth>.006&&sky>.005&&face>.01){
        float2 travel=float2(dot(world.daylight.xyz,r.reliefU),dot(world.daylight.xyz,r.reliefV))/max(.08,face);
        uint w,h;t_Textures[NonUniformResourceIndex(r.reliefTexture)].GetDimensions(w,h);
        float count=clamp(ceil(length(travel*float2(w,h))*r.reliefDepth),3.,16.);
        [loop]for(uint i=1;i<=16&&i<=count;i++){
            float rise=r.reliefDepth*i/(count+1);
            float2 tap=r.uv+travel*rise;
            if(!r.labRepeat&&any(abs(tap-.5)>.5))break;
            shade=max(shade,smoothstep(.005,.018+.08*rise,r.reliefDepth-rise-RtrWorldHeight(r,tap)));
            if(shade>.995)break;
        }
        shade*=r.labFade;
    }
    float ao=sqrt(saturate(r.labOcclusion));
    float diffuse=(.32+.68*max(0,ndl))/(.32+.68*max(0,face));
    float light=lerp(1,diffuse*(1-.72*shade),sky)*ao*(1-r.labCavity);
    float3 reflection=0;
    if(r.porosity>=0){
        float wrap=max(0,(ndl+.5)/1.5)-max(0,ndl);
        float back=pow(saturate(dot(eye,-world.daylight.xyz)),4)*max(-ndl,0);
        light=lerp(light,ao*(1-.25*r.labCavity),.38*r.scattering);
        light+=sky*r.scattering*(.52*wrap+.32*max(-ndl,0)+.55*back);
        float3 f=lerp(r.specularF0,1,pow(1-saturate(dot(r.normal,eye)),5));
        float skyReturn=sky*(.13+.4*smoothstep(-.3,.55,reflect(-eye,r.normal).y))*
            (1-r.roughness)*(1-r.roughness)*(1-r.labCavity)*(1-.65*shade);
        if(r.labCode>=238)light*=.42+skyReturn;
        else{light*=r.labCode>=230?.35:1-.22*f.r;reflection=f*skyReturn;}
    }
    // Authored metal replaces the generic diffuse weight; do not multiply the
    // legacy .35 response by (1-metalness) and turn all conductors black.
    float3 base=RtrWorldDisplay(r.albedo);
    float3 display=RtrRainFilm(r,base*RtrWorldDisplay(response)*light+reflection);
    float3 emissiveFraction=saturate(emission/max(.00001,r.albedo));
    return RtrWorldLinear(display+max(0,base-display)*emissiveFraction);
}
float3 RtrWorldFill(RtrReceiver r,float3 direct){
    if((world.irradianceOrigin.w==0&&!RtrHasNearField())||r.distance>=92.||r.transmission>0||!any(r.albedo>0))return direct;
    RTR_TIME_BEGIN(fieldClock,rtrTimingLane)
    float3 n=r.geometricNormal,start=r.position-world.irradianceOrigin.xyz+n*.035;
    float4 field=RtrIncidentField(start+n*(1.6+.8));
    float3 behind=RtrIncidentField(start-n*(2.4+.8)).rgb;
    RTR_TIME_END(fieldClock,WorldField)
    float day=smoothstep(-.04,.22,world.daylight.y)*world.daylight.w;
    float3 ground=float3(.25,.073,.026)*day*field.a*field.a*(1-.80*max(n.y,0));
    float3 facing=clamp((field.rgb-behind)/max(field.rgb,.012)*3+.38,.10,1.);
    float3 exterior=float3(1.22,.74,.57)*sqrt(field.rgb)*(.51+.26*(1-day));
    float3 albedo=sqrt(saturate(r.albedo));
    float3 display=RtrWorldDisplay(saturate(direct)),response=display/max(albedo,1./255.);
    float local=15*max(response.x,max(response.y,response.z));
    float support=lerp(.09,1.,smoothstep(1.,10.,r.skyLevel*15));
    support=lerp(support,1.,smoothstep(1.,9.,local));
    float3 incident=lerp(field.rgb*facing*1.6,exterior,field.a*field.a)*support+ground;
    RTR_TIME_BEGIN(nearClock,rtrTimingLane)
    float3 nearLight=RtrNearFill(r.position,n,r.distance);
    RTR_TIME_END(nearClock,WorldNear)
#ifdef RTR_WORLD_AUDIT
    if(!focusReference){
        FocusUniform(800,1);FocusUniform(801,uint(world.irradianceOrigin.w!=0)*2);
        FocusSample(816+FocusBucket(FocusPeak(nearLight)));
        FocusSample(824+FocusBucket(FocusPeak(incident)));
    }
#endif
    float3 fill=albedo*(nearLight+incident*(1-smoothstep(72.,92.,r.distance)));
    return RtrWorldLinear(lerp(display,1.,.5*fill/(1.+fill)));
}
float3 RtrWorldColorOf(RtrReceiver r,RtrWorldEvidence e,float3 flux){
    RTR_TIME_BEGIN(responseClock,rtrTimingLane)
    float3 response=g.style.moonAndMode.w>=2?
        (g.style.moonAndMode.w==4?RtrVertexBaselineResponse(r,r.transmission==0):RtrHostResponseSampleRgb(r.baseline)):
        (r.baseline.x*r.baseline.x+r.baseline.y*g.fogControl.w).xxx;
    if((e.ownerFlags.w&RtrWorldDirect)!=0){
        float3 gain=e.direct.rgb;
        if(RtrCompactWorld()&&all(world.view.xy==g.grid.xy))gain=RtrUnpackResponse(RtrPackResponse(gain));
        response*=gain;
    }
    if(g.style.moonAndMode.w>=2)response=RtrWorldLinear(response);
    float3 emission=RtrSurfaceEmission(r);
    float3 radiance=r.albedo*r.diffuseWeight*response+emission;
    RTR_TIME_END(responseClock,WorldResponse)
    [branch]if((r.reliefTexture>=0||r.porosity>=0)&&r.transmission<.01)
    {
        RTR_TIME_BEGIN(labClock,rtrTimingLane)
        radiance=RtrWorldLabSurface(r,response,emission);
        RTR_TIME_END(labClock,WorldLab)
#ifdef RTR_WORLD_AUDIT
        if(!focusReference)FocusUniform(803,1);
#endif
    }
    else if(r.transmission==0&&any(r.albedo>0)&&(any(r.finish!=1)||r.coat>0||r.phosphor>0||world.weather.z>.01)){
        RTR_TIME_BEGIN(finishClock,rtrTimingLane)
        float3 base=RtrWorldDisplay(r.albedo);
        float3 display=RtrWorldDisplay(response)*(base*r.finish+r.coat*(1-.65*base))+base*r.phosphor*float3(.34,1.26,.92);
        radiance=RtrWorldLinear(RtrRainFilm(r,display))+emission;
        RTR_TIME_END(finishClock,WorldFinish)
#ifdef RTR_WORLD_AUDIT
        if(!focusReference)FocusUniform(804,1);
#endif
    }
    RTR_TIME_BEGIN(mediumClock,rtrTimingLane)
    radiance+=r.albedo*(round(15*saturate(r.mineral*r.visibility))/15);
    if((e.ownerFlags.w&RtrWorldIndirect)!=0)radiance+=(e.indirect.rgb+flux)*r.albedo;
    if((e.ownerFlags.w&RtrWorldSpecular)!=0)radiance+=clamp(e.specular.rgb,0,.12);
    // A disabled spherical range with positive extinction means camera air,
    // not a missing fog layer. Immersed rays receive their own optical segment.
    if(g.exteriorMedium.w>0&&g.fogRanges.x>1e30){
        float shelter=round(15*saturate((1-r.skyLevel*r.skyLevel)*r.visibility*world.zenith.w))/15;
        radiance=lerp(g.exteriorMedium.rgb*(1-.93*shelter),radiance,exp(-g.exteriorMedium.w*r.distance));
    }
    if(any(world.liquid.xyz>0)){
        float3 source=world.liquid.w>0?world.fogColor.rgb:0;
        radiance=lerp(source,radiance,exp(-min(80.,r.distance*world.liquid.xyz)));
    }
#ifndef RTR_INTERNAL_GPU_TIMING
    return RtrWorldFinite(RtrWorldFill(r,RtrWorldEdge(radiance,RtrWorldFogWeight(r.position))),0);
#else
    RTR_TIME_END(mediumClock,WorldMedium)
    RTR_TIME_BEGIN(edgeClock,rtrTimingLane)
    float3 edged=RtrWorldEdge(radiance,RtrWorldFogWeight(r.position));
    RTR_TIME_END(edgeClock,WorldEdgeFog)
    RTR_TIME_BEGIN(fillClock,rtrTimingLane)
    float3 filled=RtrWorldFill(r,edged);
    RTR_TIME_END(fillClock,WorldFill)
#ifdef RTR_WORLD_AUDIT
    if(!focusReference){
        FocusUniform(802,1);FocusSample(832+FocusBucket(FocusPeak(filled-edged)));
        FocusSample(840+FocusBucket(FocusPeak(edged-radiance)));
        FocusSample(848+FocusBucket(FocusPeak(emission)));
        FocusSample(856+FocusBucket(FocusPeak(flux)));
    }
#endif
    return RtrWorldFinite(filled,0);
#endif
}

bool RtrWorldOwner(RtrWorldEvidence e,RtrReceiver r,uint required){
    return (e.ownerFlags.w&required)==required&&all(e.ownerFlags.xyz==uint3(r.instance,r.geometry,r.primitive));
}
bool RtrWorldUseSecondary(uint flags,uint2 cell,uint2 pixel){
    if(!(flags&RtrWorldExtra))return false;
    bool primaryMember=(flags&RtrWorldSubset)!=0?
        ((flags>>16)&RtrWorldBit(pixel-RtrWorldCellBegin(cell)))!=0:
        all(pixel==RtrWorldCenter(cell))&&(flags&RtrWorldCurrent)!=0;
    return !primaryMember;
}
uint RtrWorldCompatibleSignals(RtrWorldEvidence a,RtrWorldEvidence b){
    uint common=a.ownerFlags.w&b.ownerFlags.w&7u;
    if(a.direct.w!=b.direct.w||any(abs(a.direct.rgb-b.direct.rgb)>.035*max(1,max(a.direct.rgb,b.direct.rgb))))common&=~RtrWorldDirect;
    if(any(abs(a.indirect.rgb-b.indirect.rgb)>.045*max(.15,max(a.indirect.rgb,b.indirect.rgb))))common&=~RtrWorldIndirect;
    if(any(abs(a.specular.rgb-b.specular.rgb)>.03*max(.15,max(a.specular.rgb,b.specular.rgb))))common&=~RtrWorldSpecular;
    return common;
}
// 0 = absent or wrong owner, 1 = check the raster centre, 2 = exact owner.
// This result is independent of whether the receiver reused basic lighting.
RtrWorldEvidence RtrWorldRead(RtrReceiver r,uint2 pixel,bool opaque,out uint fluxRoute,bool classify=false,uint missRoute=0xffffffffu){
    fluxRoute=RtrWorldHasFlux()?1u:0u;
#ifdef RTR_ALIGNED_RECEIVER
    // Native sample position is the current raster point. The host does
    // not allocate a coarse evidence atlas for this pipeline.
    return RtrWorldEvaluate(r,pixel,true);
#else
    uint retain=0;
    float3 retainedSignal=0;
#ifdef RTR_WORLD_TRIAL
    if(WorldTrial()==8||WorldTrial()==19)return (RtrWorldEvidence)0;
#endif
    RTR_TIME_BEGIN(lookup,rtrTimingLane)
#ifdef RTR_WORLD_AUDIT
    uint lookupStart=RtrTimingClock();auditRoute=1;AuditSum(60,1);
    ledgerReads=pressureHeaders+pressurePayloads;ledgerExtra=ledgerArea=0;
    focusReject=!opaque?(focusPartial?4u:5u):6u;
    focusMaterial=r.transmission!=0?0:r.reliefTexture>=0?1:r.porosity>=0?2:
        (r.coverageTraits&RtrSolidMaskHit)!=0?3:(r.coverageTraits&RtrPointEdgeReceiver)!=0?4:5;
    auditReason=!opaque?61:62;
    if(!opaque)AuditSum(61,1);else if(all(g.grid.xy==world.view.xy))AuditSum(62,1);else AuditSum(63,1);
    AuditWave(160,opaque);
#endif
    if(missRoute!=0xffffffffu)fluxRoute=missRoute;
    else if(opaque&&any(g.grid.xy!=world.view.xy)){
        uint2 cell=RtrWorldCell(pixel);
        uint2 center=RtrWorldCenter(cell);
#ifdef RTR_WORLD_AUDIT
        RTR_TIME_BEGIN(packetTime,rtrTimingLane)
#endif
        uint index=RtrWorldEvidenceIndex(cell);
#ifdef RTR_PAGE_CLASSIFY
        RtrWorldEvidence e=(RtrWorldEvidence)0;e.ownerFlags=rtrPageHeader;
#else
        RtrWorldEvidence e=RtrPacketHeader(index);
#endif
        if((e.ownerFlags.w&RtrWorldFluxPresent)==0)fluxRoute=0;
        else if((e.ownerFlags.w&RtrWorldCurrent)!=0)
            fluxRoute=all(e.ownerFlags.xyz==uint3(r.instance,r.geometry,r.primitive))?2u:0u;
#ifdef RTR_WORLD_AUDIT
        PressureSum(290,1);
        AuditDetail(4,e.ownerFlags);
#endif
        bool extra=false;
        // Packet selection is by actual footprint, not just primitive. A
        // joined neighbour can belong to the primary and a disconnected
        // island with the same primitive can belong to the secondary.
#ifdef RTR_PAGE_PIPELINE
        bool spare=false;
        if((e.ownerFlags.w&RtrWorldSpare)!=0&&RtrWorldUseSecondary(e.ownerFlags.w|RtrWorldExtra,cell,pixel)){
            uint spareIndex=RtrSpareIndex(cell);
            RtrWorldEvidence third=RtrPacketHeader(spareIndex);
            if((third.ownerFlags.w>>16)&RtrWorldBit(pixel-RtrWorldCellBegin(cell))){
                e=third;index=spareIndex;extra=spare=true;
            }
        }
        if(!spare)
#endif
        if(RtrWorldUseSecondary(e.ownerFlags.w,cell,pixel)){
            index+=g.grid.x*g.grid.y;e=RtrPacketHeader(index);
            extra=true;
#ifdef RTR_WORLD_AUDIT
            PressureSum(291,1);
            ++auditEvidence;AuditSum(455,1);
#endif
        }
        bool subset=(e.ownerFlags.w&RtrWorldSubset)!=0;
        bool baseOnly=(e.ownerFlags.w&RtrWorldBaseOnly)!=0;
        bool member=true,edge=false;
#ifdef RTR_WORLD_AUDIT
        bool inMask=true;
        ledgerExtra=uint(extra);ledgerArea=extra?countbits(e.ownerFlags.w>>16):0;
        if(extra){Ledger(33+8*ledgerArea,1);ledgerWord|=1u<<15;}
        focusPrediction=uint((t_WorldHeads[pixel]==RtrWorldNull)&&
            (((t_WorldEvidence[RtrPacketStart(RtrWorldEvidenceIndex(cell))].w&(RtrWorldSupport|RtrWorldBaseOnly))!=0)||all(pixel==center)));
#endif
        if(subset){
            uint2 lo=RtrWorldCellBegin(cell);
            center=lo+RtrWorldOffset((e.ownerFlags.w>>8)&15u);
            member=((e.ownerFlags.w>>16)&RtrWorldBit(pixel-lo))!=0;
            edge=member&&(e.ownerFlags.w&RtrWorldJoinedEdge)!=0&&all(e.ownerFlags.xy==uint2(r.instance,r.geometry))&&e.ownerFlags.z!=r.primitive;
#ifdef RTR_WORLD_AUDIT
            AuditSum(305,1);AuditSum(306,uint(!member));
            inMask=member;
            AuditSum(307,uint(!baseOnly&&member&&any(pixel!=center)&&!RtrWorldCanShare(r)));
#endif
            // The producer proved connectivity. Recheck the actual local
            // material/coverage at consumption; never infer it from one texel.
            if(!baseOnly&&member&&any(pixel!=center))member=RtrWorldCanShare(r);
        }
#ifdef RTR_WORLD_AUDIT
        RTR_TIME_END(packetTime,WorldPacket) ++auditEvidence;
        AuditDetail(5,e.ownerFlags);AuditDetail(6,uint4(center,uint(member)|(uint(edge)<<1)|(uint(extra)<<2)|(uint(subset)<<3),RtrWorldEvidenceIndex(cell)));
        AuditU(32,e.ownerFlags);
        uint why=(e.ownerFlags.w&RtrWorldCurrent)==0?64u:(e.ownerFlags.w&RtrWorldOpaque)==0?65u:
            e.ownerFlags.x!=r.instance?66u:e.ownerFlags.y!=r.geometry?67u:!member||(e.ownerFlags.z!=r.primitive&&!edge)?68u:69u;
        auditReason=why;AuditOne(why);AuditU(28,uint4(center,why,RtrWorldEvidenceIndex(cell)));
        if(any(RtrWorldCell(center)!=cell))AuditSum(14,1);
        AuditWave(166,why==69);
#endif
        bool owner=RtrWorldOwner(e,r,RtrWorldCurrent|RtrWorldOpaque);
#ifdef RTR_WORLD_AUDIT
        focusReject=(e.ownerFlags.w&RtrWorldCurrent)==0?7:(e.ownerFlags.w&RtrWorldOpaque)==0?8:
            e.ownerFlags.x!=r.instance?9:e.ownerFlags.y!=r.geometry?10:!inMask?11:!member?12:13;
        FocusAdd(460+uint(extra)+2*uint(subset)+4*uint(baseOnly)+8*uint(edge),1);
        FocusUniform(42,uint(extra));
#endif
        bool usable=member&&(edge||owner);
        bool candidate=usable&&(all(center==pixel)||baseOnly||(e.ownerFlags.w&RtrWorldSupport)!=0);
        [branch]if(candidate)RtrPacketValues(index,e);
#ifdef RTR_WORLD_AUDIT
        PressureSum(295,uint(candidate));
        if(candidate)PressureAdd(304+(e.ownerFlags.w&7u),1);
        // Preserve the rejected packet for the audit only. Do not bill its
        // counterfactual payload as a production read.
        if(!candidate&&(usable||auditRow!=0)){
            focusReference=true;RtrPacketValues(index,e);focusReference=false;
        }
        AuditF(33,e.direct);AuditF(34,e.indirect);AuditF(35,e.specular);AuditF(36,e.support);
        if(usable){
#else
        [branch]if(candidate){
#endif
            if(all(center==pixel)){
#ifdef RTR_WORLD_AUDIT
                if(extra){AuditSum(456,1);Ledger(34+8*ledgerArea,1);
                    Ledger(38+8*ledgerArea,uint(auditHasLayer));ledgerWord|=1u<<16;}
                auditRoute=2;AuditSum(70,1);AuditWork(155);
                FocusRoute(1,r.distance);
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
            bool supported=(e.ownerFlags.w&RtrWorldSupport)!=0;
            bool maskVeto=false;
            uint compatible=e.ownerFlags.w&7u;
#ifdef RTR_WORLD_AUDIT
            focusReject=14;
#endif
            if(baseOnly&&subset&&owner){
                supported=RtrWorldMaskBridge(r,asuint(e.direct.w));
#ifdef RTR_WORLD_AUDIT
                AuditSum(231,1);AuditSum(232,uint(!supported));
                if(!supported)focusReject=15;
#endif
                // A comparable point may veto reuse at a lighting break. Never
                // use the neighbour as a source or interpolate across a hole.
                if(supported){
                    int2 toward=int2(cell)+int2(sign(int2(pixel)-int2(center)));
                    uint2 adjacent=uint2(clamp(toward,int2(0,0),int2(g.grid.xy)-1));
                    uint neighbor=RtrWorldEvidenceIndex(adjacent);
                    RtrWorldEvidence n=RtrPacketHeader(neighbor);
#ifdef RTR_WORLD_AUDIT
                    PressureSum(292,1);
#endif
                    [branch]if(RtrWorldOwner(n,r,RtrWorldCurrent|RtrWorldOpaque)){
                        RtrPacketValues(neighbor,n);
#ifdef RTR_WORLD_AUDIT
                        PressureSum(296,1);
#endif
                        n.direct.w=e.direct.w;
                        compatible=RtrWorldCompatibleSignals(e,n);
                        supported=compatible==(e.ownerFlags.w&7u);
                        maskVeto=!supported;
#ifdef RTR_WORLD_AUDIT
                        AuditSum(233,uint(!supported));
                        if(!supported)focusReject=16;
#endif
                    }
                }
            }
#ifdef RTR_WORLD_AUDIT
            uint fail=uint(!supported)|(uint(!(centerDistance>0))<<1)|
                (uint(!(length(shift)<=e.support.w))<<2)|(uint(!(dot(e.support.xyz,r.normal)>.99999))<<3)|
                (uint(!(abs(baseline.x-r.baseline.x)<.008))<<4)|(uint(!(abs(baseline.y-r.baseline.y)<.008))<<5);
            AuditU(29,uint4(fail,asuint(denominator),asuint(centerDistance),asuint(length(shift))));
            if(fail!=0&&(fail&1u)==0)focusReject=16+firstbitlow(fail);
            FocusAdd(544+fail,1);
            FocusSample(608+FocusBucket(abs(1-dot(e.support.xyz,r.normal))));
            FocusSample(616+FocusBucket(max(abs(baseline.x-r.baseline.x),abs(baseline.y-r.baseline.y))));
            FocusSample(624+FocusBucket(length(shift)-e.support.w));
            AuditF(30,float4(dot(e.support.xyz,r.normal),abs(baseline-r.baseline),e.support.w));AuditF(31,float4(shift,0));
            if(fail!=0){auditReason=71+firstbitlow(fail);AuditOne(auditReason);}
            AuditDetail(7,uint4(fail,asuint(length(shift)),asuint(e.support.w),asuint(dot(e.support.xyz,r.normal))));
            if((fail&1)==0){[unroll]for(uint b=1;b<6;b++)AuditSum(80+b,(fail>>b)&1u);}
            AuditWave(172,fail==0);
#endif
            bool spatial=centerDistance>0&&length(shift)<=e.support.w&&dot(e.support.xyz,r.normal)>.99999;
            bool responseMatches=all(abs(baseline-r.baseline)<.008);
#ifdef RTR_DISPLAY_TILE
            // No extrapolation across masks, texture holes, seams or an
            // unresolved lighting boundary. Never blend rebased and raw gain.
            if(!responseMatches&&supported&&spatial&&owner&&!baseOnly&&!edge&&
               RtrWorldCanShare(r)&&RtrRebaseDiffuse(r,e)){
#ifdef RTR_PAGE_PIPELINE
                RtrBatchSum(30,1);
#endif
                return e;
            }
#endif
#ifdef RTR_DIAG_BASELINE
            // Counterfactual only: isolate host response mismatch while
            // retaining exact primitive, footprint, opacity and spatial checks.
            if(WorldTrial()==1&&owner&&candidate&&!baseOnly&&!edge)responseMatches=true;
#endif
            if(supported&&spatial&&responseMatches){
                if(subset){
                    // Partial footprints cannot serve as interpolation bridges.
                    // Keep the native display pixel's material, depth and ID.
                    e.ownerFlags.z=r.primitive;
#ifdef RTR_WORLD_AUDIT
                    auditRoute=3;AuditSum(77,1);AuditSum(457,uint(!extra&&!baseOnly));AuditSum(458,uint(extra));if(edge)AuditSum(459,1);
                    if(extra){Ledger(35+8*ledgerArea,1);Ledger(38+8*ledgerArea,uint(auditHasLayer));ledgerWord|=2u<<16;}
                    AuditSum(234,uint(baseOnly));
                    FocusRoute(2,r.distance);
#endif
                    RTR_TIME_END(lookup,WorldSupportHit)
                    return e;
                }
#ifdef RTR_WORLD_AUDIT
                RTR_TIME_BEGIN(neighborTime,rtrTimingLane) ++auditEvidence;
#endif
                int2 nearCell=int2(cell)+int2(sign(int2(pixel)-int2(center)));
                nearCell=clamp(nearCell,int2(0,0),int2(g.grid.xy)-1);
                uint neighbor=RtrWorldEvidenceIndex(uint2(nearCell));
                RtrWorldEvidence n=RtrPacketHeader(neighbor);
#ifdef RTR_WORLD_AUDIT
                PressureSum(293,1);
#endif
                // A diagonal must not bridge a hole between two isolated cells.
                bool connected=nearCell.x==int(cell.x)||nearCell.y==int(cell.y);
                if(!connected){
#ifdef RTR_WORLD_AUDIT
                    AuditSum(389,1);
                    PressureSum(294,1);
#endif
                    uint4 link=RtrPacketHeader(RtrWorldEvidenceIndex(uint2(nearCell.x,cell.y))).ownerFlags;
                    connected=all(link.xyz==e.ownerFlags.xyz)&&(link.w&(RtrWorldSupport|RtrWorldSubset))==RtrWorldSupport;
                }
                bool compare=connected&&(n.ownerFlags.w&RtrWorldSubset)==0&&RtrWorldOwner(n,r,RtrWorldCurrent|RtrWorldSupport|RtrWorldOpaque);
                bool interpolate=(uint(world.minerals.w)&4u)!=0;
#ifdef RTR_WORLD_TRIAL
                if(WorldTrial()==24){RTR_TIME_END(lookup,WorldSupportHit) return e;}
#endif
                [branch]if(compare&&interpolate)RtrPacketValues(neighbor,n);
#ifdef RTR_WORLD_AUDIT
                PressureSum(297,uint(compare&&interpolate));
                if(!compare||!interpolate){focusReference=true;RtrPacketValues(neighbor,n);focusReference=false;}
#endif
                uint blend=compare&&interpolate?RtrWorldCompatibleSignals(e,n):0;
                bool same=blend!=0;
                float weight=saturate(length(float2(pixel)-float2(center))/
                    max(1,length(float2(RtrWorldCenter(uint2(nearCell)))-float2(center))));
#ifdef RTR_WORLD_AUDIT
                auditRoute=same?4:3;AuditSum(77,1);AuditSum(78,uint(same));
                FocusRoute(same&&(uint(world.minerals.w)&4u)!=0?3:2,r.distance);
                FocusAdd(476+uint(!connected)+uint((n.ownerFlags.w&RtrWorldSubset)!=0)*2+
                    uint(!RtrWorldOwner(n,r,RtrWorldCurrent|RtrWorldSupport|RtrWorldOpaque))*4+
                    uint(blend!=(e.ownerFlags.w&7u))*8,1);
                RTR_TIME_END(neighborTime,WorldNeighbor)
                if(!RtrWorldOwner(n,r,RtrWorldCurrent|RtrWorldSupport|RtrWorldOpaque))AuditSum(79,1);
                else if(!same)AuditSum(80,1);
                AuditU(37,uint4(nearCell,asuint(weight),uint(same)));AuditU(38,n.ownerFlags);
                AuditF(39,float4(max(abs(e.direct.r-n.direct.r),max(abs(e.direct.g-n.direct.g),abs(e.direct.b-n.direct.b))),
                    length(e.indirect.xyz-n.indirect.xyz),length(e.specular.xyz-n.specular.xyz),n.direct.w));
#endif
                if(same&&(uint(world.minerals.w)&4u)!=0){
                    // Project the actual current hit onto this proven sheet.
                    // Camera movement changes these distances, not the identity
                    // of the receiving surface. No previous-frame color is read.
                    if((uint(world.minerals.w)&8u)!=0){
                        float3 ray=RtrCameraDirection(RtrWorldLightingPosition(RtrWorldCenter(uint2(nearCell))));
                        float cosN=dot(ray,r.geometricNormal);
                        if(abs(cosN)>1e-6){
                            float3 delta=ray*(centerDistance*denominator/cosN)-centerDirection*centerDistance;
                            weight=saturate(dot(shift,delta)/max(1e-12,dot(delta,delta)));
                        }
                    }
                    if(blend&RtrWorldDirect)e.direct.rgb=lerp(e.direct.rgb,n.direct.rgb,weight);
                    if(blend&RtrWorldIndirect)e.indirect.rgb=lerp(e.indirect.rgb,n.indirect.rgb,weight);
                    if(blend&RtrWorldSpecular)e.specular.rgb=lerp(e.specular.rgb,n.specular.rgb,weight);
                }
                // An incompatible *neighbor* does not invalidate a confirmed
                // footprint integral. Keep this cell's own low-frequency value.
                RTR_TIME_END(lookup,WorldSupportHit)
                return e;
            }
            // The unit-albedo bounce is independent of the host baseline.
            // A failed alpha bridge, invalid projection or changed surface
            // cannot retain ANY signal. Direct and specular share sun rays.
#if defined(RTR_ENABLE_PARTIAL_RETAIN) && !defined(RTR_DIAG_NO_RETAIN) && !defined(RTR_DISPLAY_TILE)
            if(candidate&&owner&&spatial&&(supported||maskVeto)&&!edge){
                if((compatible&RtrWorldIndirect)&&(g.publication.w&0x08000000u)&&g.grid.w!=0){
                    retain=RtrWorldIndirect;retainedSignal=e.indirect.rgb;
                }else if(maskVeto&&responseMatches&&(compatible&RtrWorldDirect)&&
                         ((g.grid.z&16u)==0||(compatible&RtrWorldSpecular))&&all(e.specular.rgb==0)){
                    retain=RtrWorldDirect;retainedSignal=e.direct.rgb;
                }
            }
#endif
        }
    }
#ifdef RTR_WORLD_AUDIT
    FocusRoute(0,r.distance);
    if(ledgerExtra){Ledger(36+8*ledgerArea,1);Ledger(37+8*ledgerArea,uint(retain!=0));}
    // 18 reasons [4,21] x 3 words occupy [168,221]. Shadow marginal
    // distributions start at 224. Invalid reasons go to the guard word.
    uint rejection=168+3*(clamp(focusReject,4u,21u)-4u);
    Ledger(222,uint(focusReject<4||focusReject>21));
    Ledger(rejection,1);Ledger(rejection+1,pressureHeaders+pressurePayloads-ledgerReads);
    Ledger(rejection+2,uint(retain!=0));
    if(opaque)ledgerWord|=(uint(retain==RtrWorldDirect)+2*uint(retain==RtrWorldIndirect))<<18;
    AuditSum(86,1);AuditWork(157);if(rtrTimingLane)AuditSum(158,RtrTimingClock()-lookupStart);
    AuditOne(308+(auditReason==61?0u:auditReason==62?1u:auditReason<=65?2u:auditReason<=68?3u:auditReason==71?4u:5u));
#endif
#ifdef RTR_TRIAL_QUEUE
    return (RtrWorldEvidence)0;
#else
    if(classify)return (RtrWorldEvidence)0;
#ifdef RTR_WORLD_TRIAL
    if(WorldTrial()==2)return (RtrWorldEvidence)0;
#endif
    RTR_TIME_END(lookup,WorldReadRejected)
#ifdef RTR_WORLD_AUDIT
    PressureWave(16);
    uint concurrency=WaveActiveCountBits(true);
    ledgerLane=concurrency;uint4 priorWork=ledgerWork;
    uint category=retain==RtrWorldIndirect?6u:retain==RtrWorldDirect?7u:focusReject==4?0u:focusReject==5?1u:
        focusReject==6?2u:ledgerExtra?3u:focusReject<14?4u:5u;
    uint evalBegin=RtrTimingClock();
    FocusAdd(1018,uint(retain==RtrWorldIndirect));FocusAdd(1019,uint(retain==RtrWorldDirect));
    RtrWorldEvidence recovered=RtrWorldEvaluate(r,pixel,true,retain,retainedSignal);
    uint elapsed=RtrTimingClock()-evalBegin;
    LedgerEval(category,priorWork,elapsed);
    if(WaveIsFirstLane())PressureAdd(88+min(concurrency,64u),elapsed);
    return recovered;
#else
    return RtrWorldEvaluate(r,pixel,true,retain,retainedSignal);
#endif
#endif
#endif
}

#ifdef RTR_PAGE_LAYERED
static RtrWorldLayer rtrRunnerUp;
static bool rtrHasRunnerUp=false,rtrExhausted=false;
#endif
bool RtrWorldNextList(uint head,RtrWorldLayer opaque,RtrWorldLayer previous,bool hasPrevious,out RtrWorldLayer next){
    next=(RtrWorldLayer)0;bool found=false;
#ifdef RTR_PAGE_LAYERED
    // The first scan already touched all nodes. Retain the next strictly
    // ordered surface, never another sample of the same depth/identity.
    if(rtrHasRunnerUp&&hasPrevious&&RtrWorldLater(rtrRunnerUp,previous)){
        next=rtrRunnerUp;rtrHasRunnerUp=false;return true;
    }
    if(rtrExhausted)return false;
    rtrHasRunnerUp=false;
#endif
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
#ifdef RTR_PAGE_LAYERED
        if(!found||RtrWorldLater(next,candidate)){
            if(found){rtrRunnerUp=next;rtrHasRunnerUp=true;}
            next=candidate;found=true;
        }else if(RtrWorldLater(candidate,next)&&(!rtrHasRunnerUp||RtrWorldLater(rtrRunnerUp,candidate))){
            rtrRunnerUp=candidate;rtrHasRunnerUp=true;
        }
#else
        if(!found||RtrWorldLater(next,candidate)){next=candidate;found=true;}
#endif
    }
#ifdef RTR_PAGE_LAYERED
    rtrExhausted=!rtrHasRunnerUp;
#endif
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

float3 RtrWorldFluxAt(uint2 pixel,uint3 owner,uint route){
#ifdef RTR_WORLD_AUDIT
    FocusAdd(44+route,1);
#endif
    [branch]if(!route)return 0;
    uint2 cell=RtrWorldCell(pixel);
    float3 light=t_WorldFlux[cell].rgb;
    // A bed packet is not a flux certificate. Check the true raster centre
    // when its identity is unknown and never lend bed light to the glass.
    [branch]if(route==1&&any(light>0)){
        uint2 center=RtrWorldCenter(cell);
        if(any(t_WorldIds[center].xyz!=owner))return 0;
    }
    return light;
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
#ifdef RTR_WORLD_AUDIT
groupshared uint pressureOriginal[64];
#endif
uint2 RtrWorldOrder(uint2 pixel,uint lane){
    if(lane<2)rtrTileHeads[lane]=0;
    bool cheap=false;
    if(all(pixel<world.view.xy)&&t_WorldHeads[pixel]==RtrWorldNull){
        uint2 cell=RtrWorldCell(pixel);
        uint4 flags=t_WorldEvidence[RtrPacketStart(RtrWorldEvidenceIndex(cell))];
        cheap=(flags.w&(RtrWorldSupport|RtrWorldBaseOnly))!=0||all(pixel==RtrWorldCenter(cell));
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
#ifdef RTR_WORLD_AUDIT
    GroupMemoryBarrierWithGroupSync();
    pressureBefore=pressureOriginal[src];
#endif
    return (pixel&~7u)+uint2(src%8,src/8);
}

#if defined(RTR_WORLD_TRIAL) && !defined(RTR_TRIAL_QUEUE)
void RtrQueueFinished(uint2 pixel){
    if(WorldTrial()!=18)return;
    uint written=WaveActiveCountBits(true),sum=WaveActiveSum(pixel.x+pixel.y*world.view.x);
    if(WaveIsFirstLane()){
        uint old;u_Work.InterlockedAdd(4,written,old);u_Work.InterlockedAdd(40,sum,old);
    }
}
#else
#define RtrQueueFinished(pixel)
#endif
#ifdef RTR_DISPLAY_TILE
#include "RtrWorldBatch.hlsli"
void RtrWorldShadeJob(uint2 pixel,bool resolvedMiss,uint knownFlux){
#ifdef RTR_PAGE_LAYERED
    rtrHasRunnerUp=rtrExhausted=false;
#endif
#else
[numthreads(8,8,1)]
void main(uint2 pixel:SV_DispatchThreadID,uint lane:SV_GroupIndex){
#ifdef RTR_WORLD_AUDIT
    uint orderStart=RtrTimingClock();
    pressureAfter=WaveReadLaneFirst(lane);pressureBefore=pressureAfter;
    pressureOriginal[lane]=pressureBefore;
#endif
#ifdef RTR_WORLD_TRIAL
    // R second pass: read a compact list of original coordinates. Never
    // reorder the indirect dispatch, whose tail includes inactive lanes.
#ifndef RTR_TRIAL_QUEUE
    if(WorldTrial()==18){
        uint ticket=(pixel.y/8*256+pixel.x/8)*64+lane;
        uint length=u_Work.Load(0);
        if(ticket>=length)return;
        if(lane==0){uint old;u_Work.InterlockedAdd(32,min(64u,length-ticket),old);}
        uint flat=u_Work.Load(64+4*ticket);
        if(flat>=world.view.x*world.view.y){uint ignored;u_Work.InterlockedAdd(12,1,ignored);return;}
        pixel=uint2(flat%world.view.x,flat/world.view.x);
    }
#endif
    if(WorldTrial()==9){
        if(all(pixel<world.view.xy)){
            uint4 owner=t_WorldIds[pixel];u_WorldColor[pixel]=float4(0,0,0,owner.x!=RtrWorldNull);
            u_WorldDepth[pixel]=owner.x==RtrWorldNull?0:asfloat(owner.w);
        }
        return;
    }
    // H never dispatches the grid producer, so there are no ordering flags to read.
    if(WorldTrial()!=8 && WorldTrial()!=11 && WorldTrial()!=18 && WorldTrial()!=19)
#endif
#ifndef RTR_ALIGNED_RECEIVER
    if(any(g.grid.xy!=world.view.xy))pixel=RtrWorldOrder(pixel,lane);
#endif
    if(any(pixel>=world.view.xy))return;
#endif
#if defined(RTR_ALIGNED_RECEIVER)
    RtrBatchSum(5,1);
#endif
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
    PressureStart(world.view.xy,pixel,world.view.z,(world.bounceReady.w&8u)!=0);
    AuditStart(pixel,world.view.xy,world.view.z);AuditU(10,uint4(RtrWorldCenter(RtrWorldCell(pixel)),world.view.w,head));
    auditHasLayer=head!=RtrWorldNull;
    uint2 fluxCell=RtrWorldCell(pixel);
    // One independent publication witness per grid cell, even for sky,
    // occluded beds or early optical exits. Not a production packet load.
    if(any(g.grid.xy!=world.view.xy)&&all(pixel==RtrWorldCenter(fluxCell))){
        uint at=RtrWorldEvidenceIndex(fluxCell);
        if(t_WorldEvidence[RtrPacketStart(at)].w&RtrWorldExtra){
            uint flags=t_WorldEvidence[RtrPacketStart(at+g.grid.x*g.grid.y)].w;
            uint size=countbits(flags>>16);Ledger(32+8*size,1);ledgerWord|=size<<10;
        }
    }
    bool fluxCenter=RtrWorldHasFlux()&&all(pixel==RtrWorldCenter(fluxCell));
    if(fluxCenter)fluxCenter=any(t_WorldFlux[fluxCell].rgb>0);
    FocusUniform(47,uint(fluxCenter));
    AuditU(56,uint4(world.view.xy,pixel));AuditU(57,opaque.ids);
    AuditWave(178,head!=RtrWorldNull);if(head==RtrWorldOverflow)AuditSum(87,1);
    if(head!=RtrWorldNull)AuditSum(88,1);
#endif
    RtrWorldLayer previous=(RtrWorldLayer)0;
    bool hasPrevious=false,hasDepth=false;
    float transmittance=1,depth=0;
    float3 color=0;
    float3 immersedTransmission=1;
#if RTR_WORLD_PLAIN
    // Selected only from this frame's native output mask. Raster layers,
    // cutout depth and ordinary partial transmission remain enabled.
    const bool opticalEnabled=false;
#else
    const bool opticalEnabled=(g.grid.z&64u)!=0
#ifdef RTR_WORLD_TRIAL
        &&WorldTrial()!=19
#endif
        ;
#endif
    const bool immersed=opticalEnabled&&g.cameraMediumSlots.x!=0&&g.cameraMediumSlots.x!=RtrWorldNull;
#ifdef RTR_WORLD_AUDIT
    AuditOne(314+(immersed?0u:head!=RtrWorldNull?1u:opaque.ids.x==RtrWorldNull?2u:3u));
#endif
#ifdef RTR_WORLD_TRIAL
    // J and O compare exactly the same opaque subset. J removes the complex
    // code at compile time; O retains it in the ordinary trial executable.
    if((WorldTrial()==10||WorldTrial()==15)&&(immersed||head!=RtrWorldNull)){
        u_WorldColor[pixel]=0;u_WorldDepth[pixel]=0;return;
    }
#endif
#ifdef RTR_TRIAL_QUEUE
    bool deferred=immersed||head!=RtrWorldNull;
    if(!deferred){
        if(opaque.ids.x==RtrWorldNull){u_WorldColor[pixel]=0;u_WorldDepth[pixel]=0;}
        else{
            RtrReceiver simple;
            deferred=!RtrWorldLoad(opaque,direction,simple);
            if(!deferred){
                uint fluxRoute;RtrWorldEvidence e=RtrWorldRead(simple,pixel,true,fluxRoute);
                deferred=(e.ownerFlags.w&RtrWorldCurrent)==0;
                if(!deferred){
                    u_WorldColor[pixel]=float4(RtrWorldColorOf(simple,e,RtrWorldFluxAt(pixel,opaque.ids.xyz,fluxRoute)),1);
                    u_WorldDepth[pixel]=asfloat(opaque.ids.w);
                }
            }
        }
    }
    uint count=WaveActiveCountBits(deferred),rank=WavePrefixCountBits(deferred),active=WaveActiveCountBits(true),first=0;
    uint sum=WaveActiveSum(deferred?pixel.y*world.view.x+pixel.x:0u);
    if(WaveIsFirstLane()){
        uint old;u_Work.InterlockedAdd(8,active-count,old);
        if(count)u_Work.InterlockedAdd(36,sum,old);
        if(count){u_Work.InterlockedAdd(0,count,first);u_Work.InterlockedMax(20,(first+count+16383)/16384,old);}
    }
    first=WaveReadLaneFirst(first);
    if(deferred)u_Work.Store(64+4*(first+rank),pixel.y*world.view.x+pixel.x);
    return;
#elif defined(RTR_TRIAL_OPAQUE)
    RtrReceiver simple;
    if(opaque.ids.x!=RtrWorldNull&&(RtrWorldLoad(opaque,direction,simple)||RtrWorldFallback(opaque,direction,simple))){
        uint fluxRoute;RtrWorldEvidence e=RtrWorldRead(simple,pixel,true,fluxRoute);
        u_WorldColor[pixel]=float4(RtrWorldColorOf(simple,e,RtrWorldFluxAt(pixel,opaque.ids.xyz,fluxRoute)),1);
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
                    // MC insets visible water polygons by .001 along the block
                    // axis; the closed, quantized volume has no polygon offset.
                    // Project that displacement onto this ray. Glass and other
                    // camera rows keep the original strict contact tolerance.
                    bool inset=(t_WorldDrawMask[r.instance]&32u)!=0;
                    RayDesc aperture;aperture.Origin=g.cameraNear.xyz;aperture.Direction=direction;
                    const float tolerance=RtrOpticalContactTolerance(r.distance);
                    float reach=tolerance;
                    if(inset){
                        float axis=abs(r.geometricNormal.y)>.0001?abs(r.geometricNormal.y):1.;
                        float cosine=max(.00001,abs(dot(r.geometricNormal,direction)));
                        reach+=min(1.,(.001+(.5/4096.))*axis/cosine);
                    }
                    aperture.TMin=max(g.gi.z,r.distance-reach);
                    aperture.TMax=r.distance+tolerance;
                    if(!inset||(uint(world.minerals.w)&1u)!=0){
                        trace=RtrFirstMedium(aperture,hit)&&hit.surface!=0&&(t_SurfaceMaterials[hit.surface-1].mediumPriorityPlusOne&255u)!=0;
                        if(trace&&inset){
                            float3 outward=RtrOpticalOutward(hit.instance,hit.geometry,hit.primitive);
                            hit.entering=dot(outward,direction)<0;
                            trace=hit.entering&&dot(outward,r.geometricNormal)>.999&&
                                (t_SurfaceMaterials[hit.surface-1].mediumPriorityPlusOne&256u)==0&&
                                any(t_InstanceAttributes[hit.instance].surfaceVisibility.yz!=0);
                        }
                    }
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
                    RtrQueueFinished(pixel);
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
                // Only the water profile publishes scrolling optical normals.
#ifdef RTR_WORLD_AUDIT
                if(fluxCenter){FocusUniform(48,1);fluxCenter=false;}
#endif
                // Its traced radiance already includes transmitted bed light;
                // applying the raster water tint alpha would mix in a second bed.
                bool water=any(t_InstanceAttributes[hit.instance].surfaceVisibility.yz!=0);
                // The matched interface has already resolved both lobes. The
                // raster pass rejected holes; retain only the section fade.
                float covered=saturate(r.visibility);
                bool stained=any(t_SurfaceMaterials[hit.surface-1].extinction>0);
                float3 optical=RtrWorldOpticalDisplay(RtrWorldFinite(signal.rgb,0),water,stained,signal.a,direction);
                color+=transmittance*covered*optical;
                transmittance*=1-covered;
                previous=layer;hasPrevious=true;
                continue;
            }
        }
        if(valid){
            float alpha=saturate(layer.coverage);
            float passed=1-alpha;
            if(partial)passed+=alpha*saturate(r.transmission);
#ifdef RTR_WORLD_AUDIT
            focusPartial=partial;focusPrediction=2;
#endif
#ifdef RTR_WORLD_TRIAL
            // V: same owner check as the reference path, scheduled before the
            // integrator. W is its late-load control, not the sparse A path.
            float3 earlyFlux=0;
            if(WorldTrial()==22&&!partial&&RtrWorldHasFlux())
                earlyFlux=RtrWorldFluxAt(pixel,uint3(r.instance,r.geometry,r.primitive),1);
#endif
            RTR_TIME_BEGIN(readWorld,rtrTimingLane)
            uint fluxRoute;
#ifdef RTR_DISPLAY_TILE
            // Only a known single opaque miss can bypass the lookup. A
            // complex ticket never bypasses per-layer ownership or optics.
            RtrWorldEvidence evidence=RtrWorldRead(r,pixel,!partial&&head!=RtrWorldOverflow,fluxRoute,
                                                   false,resolvedMiss?knownFlux:0xffffffffu);
#else
            RtrWorldEvidence evidence=RtrWorldRead(r,pixel,!partial&&head!=RtrWorldOverflow,fluxRoute);
#endif
            RTR_TIME_END(readWorld,WorldRead)
#ifdef RTR_WORLD_AUDIT
            AuditWave(198,auditRoute==1);AuditWave(204,auditRoute==2);AuditWave(210,auditRoute>=3);
            AuditU(58,uint4(evidence.ownerFlags.xyz,evidence.ownerFlags.w));
#endif
#ifndef RTR_WORLD_AUDIT
            RTR_TIME_BEGIN(compose,rtrTimingLane)
#endif
            RTR_TIME_BEGIN(fluxTime,rtrTimingLane)
            float3 flux=0;
#ifdef RTR_WORLD_TRIAL
            if(WorldTrial()==22)flux=earlyFlux;
            else if(WorldTrial()==23&&!partial&&RtrWorldHasFlux())flux=RtrWorldFluxAt(pixel,uint3(r.instance,r.geometry,r.primitive),1);
            else if(WorldTrial()!=21)
#endif
            if(!partial)flux=RtrWorldFluxAt(pixel,uint3(r.instance,r.geometry,r.primitive),fluxRoute);
#ifdef RTR_WORLD_AUDIT
            if(rtrTimingLane){
                uint waitTicks=RtrTimingClock()-rtrStart_fluxTime;
                uint bucket=(partial?3u:fluxRoute)+4u*uint(auditRoute==1)+8u*uint(head!=RtrWorldNull);
                PressureAdd(576+bucket,1);PressureAdd(592+bucket,waitTicks);
                PressureAdd(608+bucket,uint(any(flux>0)));
                uint kind=head!=RtrWorldNull?2u:(r.coverageTraits&(RtrSolidMaskHit|RtrCoverageTexturedMask))!=0?1u:0u;
                uint group=4u*kind+(partial?3u:fluxRoute);
                PressureAdd(312+group,1);PressureAdd(324+group,waitTicks);
                PressureAdd(336+group,uint(any(flux>0)));
            }
#endif
            RTR_TIME_END(fluxTime,WorldFlux)
#ifdef RTR_WORLD_AUDIT
            // Counterfactuals must not inflate production calls or voxel work.
            bool timedLane=rtrTimingLane;rtrTimingLane=false;focusReference=true;
            if(!partial)AuditSum(390,1);
            if(!partial&&fluxCenter){FocusUniform(49,uint(any(flux>0)));fluxCenter=false;}
            if(!partial&&RtrWorldHasFlux()){
                float3 reference=all(t_WorldIds[RtrWorldCenter(fluxCell)].xyz==uint3(r.instance,r.geometry,r.primitive))?t_WorldFlux[fluxCell].rgb:0;
                FocusUniform(50,uint(any(reference!=flux)));
            }
            if(any(flux>0)){
                auditHasFlux=true;AuditSum(391,1);
                float3 fd=abs(RtrWorldColorOf(r,evidence,flux)-RtrWorldColorOf(r,evidence,0))*immersedTransmission*(transmittance*alpha);
                float peakFlux=max(fd.r,max(fd.g,fd.b));AuditOne(392+(peakFlux==0?0u:peakFlux<.001?1u:peakFlux<.01?2u:3u));
            }
            AuditF(59,float4(flux,transmittance*alpha));
            // Compare using this receiver's own material and flux. The shadow
            // result is never substituted into the displayed color or depth.
            if(auditRoute==1&&!partial&&head!=RtrWorldOverflow&&any(g.grid.xy!=world.view.xy)){
                uint refIndex=RtrWorldEvidenceIndex(RtrWorldCell(pixel));
                RtrWorldEvidence refPacket=RtrReadPacket(refIndex);
                if(RtrWorldUseSecondary(refPacket.ownerFlags.w,RtrWorldCell(pixel),pixel))
                    refPacket=RtrReadPacket(refIndex+g.grid.x*g.grid.y);
                if(RtrWorldOwner(refPacket,r,RtrWorldCurrent|RtrWorldOpaque)){
                    FocusAdd(864+focusReject,1);
                    uint equalMask=(refPacket.ownerFlags.w&evidence.ownerFlags.w&7u);
                    FocusAdd(896+equalMask,1);
                    if((equalMask&1)!=0)FocusAdd(904+FocusBucket(FocusPeak(refPacket.direct.rgb-evidence.direct.rgb)),1);
                    if((equalMask&2)!=0)FocusAdd(912+FocusBucket(FocusPeak(refPacket.indirect.rgb-evidence.indirect.rgb)),1);
                    if((equalMask&4)!=0)FocusAdd(920+FocusBucket(FocusPeak(refPacket.specular.rgb-evidence.specular.rgb)),1);
                    if((refPacket.ownerFlags.w&RtrWorldSubset)!=0&&((refPacket.ownerFlags.w>>16)&RtrWorldBit(pixel-RtrWorldCellBegin(RtrWorldCell(pixel))))==0)AuditSum(318,1);
                    if((refPacket.ownerFlags.w&7u)!=(evidence.ownerFlags.w&7u))AuditSum(94,1);
                    else{
                        float3 actual=RtrWorldColorOf(r,evidence,flux),proxy=RtrWorldColorOf(r,refPacket,flux);
                        float3 delta=abs(actual-proxy)*immersedTransmission*(transmittance*alpha);
                        float error=max(delta.x,max(delta.y,delta.z));
                        ledgerWord|=(8u+FocusBucket(error))<<20;
                        Ledger(5+FocusBucket(error),1);
                        Ledger(13+FocusBucket(error),uint(focusReject>=14));
                        FocusAdd(928+FocusBucket(error),1);
                        FocusAdd(936+focusReject,uint(error<.004));
                        AuditSum(95,1);AuditF(37,float4(actual,error));AuditF(38,float4(proxy,refPacket.direct.w));AuditF(39,float4(delta,evidence.direct.w));
                        AuditOne(216+(!isfinite(error)?7u:error==0?0u:error<.001?1u:error<.004?2u:error<.01?3u:error<.03?4u:error<.1?5u:6u));
                    }
                }else AuditSum(319,1);
            }
            rtrTimingLane=timedLane;focusReference=false;
            RTR_TIME_BEGIN(compose,rtrTimingLane)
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
    if(world.liquid.w>0&&transmittance>0){color+=transmittance*world.fogColor.rgb;transmittance=0;}
    u_WorldColor[pixel]=float4(RtrWorldFinite(color,0),1-transmittance);
    u_WorldDepth[pixel]=depth;
    RtrQueueFinished(pixel);
#ifdef RTR_WORLD_AUDIT
    RTR_TIME_END(storeTime,WorldOutput)
    AuditFinish(float4(RtrWorldFinite(color,0),1-transmittance),depth);
#endif
    RTR_TIME_END(total,WorldTotal)
#endif
}

#if defined(RTR_PAGE_PIPELINE) && !defined(RTR_ALIGNED_RECEIVER)
#include "RtrWorldPages.hlsli"
#if defined(RTR_PAGE_CLASSIFY)
// The classifier deliberately has no call to the lighting core on failure.
// Reuse shared memory for each original pixel's reservation, not an array
// of receivers whose register lifetime spans traversal and synchronization.
[numthreads(RTR_PAGE_THREADS,1,1)]
void main(uint2 tile:SV_GroupID,uint lane:SV_GroupIndex){
    uint page=tile.y*RtrPageColumns()+tile.x,area=RtrPageArea();
    bool immersed=(g.grid.z&64u)!=0&&g.cameraMediumSlots.x!=0&&g.cameraMediumSlots.x!=RtrWorldNull;
    RtrBatchBegin(lane);
    [loop]for(uint i=lane;i<area;i+=RTR_PAGE_THREADS){
        rtrTickets[i]=0xffffffffu;
        uint2 pixel=RtrPagePixel(page,i);
        if(any(pixel>=world.view.xy))continue;
        uint bin=15,route=0;
        if(!immersed&&t_WorldHeads[pixel]==RtrWorldNull){
            RtrWorldLayer s=RtrWorldOpaqueLayer(pixel);
            if(s.ids.x==RtrWorldNull){
                u_WorldColor[pixel]=world.liquid.w>0?float4(RtrWorldFinite(world.fogColor.rgb,0),1):0;
                u_WorldDepth[pixel]=0;RtrBatchSum(5,1);continue;
            }
            uint2 cell=RtrWorldCell(pixel);
            rtrPageHeader=RtrPacketHeader(RtrWorldEvidenceIndex(cell)).ownerFlags;
            uint flags=rtrPageHeader.w;
            // A negative proof, never a positive ownership decision. If
            // no bank can possibly serve this pixel, decode it only once
            // in the ordinary worker. Preserve centre ownership for flux.
            bool noOther=(flags&(RtrWorldExtra|RtrWorldSpare))==0;
            bool owner=all(s.ids.xyz==rtrPageHeader.xyz);
            bool possible=(flags&RtrWorldCurrent)!=0&&(owner||(flags&RtrWorldJoinedEdge)!=0);
            if((flags&RtrWorldSubset)!=0)possible=possible&&((flags>>16)&RtrWorldBit(pixel-RtrWorldCellBegin(cell)))!=0;
            else possible=possible&&((flags&RtrWorldSupport)!=0||all(pixel==RtrWorldCenter(cell)));
            RtrReceiver r;
            if(noOther&&!possible){
                route=(flags&RtrWorldFluxPresent)==0?0u:(flags&RtrWorldCurrent)?(owner?2u:0u):1u;
                bin=13u;
            }else if(RtrWorldLoad(s,RtrCameraDirection(RtrWorldLightingPosition(pixel)),r)){
                RtrWorldEvidence e=RtrWorldRead(r,pixel,true,route,true);
                if((e.ownerFlags.w&RtrWorldCurrent)!=0){
                    u_WorldColor[pixel]=float4(RtrWorldColorOf(r,e,RtrWorldFluxAt(pixel,s.ids.xyz,route)),1);
                    u_WorldDepth[pixel]=asfloat(s.ids.w);RtrBatchSum(5,1);continue;
                }
                bin=RtrBatchKey(r.position);
            }else bin=14;
        }
        rtrTickets[i]=RtrReserve(bin)|(route<<24);
        RtrBatchSum(6,uint(bin<14));RtrBatchSum(7,uint(bin>=14));
    }
    RtrBatchPrefix(lane);
    if(lane==0){
        RtrPublishPages(page,0,0,rtrBinStart[14]);
        RtrPublishPages(page,1,rtrBinStart[14],rtrBatchTotal-rtrBinStart[14]);
        RtrBatchSum(24,1);RtrBatchSum(25,uint(rtrBatchTotal==0));
    }
    [loop]for(uint j=lane;j<area;j+=RTR_PAGE_THREADS){
        uint item=rtrTickets[j];if(item==0xffffffffu)continue;
        uint at=rtrBinStart[(item>>16)&15u]+(item&65535u);
        u_Work.Store(RtrPageAddress(page,at),j|((item>>24)<<12));
    }
}
#else
[numthreads(RTR_PAGE_THREADS,1,1)]
void main(uint2 group:SV_GroupID,uint lane:SV_GroupIndex){
    uint2 pixel;uint ticket;
#ifdef RTR_PAGE_ORDINARY
    if(!RtrPageFetch(group,lane,0,pixel,ticket))return;
    RtrBatchSum(8,1);
    // The immutable raster owner, layer head and successful decode were
    // checked at classification. No layer scan, dielectric loop or packet
    // search is linked into this PSO. Only reload this ticket's attributes.
    RtrWorldLayer s=RtrWorldOpaqueLayer(pixel);RtrReceiver r;
    float3 dir=RtrCameraDirection(RtrWorldLightingPosition(pixel));
    if(!RtrWorldLoad(s,dir,r)&&!RtrWorldFallback(s,dir,r)){
        u_WorldColor[pixel]=world.liquid.w>0?float4(RtrWorldFinite(world.fogColor.rgb,0),1):0;
        u_WorldDepth[pixel]=0;RtrBatchSum(31,1);return;
    }
    RtrWorldEvidence e=RtrWorldEvaluate(r,pixel,true);
    u_WorldColor[pixel]=float4(RtrWorldFinite(RtrWorldColorOf(r,e,RtrWorldFluxAt(pixel,s.ids.xyz,ticket>>12)),0),1);
    u_WorldDepth[pixel]=asfloat(s.ids.w);
#else
    if(!RtrPageFetch(group,lane,1,pixel,ticket))return;
    RtrBatchSum(9,1);
    RtrWorldShadeJob(pixel,false,0);
#endif
}
#endif
#elif defined(RTR_DISPLAY_TILE)
// Resolve successes immediately. A ticket holds the local coordinate,
// confirmed miss status and exact flux route, not a copy of the material.
// Every output has one writer; all lanes, including padding, reach barriers.
[numthreads(16,16,1)]
void main(uint2 tile:SV_GroupID,uint lane:SV_GroupIndex){
    RtrBatchBegin(lane);
    uint2 base=tile*RTR_DISPLAY_TILE;
#if RTR_WORLD_PLAIN
    const bool immersed=false;
#else
    bool immersed=(g.grid.z&64u)!=0&&g.cameraMediumSlots.x!=0&&g.cameraMediumSlots.x!=RtrWorldNull;
#endif
    uint offsets[RTR_BATCH_CAPACITY/256],items[RTR_BATCH_CAPACITY/256];
    [loop]for(uint k=0;k<RTR_BATCH_CAPACITY/256;k++){
        uint local=lane+k*256u;
        uint2 pixel=base+uint2(local%RTR_DISPLAY_TILE,local/RTR_DISPLAY_TILE);
        offsets[k]=0xffffffffu;items[k]=local;
        if(any(pixel>=world.view.xy))continue;
        uint bin=15;
        if(!immersed&&t_WorldHeads[pixel]==RtrWorldNull){
            RtrWorldLayer surface=RtrWorldOpaqueLayer(pixel);
            if(surface.ids.x==RtrWorldNull){
                RtrBatchSum(5,1);
                u_WorldColor[pixel]=world.liquid.w>0?float4(RtrWorldFinite(world.fogColor.rgb,0),1):0;
                u_WorldDepth[pixel]=0;continue;
            }
            RtrReceiver r;
            if(RtrWorldLoad(surface,RtrCameraDirection(RtrWorldLightingPosition(pixel)),r)){
                uint route;
                RtrWorldEvidence e=RtrWorldRead(r,pixel,true,route,true);
                if(e.ownerFlags.w&RtrWorldCurrent){
                    RtrBatchSum(5,1);
                    float3 flux=RtrWorldFluxAt(pixel,surface.ids.xyz,route);
                    u_WorldColor[pixel]=float4(RtrWorldColorOf(r,e,flux),1);
                    u_WorldDepth[pixel]=asfloat(surface.ids.w);continue;
                }
                items[k]|=1024u|(route<<11);
                bin=RtrBatchKey(r.position);
            }else bin=14;
        }
        offsets[k]=RtrReserve(bin);
        RtrBatchSum(6,uint(bin<14));RtrBatchSum(7,uint(bin>=14));
    }
    RtrBatchPrefix(lane);
    [unroll]for(uint k=0;k<RTR_BATCH_CAPACITY/256;k++)RtrBatchPut(offsets[k],items[k]);
    GroupMemoryBarrierWithGroupSync();
    [loop]for(uint i=lane;i<rtrBatchTotal;i+=256){
        uint ticket=rtrTickets[i],local=ticket&1023u;
        RtrBatchSum(8,uint((ticket&1024u)!=0));RtrBatchSum(9,uint((ticket&1024u)==0));
        RtrWorldShadeJob(base+uint2(local%RTR_DISPLAY_TILE,local/RTR_DISPLAY_TILE),(ticket&1024u)!=0,ticket>>11);
    }
}
#endif
