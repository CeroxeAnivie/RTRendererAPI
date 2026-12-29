#include "RtrWorldVisibility.hlsli"
struct WorldLayer {uint4 ids;float2 bary;float coverage;uint next;};
RWTexture2D<uint> worldHeads:register(u28);
RWStructuredBuffer<WorldLayer> worldLayers:register(u29);
RWByteAddressBuffer worldCounter:register(u30);

#ifdef RTR_TRACE_LAYER_WRITES
// Word 0 remains the original allocator. Stripe diagnostics across 256 bins
// so the logger does not itself introduce a second global counter hot spot.
void RtrTraceLayer(uint2 p,uint field,uint value){
    uint bin=(p.x*73u+p.y*151u)&255u;
    uint unused;worldCounter.InterlockedAdd(4u*(1u+bin*16u+field),value,unused);
}
void RtrTraceRetries(uint2 p,uint field,uint failures){
    if(failures==0)return;
    RtrTraceLayer(p,field,1u);
    RtrTraceLayer(p,field+1u,failures);
    uint bin=(p.x*73u+p.y*151u)&255u;
    uint unused;worldCounter.InterlockedMax(4u*(1u+bin*16u+field+2u),failures,unused);
}
#define RTR_LAYER_COUNT(field) RtrTraceLayer(uint2(v.position.xy),field,1u)
#else
#define RTR_LAYER_COUNT(field)
#endif

// Only surviving partial fragments participate. One reservation per active
// wave; the exclusive prefix maps sparse active lanes to consecutive slots.
uint RtrReserveLayer(uint2 pixel){
    uint rank=WavePrefixCountBits(true);
    uint count=WaveActiveCountBits(true);
    uint first=0;
    if(WaveIsFirstLane()){
        worldCounter.InterlockedAdd(0,count,first);
        // Clamp only after crossing the end. All outstanding reservations then
        // start at or beyond capacity. A delayed clamp cannot reopen any slot.
        // This also keeps the counter bounded for arbitrarily many draws.
        if(first+count>layerCapacity){
            uint unused;worldCounter.InterlockedMin(0,layerCapacity,unused);
#ifdef RTR_TRACE_LAYER_WRITES
            RtrTraceLayer(pixel,15u,1u);
#endif
        }
#ifdef RTR_TRACE_LAYER_WRITES
        RtrTraceLayer(pixel,14u,1u);
#endif
    }
    return WaveReadLaneFirst(first)+rank;
}

// Mixed geometry is submitted once. SV_Coverage=0 suppresses MRT/DSV writes
// while preserving the UAV append. Do not force early depth writes: hidden
// layers are filtered against the final opaque winner by the consumer.
WorldHit main(WorldVertex v,uint tri:SV_PrimitiveID,bool frontFace:SV_IsFrontFace,out uint samples:SV_Coverage){
    WorldHit hit=(WorldHit)0;samples=0;
    if(!frontFace&&(drawFlags&2u)!=0){RTR_LAYER_COUNT(0);return hit;}
    bool solid;
    float a=RtrWorldCoverage(instanceRow,localGeometry,firstTriangle+tri,v.bary,drawFlags,solid);
    if(!(a>0)){RTR_LAYER_COUNT(1);return hit;}
    hit.ids=uint4(instanceRow,localGeometry,firstTriangle+tri,asuint(v.position.z));hit.bary=v.bary;
    if(solid){RTR_LAYER_COUNT(2);samples=1;return hit;}
    uint2 pixel=uint2(v.position.xy);
#ifdef RTR_TRACE_LAYER_WRITES
    uint headFailures=0;
#endif
    uint slot=RtrReserveLayer(pixel);
    if(slot>=layerCapacity){uint old;InterlockedExchange(worldHeads[pixel],0xfffffffeu,old);
        RTR_LAYER_COUNT(3);
        if(old!=0xfffffffeu){RTR_LAYER_COUNT(12);}
        return hit;}
    uint previous=worldHeads[pixel];
    [allow_uav_condition]while(previous!=0xfffffffeu){
        uint observed;InterlockedCompareExchange(worldHeads[pixel],previous,slot,observed);
        if(previous==observed){
            WorldLayer node;node.ids=hit.ids;
            node.bary=v.bary;node.coverage=a;node.next=previous;worldLayers[slot]=node;
            RTR_LAYER_COUNT(4);
            if(previous!=0xffffffffu){RTR_LAYER_COUNT(13);}
            break;
        }
#ifdef RTR_TRACE_LAYER_WRITES
        ++headFailures;
#endif
        previous=observed;
    }
#ifdef RTR_TRACE_LAYER_WRITES
    if(previous==0xfffffffeu){RTR_LAYER_COUNT(5);}
    RtrTraceRetries(pixel,9u,headFailures);
#endif
    return hit;
}
#undef RTR_LAYER_COUNT
