// The light tree may prune whole losing groups. A winner alone is not proof
// of a single emitter: reject such a sample rather than disabling pruning.
static bool rtrWatchLocal;
static uint rtrLocalKey;
static int rtrLocalSide;
// A mixed receiver cannot certify a segment on its own. Remember one actually
// visible source so a neighbouring dark receiver can independently test it.
static const uint RTR_LIT_HINT = 1u<<20;
static uint rtrLitHint;
static float rtrLitScore;
static const uint RTR_AMBIGUOUS_LIGHT=0xffffffff;
#ifdef RTR_DIAGNOSTIC_LOCAL_REPLAY
// Retain the first transition, not subsequent skips of an already ambiguous key.
static uint4 rtrFirstAmbiguity;
void RtrTraceAmbiguity(uint cause,uint nextKey){
    if(rtrLocalKey!=RTR_AMBIGUOUS_LIGHT)
        rtrFirstAmbiguity=uint4(cause,rtrLocalKey,nextKey,asuint(rtrLocalSide));
}
#else
#define RtrTraceAmbiguity(cause,nextKey)
#endif
#ifdef RTR_POINT_SOURCE_TRACE
static uint rtrSourceEvents,rtrTraceCandidates,rtrTraceShadows,rtrTraceSkipped;
static bool rtrDirectEntered,rtrTagEnabled;
#define RTR_SOURCE_EVENT(bits) if(rtrWatchLocal){rtrSourceEvents|=(uint)(bits);}
#else
#define RTR_SOURCE_EVENT(bits)
#endif
uint RtrSparseEdgeKey(uint slot){return 2*(slot+1);}
uint RtrAnalyticEdgeKey(uint index){return 2*index+1;}
void RtrLocalCandidate(uint key){
#ifdef RTR_POINT_SOURCE_TRACE
    if(rtrWatchLocal){++rtrTraceCandidates;if(rtrLocalKey==key){RTR_SOURCE_EVENT(1);}
        if(rtrLocalKey!=0&&rtrLocalKey!=key&&rtrLocalKey!=RTR_AMBIGUOUS_LIGHT){RTR_SOURCE_EVENT(2);}}
#endif
    if(rtrWatchLocal&&rtrLocalKey!=key){
        if(rtrLocalKey!=0){RtrTraceAmbiguity(1u,key);}
        rtrLocalKey=rtrLocalKey==0?key:RTR_AMBIGUOUS_LIGHT;
    }
}
void RtrLocalSkipped(RtrNode node,bool backFacing=false){
#ifdef RTR_POINT_SOURCE_TRACE
    if(rtrWatchLocal){++rtrTraceSkipped;RTR_SOURCE_EVENT(node.upper.w<0?4:rtrLocalKey!=RtrSparseEdgeKey(uint(node.upper.w))?8:16);}
#endif
    if(rtrWatchLocal&&(node.upper.w<0||rtrLocalKey!=RtrSparseEdgeKey(uint(node.upper.w)))){
        RtrTraceAmbiguity(backFacing?5u:(node.upper.w<0?2u:3u),node.upper.w<0?0u:RtrSparseEdgeKey(uint(node.upper.w)));
        rtrLocalKey=RTR_AMBIGUOUS_LIGHT;
    }
}
void RtrLocalVisibility(uint key,float3 visibility,float3 potential){
#ifdef RTR_POINT_SOURCE_TRACE
    if(rtrWatchLocal){++rtrTraceShadows;if(!all(visibility==1)&&!all(visibility==0)){RTR_SOURCE_EVENT(4096);}
        if(rtrLocalKey!=key){RTR_SOURCE_EVENT(8192);}}
#endif
    if(rtrWatchLocal&&rtrLocalKey==key)rtrLocalSide=all(visibility==1)?1:all(visibility==0)?-1:0;
    if(rtrWatchLocal && key<RTR_LIT_HINT && all(visibility==1)){
        float score=dot(potential,float3(.2126,.7152,.0722));
        if(score>rtrLitScore || (score==rtrLitScore && key<rtrLitHint)){rtrLitHint=key;rtrLitScore=score;}
    }
}
float2 RtrOctFold(float2 xy){return (1-abs(xy.yx))*float2(xy.x>=0?1:-1,xy.y>=0?1:-1);}
float2 RtrEdgeNormalEncode(float3 n){n/=dot(abs(n),1);return n.z>=0?n.xy:RtrOctFold(n.xy);}
float3 RtrEdgeNormalDecode(float2 xy){float3 n=float3(xy,1-dot(abs(xy),1));if(n.z<0)n.xy=RtrOctFold(xy);return normalize(n);}
