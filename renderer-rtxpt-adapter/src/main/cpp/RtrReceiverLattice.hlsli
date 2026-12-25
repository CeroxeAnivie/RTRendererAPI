// A group owns 22x22 distinct primary rays. Two full waves on 32-wide hardware
// evaluate the 8x8 lattice first. A discontinuity only enqueues the original
// hit; no lane waits for its neighbours to finish a second light-tree search.
struct RtrLightAnchor {
    float3 position;
    uint plane;
    float3 local;
    uint instance;
    uint hint;
    float score;
};
groupshared RtrLightAnchor rtrAnchors[64];

uint RtrLatticePlane(RtrReceiver r){
    if(!RtrCoverageEnabled()||g.style.moonAndMode.w<2||r.opacity!=1||r.transmission!=0||r.diffuseWeight<=0||
        (r.coverageTraits&(RtrCoverageMoving|RtrCoverageTexturedMask))!=0||any(abs(r.normal-r.geometricNormal)>1e-5))return 0;
    float3 a=abs(r.geometricNormal);
    uint axis=a.x>.99999?0:a.y>.99999?1:2;
    if(a[(axis+1)%3]>1e-5||a[(axis+2)%3]>1e-5||a[axis]<.99999)return 0;
    return 1+axis*2+uint(r.geometricNormal[axis]<0);
}

bool RtrInterpolateLocal(RtrReceiver r,uint2 cell,out float3 local,out uint witness){
    local=0;witness=0;
    uint plane=RtrLatticePlane(r);
    if(!plane||r.distance>=24)return false;
    uint2 q=min(cell/3,6u);
    uint first=q.x+8*q.y;
    float2 uv=float2(cell-3*q)/3;
    // Distances are measured on the actual receiver plane, not in pixels.
    // The wider reach is conditional on the surrounding light measurements
    // below, so a narrow silhouette does not get treated as a smooth patch.
    const float maxAnchorReach=.24;
    float3 lo=1,hi=0;
    uint hint=rtrAnchors[first].hint;
    float score=0;
    // Even a corner with zero bilinear weight can expose a silhouette just
    // beside the interpolation line. Validate all four, including on tile edges.
    [unroll]for(uint i=0;i<4;i++){
        RtrLightAnchor a=rtrAnchors[first+(i&1)+8*(i>>1)];
        float3 delta=a.position-r.position;
        if(a.plane!=plane||a.instance!=r.instance||a.hint!=hint||abs(dot(delta,r.geometricNormal))>.00025||dot(delta,delta)>maxAnchorReach*maxAnchorReach)return false;
        float weight=((i&1)?uv.x:1-uv.x)*((i&2)?uv.y:1-uv.y);
        local+=a.local*weight;score+=a.score*weight;
        lo=min(lo,a.local);hi=max(hi,a.local);
    }
    if(any(hi-lo>.065))return false;
    // A narrow shadow can pass between four apparently similar corners.
    // Check the adjacent samples along each side before accepting this cell.
    [loop]for(uint k=0;k<8;k++){
        int around=(k&2)?2:-1;
        int2 neighbor=int2(q)+(k<4?int2(around,k&1):int2(k&1,around));
        if(any(uint2(neighbor)>=8u))continue;
        RtrLightAnchor a=rtrAnchors[neighbor.x+8*neighbor.y];
        if(a.plane!=plane||a.instance!=r.instance||a.hint!=hint||
            abs(dot(a.position-r.position,r.geometricNormal))>.00025||any(abs(a.local-.5*(lo+hi))>=.06)){
            // Four compatible corners, but an incompatible outer ring. A
            // shared sparse light can be rechecked on the actual receiver.
            if(hint==0||hint>=RTR_LIT_HINT||(hint&1)!=0||asuint(g.farJitter.w)>1)return false;
            witness=hint;
            break;
        }
    }
    // Interpolation is not a measured single-emitter edge. A common lit hint
    // may still be independently tested by the contour pass.
    rtrLocalKey=RTR_AMBIGUOUS_LIGHT;rtrLitHint=hint;rtrLitScore=score;
    return true;
}

