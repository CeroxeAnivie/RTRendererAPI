// Only compiled in the dedicated audit PSOs. Raw UAV 4 is private to this
// dispatch pair. First 4 KiB: legacy clocks. Each pass owns a separate bank.
#ifdef RTR_TIMING_WORLD_GRID
static const uint auditBank=1;
#else
static const uint auditBank=0;
#endif
static uint auditRow=0,auditLayer=0,auditSource=0,auditRay=0,auditCandidate=0;
static bool auditPrimary=false;
static uint auditNodes=0,auditSources=0,auditRays=0,auditPositive=0;
static uint auditRoute=0,auditEntry=0;
void AuditSum(uint key,uint amount){
    uint n=WaveActiveSum(amount);
    if(WaveIsFirstLane()&&n){uint64_t old;u_Work.InterlockedAdd64(4096+4096*auditBank+8*key,uint64_t(n),old);}
}
// Keys vary by branch. Do not elect one lane for a non-uniform key.
void AuditOne(uint key){uint64_t old;u_Work.InterlockedAdd64(4096+4096*auditBank+8*key,uint64_t(1),old);}
void AuditU(uint field,uint4 value){if(auditRow!=0)u_Work.Store4(auditRow+field*16,value);}
void AuditF(uint field,float4 value){AuditU(field,asuint(value));}
void AuditWave(uint base,bool flag){
    uint active=WaveActiveCountBits(true),yes=WaveActiveCountBits(flag);
    if(WaveIsFirstLane()){
        AuditOne(base+(yes==0?0:yes==active?1:2));
        uint64_t old;
        u_Work.InterlockedAdd64(4096+4096*auditBank+8*(base+3),uint64_t(active),old);
        u_Work.InterlockedAdd64(4096+4096*auditBank+8*(base+4),uint64_t(yes),old);
        u_Work.InterlockedAdd64(4096+4096*auditBank+8*(base+5),uint64_t(WaveGetLaneCount()),old);
    }
}
void AuditWork(uint key){if(rtrTimingLane)AuditOne(key);}
void AuditBin(uint base,uint n){if(rtrTimingLane)AuditOne(base+(n==0?0:min(15u,1u+(uint)firstbithigh(n))));}
void AuditStart(uint2 p,uint2 extent,uint seq){
    // A rotating stratified sample, with the same grid cell in both banks.
    uint2 cell=((2*p+1)*g.grid.xy)/(2*extent);
    uint2 tile=min(uint2(11,7),cell*uint2(12,8)/g.grid.xy);
    uint id=tile.x+12*tile.y,seed=seq*1664525u+id*1013904223u;
    seed^=seed>>16;seed*=0x7feb352du;seed^=seed>>15;
    uint2 lo=(tile*g.grid.xy+uint2(11,7))/uint2(12,8),hi=((tile+1)*g.grid.xy+uint2(11,7))/uint2(12,8);
    uint2 pick=lo+uint2(seed,seed>>16)%max(hi-lo,1u);
    uint2 begin=(2*pick*extent+g.grid.xy-1)/(2*g.grid.xy);
    uint2 end=(2*(pick+1)*extent+g.grid.xy-1)/(2*g.grid.xy);
    if(all(cell==pick)&&all(p==begin+uint2(seed>>8,seed>>24)%max(end-begin,1u)))auditRow=12288+1024*(96*auditBank+id);
    AuditU(0,uint4(p,cell));AuditU(1,uint4(seq,g.grid.xy,0x41554431));
    AuditU(2,g.publication);AuditU(3,g.grid);AuditF(4,g.cameraNear);AuditF(5,g.sun);AuditF(6,g.fogControl);
    auditEntry=RtrTimingClock();AuditSum(0,1);
#if RTR_OPTICAL_SINGLE_CHANNEL_GROUP
    AuditSum(225,1);
#endif
}
void AuditFinish(float4 result,float depth){
    AuditF(60,result);AuditU(61,uint4(asuint(depth),auditLayer,auditRoute,RtrTimingClock()-auditEntry));
    AuditU(62,uint4(auditNodes,auditSources,auditRays,auditPositive));
    AuditU(63,uint4(auditSource,auditRay,auditCandidate,0x454e4421));
    AuditBin(240,auditNodes);AuditBin(256,auditSources);AuditBin(272,auditRays);AuditBin(288,auditLayer);
    AuditSum(1,1);
}
