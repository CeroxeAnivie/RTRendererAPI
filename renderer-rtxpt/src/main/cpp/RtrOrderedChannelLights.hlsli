// All entries in this pipeline compete independently for the three channel
// maxima. Ordering is a cost hint only; rejection always uses an RGB bound.
uint RtrRegionRoot(uint base,uint globals,uint start,uint index){
    return RtrRegionWord(base,index<globals?index:start+(index-globals));
}

#ifdef RTR_GRASS_WAVE_ROOTS
// The active lanes have already traced their own receivers and resolved their
// region lists. Share only the support test, never the shadow or RGB bound.
uint RtrGrassWaveRoots(float3 position,uint base,uint globals,uint start,uint roots,uint lanes){
    float3 lo=WaveActiveMin(position),hi=WaveActiveMax(position);
    uint bits=0;
    [loop]for(uint i=WavePrefixCountBits(true);i<roots;i+=lanes){
        RtrNode node=t_SourceTree[RtrRegionRoot(base,globals,start,i)];
        float3 gap=max(max(node.lower.xyz-hi,lo-node.left.xyz),0);
        if(node.upper.z>0&&dot(gap,float3(1,1,1))<=node.upper.z*1.000004)bits|=1u<<i;
    }
    return WaveActiveBitOr(bits);
}
#endif

#ifndef RTR_SECONDARY_GRASS_GAIN
float RtrPriority(RtrNode node,float distance){
    float peak=max(max(node.upper.x,node.upper.y),node.right.x);
    return peak*saturate(1-distance/max(node.upper.z,1e-20));
}

// Rank just three treelets and retain their list indices in one word. The
// sentinel 32 is outside the scan. The tail stays in its original order.
uint RtrSeedRoots(RtrReceiver receiver,uint base,uint globals,uint start,uint roots,out uint live){
    uint3 seed=32;float3 score=0;live=0;
    [loop]for(uint i=0;i<min(roots,32u);i++){
        RtrNode n=t_SourceTree[RtrRegionRoot(base,globals,start,i)];
        // Ranking already needs the L1 distance. Retain support as bits so
        // the subsequent walk never reloads a cell's out-of-range roots.
        float3 gap=max(max(n.lower.xyz-receiver.position,receiver.position-n.left.xyz),0);
        float distance=dot(gap,1.);
        if(!(n.upper.z>0&&distance<=n.upper.z*1.000004))continue;
        live|=1u<<i;
        float3 farCorner=select(receiver.normal>=0,n.left.xyz,n.lower.xyz);
        if(dot(farCorner-receiver.position,receiver.normal)<0)continue;
        float potential=RtrPriority(n,distance);
        if(potential>score.z){
            bool first=potential>score.x,second=potential>score.y;
            seed=uint3(first?i:seed.x,first?seed.x:second?i:seed.y,second?seed.y:i);
            score=float3(max(potential,score.x),first?score.x:second?potential:score.y,second?score.y:potential);
        }
    }
    return seed.x|(seed.y<<6)|(seed.z<<12);
}
#endif