bool RtrRecheckLatticeLight(RtrReceiver r,uint key,inout float3 local){
    uint encoded=key>>1;
    if(encoded==0||encoded>uint(t_Sources[0].position.x))return false;
    RtrSource source=t_Sources[encoded];
    uint flags=uint(source.identity.w);
    // Only a static, bounded support light is eligible. In particular this
    // cannot replace a sum of independent analytic lights.
    if((flags&3u)!=2u||((flags>>2)&3u)==0||source.identity.x<=0)return false;
    RtrResetDirectEvidence();
    RtrBeginLocalLighting(r);
    RtrSourceGroups allSources=(RtrSourceGroups)0,dynamicSources=(RtrSourceGroups)0;
    bool covered=false;
    RtrEvaluateSource(r,encoded-1,false,allSources,dynamicSources,covered,true);
    float3 measured=saturate(RtrGroupTotal(allSources));
    // The shared hint is not proof that other lights are absent. Only use
    // this approximation if the actual light alone matches the interpolant
    // and did not encounter any complex, moving or transmitting caster.
    if(!covered||rtrLitHint!=key||rtrNonSolidCaster||rtrComplexCoverage||rtrUnresolvedCoverage||rtrMovingCoverage||
        !all(isfinite(measured))||any(abs(measured-local)>.012))return false;
    local=measured;
    rtrLocalKey=RTR_AMBIGUOUS_LIGHT;
    return true;
}

// Each three-row strip has 14 non-lattice columns in its first row and two
// complete 22-wide rows. The final strip only contains its first row.
uint2 RtrLatticeInterior(uint index){
    uint row=index/58,offset=index%58;
    if(offset<14)return uint2(3*(offset/2)+1+(offset&1),3*row);
    return uint2((offset-14)%22,3*row+1+(offset-14)/22);
}

