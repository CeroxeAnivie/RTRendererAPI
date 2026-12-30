// One group owns the entire ticket arena. Bin counts are immutable once the
// first barrier is reached. Only the first `total` entries get consumed.
// No group ever communicates through the output UAV or waits for another group.
#ifdef RTR_GRID_BATCH
#define RTR_BATCH_THREADS 64
#ifdef RTR_PAGE_PIPELINE
#define RTR_BATCH_CAPACITY 192
#else
#define RTR_BATCH_CAPACITY 128
#endif
#elif defined(RTR_PAGE_CLASSIFY)
#define RTR_BATCH_THREADS RTR_PAGE_THREADS
#define RTR_BATCH_CAPACITY 4096
#else
#define RTR_BATCH_THREADS 256
#define RTR_BATCH_CAPACITY (RTR_DISPLAY_TILE*RTR_DISPLAY_TILE)
#endif
groupshared uint rtrBinCount[16];
groupshared uint rtrBinStart[16];
groupshared uint rtrBatchTotal;
groupshared uint rtrTickets[RTR_BATCH_CAPACITY];

void RtrBatchBegin(uint lane){
    if(lane<16)rtrBinCount[lane]=0;
    GroupMemoryBarrierWithGroupSync();
}

// A hash collision affects order only. Never use this key as an ownership
// or light-set certificate. The lighting core verifies the actual region.
uint RtrBatchKey(float3 position){
    if((world.bounceReady.w&16u)==0||t_Sources[0].position.x==0)return 0;
    uint start=0,count=0;
    if(t_Sources[0].cone.w<=0||!RtrRegionLookup(position,start,count))return 13;
    uint roots=count+uint(t_Sources[0].extent.y);
    if(!roots)return 0;
    return 1u+4u*uint(roots>8u)+4u*uint(roots>32u)+((start^(start>>4)^count)&3u);
}

// Reserve a contiguous run for each active wave/bin. Works for partial waves
// and does not assume 32 lanes or a specific SV_GroupIndex to wave mapping.
uint RtrReserve(uint bin){
    uint rank=0;bool pending=true;
    [loop]while(WaveActiveAnyTrue(pending)){
        uint key=WaveActiveMin(pending?bin:16u);
        bool take=bin==key;
        uint n=WaveActiveCountBits(take),offset=WavePrefixCountBits(take),first=0;
        if(WaveIsFirstLane())InterlockedAdd(rtrBinCount[key],n,first);
        first=WaveReadLaneFirst(first);
        if(take){rank=first+offset;pending=false;}
    }
    return (bin<<16)|rank;
}
void RtrBatchPrefix(uint lane){
    GroupMemoryBarrierWithGroupSync();
    if(lane<16){
        uint start=0;
        [unroll]for(uint i=0;i<16;i++)start+=i<lane?rtrBinCount[i]:0;
        rtrBinStart[lane]=start;
        if(lane==15)rtrBatchTotal=start+rtrBinCount[15];
    }
    GroupMemoryBarrierWithGroupSync();
}
void RtrBatchPut(uint offset,uint ticket){
    if(offset!=0xffffffffu)rtrTickets[rtrBinStart[offset>>16]+(offset&65535u)]=ticket;
}