// Pull a live leaf per lane before entering RayQuery. Walk across adjacent
// treelets while cheaply rejecting empty subtrees. Unlike a tile queue this
// has no shared state, helper dispatch or workgroup synchronization.
void RtrOrderedChannels(RtrReceiver receiver,uint count,bool regional,uint start,uint regionalCount,
        bool separateDynamic,uint bounded,bool linearL1,inout RtrSourceGroups allSources,
        inout RtrSourceGroups dynamicSources,inout bool staticCovered,bool needStaticCoverage,bool hostChannelMax){
    uint globals=uint(t_Sources[0].extent.y),base=uint(t_Sources[0].cone.z);
    uint roots=regional?globals+regionalCount:1,seed=32u|(32u<<6)|(32u<<12);
    uint live=0,index=0;
#ifndef RTR_SECONDARY_GRASS_GAIN
    if(regional&&linearL1&&roots>1){
        seed=RtrSeedRoots(receiver,base,globals,start,roots,live);
        index=min(roots,32u);
    }
#elif defined(RTR_GRASS_WAVE_ROOTS)
    // Test eligibility across the original active lanes before branching.
    // Equal list ranges are sufficient, even for distinct cells with empty
    // local lists: the global prefix is common to all lanes.
    uint lanes=WaveActiveCountBits(true);
    bool compatible=WaveActiveAllTrue(regional&&linearL1&&roots<=32u);
    if(lanes>=8u&&compatible&&WaveActiveAllEqual(start)&&WaveActiveAllEqual(roots)){
        live=RtrGrassWaveRoots(receiver.position,base,globals,start,roots,lanes);
        index=roots;
    }
#endif
    const uint none=0xffffffffu;
    uint next=none,depth=0,pending=0,deferredLeft=0;
    // The regional frontier is at most three levels deep. Save the actual
    // deferred child IDs instead of chasing parents on every return. Keep
    // the parent walk for arbitrary-depth global / lookup fallback trees.
    uint3 siblings=none;
    [loop]while(next!=none||live!=0||index<roots){
        bool trackDynamic=separateDynamic&&!(hostChannelMax&&(!rtrCoverageFiltering||(rtrComplexCoverage&&rtrUnresolvedCoverage)));
        uint slot=count;
        [loop]while(slot==count){
            if(next==none){
                uint i;
                if(live!=0){
                    i=seed&63u;
                    if(i<32)seed=(seed>>6)|(32u<<12);
                    else i=firstbitlow(live);
                    live&=~(1u<<i);
                }else if(index<roots)i=index++;
                else break;
                next=uint(t_Sources[0].position.y);
                if(regional)next=RtrRegionRoot(base,globals,start,i);
            }
            #ifdef RTR_DIAGNOSTIC_LOCAL_REPLAY
            RTR_CHAIN_COUNT(0)
            #endif
            RtrNode node=t_SourceTree[next];
            // Both checks use the same AABB gap. Keep the L1 support test
            // and RGB bound on that value rather than rebuilding the gap.
            float3 gap=max(max(node.lower.xyz-receiver.position,receiver.position-node.left.xyz),0);
            float distance=dot(gap,float3(1,1,1));
            float radius=node.upper.z;
            bool supported=radius>0&&(linearL1?distance<=radius*1.000004:
                all(gap<=radius)&&dot(gap,gap)<=radius*radius*1.000004);
            if(supported&&bounded&&(!needStaticCoverage||staticCovered)){
                // Zero is a valid initial floor for a nonnegative channel max.
                // Preserve the conservative slack and the dynamic-only subset.
                RTR_TIME_BEGIN(prune,rtrTimingLane)
                float boundDistance=linearL1?distance:max(gap.x,max(gap.y,gap.z));
                float attenuation=saturate(1-boundDistance/radius);
                if(!linearL1&&node.right.y<=1)attenuation=1;
                float3 upper=float3(node.upper.xy,node.right.x)*attenuation*1.00001+1e-12;
                bool dynamic=trackDynamic&&(asuint(node.right.z)&0x80000000u)!=0;
                supported=any(upper>allSources.channels[0])||(dynamic&&any(upper>dynamicSources.channels[0]));
                if(!supported)RtrLocalSkipped(node);
                RTR_TIME_END(prune,RTR_DETAIL(SourcePrune))
            }
            if(supported&&node.upper.w<0){
                uint left=uint(node.lower.w),right=uint(node.left.w);
                bool leftFirst=false;
                if(bounded){
                    RtrNode a=t_SourceTree[left],b=t_SourceTree[right];
                    float3 da=max(max(a.lower.xyz-receiver.position,receiver.position-a.left.xyz),0);
                    float3 db=max(max(b.lower.xyz-receiver.position,receiver.position-b.left.xyz),0);
                    if(linearL1){
                        // The ordering loads already carry both radii. A child
                        // outside support cannot affect even baked coverage.
                        float la=dot(da,1.),lb=dot(db,1.);
                        bool keepA=a.upper.z>0&&la<=a.upper.z*1.000004;
                        bool keepB=b.upper.z>0&&lb<=b.upper.z*1.000004;
                        if(regional&&!(keepA&&keepB)){
                            if(!keepA&&!keepB){next=siblings.x;siblings=uint3(siblings.yz,none);continue;}
                            next=keepA?left:right;continue;
                        }
#ifndef RTR_SECONDARY_GRASS_GAIN
                        leftFirst=RtrPriority(a,la)>RtrPriority(b,lb);
#else
                        leftFirst=la<lb;
#endif
                    }else leftFirst=dot(da,da)<dot(db,db);
                }
                if(regional)siblings=uint3(leftFirst?right:left,siblings.xy);
                else{uint bit=1u<<depth;pending|=bit;deferredLeft=(deferredLeft&~bit)|(leftFirst?0:bit);++depth;}
                next=leftFirst?left:right;continue;
            }
            if(supported){
                uint leaf=min(count,uint(node.upper.w));bool continueLeaf=false;
                // Reject a back-facing support before it can drag a wave into
                // the visibility loop. Keep any leaf still needed for the baked
                // layer decision, and spheres whose guard includes the receiver.
                if(leaf<count&&linearL1&&(!needStaticCoverage||staticCovered)){
                    RtrSource light=t_Sources[leaf+1];
                    uint flags=uint(light.identity.w),mode=(flags>>2)&3u;
                    float3 delta=light.position.xyz-receiver.position;
                    float radius=(flags&16u)?light.cone.x:light.extent.x;
                    bool inside=mode==2?dot(delta,delta)<=(radius+.0051)*(radius+.0051):all(abs(delta)<=light.extent.xyz);
                    if(mode!=0&&!inside&&dot(receiver.normal,delta)<-1e-5){RtrLocalSkipped(node,true);continueLeaf=true;}
                }
                if(!continueLeaf)slot=leaf;
            }
            if(regional){next=siblings.x;siblings=uint3(siblings.yz,none);continue;}
            next=none;uint parent=asuint(node.right.z)&0x7fffffffu;
            while(depth){
                uint bit=1u<<--depth;RtrNode ancestor=t_SourceTree[parent];
                if(pending&bit){pending&=~bit;next=(deferredLeft&bit)?uint(ancestor.lower.w):uint(ancestor.left.w);++depth;break;}
                parent=asuint(ancestor.right.z)&0x7fffffffu;
            }
        }
        if(slot<count){
            RTR_TIME_BEGIN(eval,rtrTimingLane)
            RtrEvaluateSource(receiver,slot,trackDynamic,allSources,dynamicSources,staticCovered,needStaticCoverage);
            RTR_TIME_END(eval,RTR_DETAIL(SourceEval))
        }
    }
}