[numthreads(8,8,1)]
void main(uint2 group:SV_GroupID,uint lane:SV_GroupIndex){
    uint2 origin=group*22;
    if(any(origin>=g.grid.xy))return;
    [loop]for(uint pass=0;pass<8;pass++){
        bool anchor=pass==0;
        if(pass==1)GroupMemoryBarrierWithGroupSync();
        uint index=(pass-1)*64+lane;
        uint2 cell=anchor?3*uint2(lane&7,lane>>3):RtrLatticeInterior(index);
        uint2 pixel=origin+cell;
        if(anchor)rtrAnchors[lane]=(RtrLightAnchor)0;
        if((!anchor&&index>=420)||any(pixel>=g.grid.xy))continue;
#ifdef RTR_INTERNAL_GPU_TIMING
        RtrTimingSelect(pixel/8,(pixel.x&7)+8*(pixel.y&7));
#endif
        RTR_TIME_BEGIN(frame,rtrTimingLane)
        RtrSetSourcePixel(pixel);RtrResetDirectEvidence();rtrNonSolidCaster=false;
        rtrComplexCoverage=false;rtrMovingCoverage=false;rtrUnresolvedCoverage=false;rtrCoverageFiltering=false;
        RTR_TIME_BEGIN(camera,rtrTimingLane)
        float3 direction=RtrCameraDirection(float2(pixel)+.5);
        RTR_TIME_END(camera,LightingCamera)
        RtrReceiver r;
        RTR_TIME_BEGIN(trace,rtrTimingLane)
        bool valid=RtrTrace(g.cameraNear.xyz,direction,1e20,1,r);
        RTR_TIME_END(trace,LightingTrace)
        if((g.grid.z&2)!=0)u_Indirect[pixel]=float4(0,0,0,valid?r.opacity:0);
        if((g.grid.z&4)!=0)u_Geometry[pixel]=valid?float4(r.normal,r.distance):0;
        if((g.grid.z&8)!=0)u_Identity[pixel]=valid?uint4(r.instance,r.geometry,r.primitive,1):uint4(0xffffffff,0xffffffff,0xffffffff,0);
        float3 local=0,dynamic=0,gain=1;
        bool covered=true,resolve=true;
        uint witness=0;
        if(valid&&!anchor)resolve=RtrInterpolateLocal(r,cell,local,witness);
        if(!resolve){RtrEnqueueReceiver(pixel,r);}
        else{
            if(valid){
                RTR_TIME_BEGIN(coverage,rtrTimingLane)
                RtrPrepareCoverage(r,pixel);
                RTR_TIME_END(coverage,LightingCoverage)
                if(witness!=0){
                    RTR_TIME_BEGIN(witnessTime,rtrTimingLane)
                    bool confirmed=RtrRecheckLatticeLight(r,witness,local);
                    RTR_TIME_END(witnessTime,RTR_DETAIL(GainLocal))
                    if(!confirmed){
                        RtrEnqueueReceiver(pixel,r);
                        RTR_TIME_END(frame,LightingTotal)
                        continue;
                    }
                }
                RTR_TIME_BEGIN(gainTime,rtrTimingLane)
                if(g.style.moonAndMode.w!=4||r.diffuseWeight>0){
                    if(anchor){
                        RtrBeginLocalLighting(r);
                        bool response=g.style.moonAndMode.w>=2;
                        RTR_TIME_BEGIN(loc,rtrTimingLane)
                        RtrLocalWithCoverage(r,local,dynamic,covered,true,true,response,response);
                        RTR_TIME_END(loc,RTR_DETAIL(GainLocal))
                    }
                    RTR_TIME_BEGIN(dir,rtrTimingLane)
                    gain=RtrGainFromLocalLight(r,local,dynamic,covered);
                    RTR_TIME_END(dir,RTR_DETAIL(GainDirectional))
                    if(anchor&&covered&&!rtrNonSolidCaster&&!rtrComplexCoverage&&!rtrUnresolvedCoverage&&!rtrMovingCoverage&&
                        all(isfinite(local))&&!(rtrLocalKey>0&&rtrLocalKey<RTR_LIT_HINT)){
                        RtrLightAnchor a;
                        a.position=r.position;a.plane=RtrLatticePlane(r);a.local=saturate(local);
                        a.instance=r.instance;a.hint=rtrLitHint;a.score=rtrLitScore;rtrAnchors[lane]=a;
                    }
                }
                RTR_TIME_END(gainTime,LightingGain)
            }
            // The actual directional rays can expose a mask, moving caster or
            // transmission that the lattice anchors did not see. Recompute the
            // complete receiver in the shade pass instead of publishing a guess.
            if(valid&&!anchor&&(rtrNonSolidCaster||rtrComplexCoverage||rtrUnresolvedCoverage||rtrMovingCoverage)){
                RtrEnqueueReceiver(pixel,r);
                RTR_TIME_END(frame,LightingTotal)
                continue;
            }
            RTR_TIME_BEGIN(directOut,rtrTimingLane)
            gain=float3(isfinite(gain.x)?clamp(gain.x,0,65504):1,isfinite(gain.y)?clamp(gain.y,0,65504):1,isfinite(gain.z)?clamp(gain.z,0,65504):1);
            u_Direct[pixel]=float4(gain,RtrDirectAlpha(valid,r.opacity));
            RTR_TIME_END(directOut,LightingDirectOutput)
            RTR_TIME_BEGIN(specularOut,rtrTimingLane) RtrStoreDirectionalSpecular(pixel,valid,r.opacity); RTR_TIME_END(specularOut,LightingDirectionalSpecularOutput)
            RTR_TIME_BEGIN(evidenceOut,rtrTimingLane) RtrStoreSunEvidence(pixel,valid,r); RTR_TIME_END(evidenceOut,LightingSunEvidence)
        }
        RTR_TIME_END(frame,LightingTotal)
    }
}
