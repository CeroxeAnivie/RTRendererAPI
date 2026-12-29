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
// v2 sidecar: 16 rotating 8x8 neighborhoods per pass. Same screen tiles
// before and after work reordering. Never alias an overflow onto another row.
static uint auditPatch=0,auditPixel=0,auditReason=0,auditNodeN=0,auditSlotN=0,auditSegmentN=0;
static uint auditKind=0,auditSlot=0xffffffffu,auditTex=0,auditEvidence=0;
static bool auditHasFlux=false,auditHasLayer=false;
static const uint auditSide=208896,auditStride=1024,auditMap=auditSide+2048*auditStride;
void Patch(uint field,uint4 data){if(auditPatch)u_Work.Store4(auditPatch+field*16,data);}
void PatchFloat(uint field,float4 data){Patch(field,asuint(data));}
void PatchNode(uint node){
    if(auditPatch&&auditNodeN<48)u_Work.Store(auditPatch+256+4*auditNodeN,node);
    ++auditNodeN;
}
void PatchSource(uint slot){
    auditSlot=slot;
    if(auditPatch&&auditSlotN<12)u_Work.Store4(auditPatch+448+16*auditSlotN,uint4(slot,0,0,0));
    ++auditSlotN;
}
void PatchContribution(float3 value){
    if(auditPatch&&auditSlotN>0&&auditSlotN<=12)u_Work.Store3(auditPatch+452+16*(auditSlotN-1),asuint(value));
}
void PatchRay(RayDesc ray){
    if(auditPatch&&auditSegmentN<6){
        uint addr=auditPatch+640+64*auditSegmentN;
        u_Work.Store4(addr,asuint(float4(ray.Origin,ray.TMin)));
        u_Work.Store4(addr+16,asuint(float4(ray.Direction,ray.TMax)));
        u_Work.Store4(addr+32,uint4(auditKind,auditSlot,0,0));
        u_Work.Store4(addr+48,uint4(0xffffffffu,0,0,0));
    }
    ++auditSegmentN;
}
void PatchBlocker(uint3 owner,float t,uint status){
    if(auditPatch&&auditSegmentN>0&&auditSegmentN<=6){
        uint addr=auditPatch+640+64*(auditSegmentN-1);
        if(u_Work.Load(addr+40)==0){u_Work.Store(addr+40,status);u_Work.Store4(addr+48,uint4(owner,asuint(t)));}
    }
}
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
    auditPixel=p.y*extent.x+p.x;
    uint2 tiles=(extent+7)/8,group=p/8;
    uint2 bucket=group*4/tiles;
    uint zone=bucket.x+4*bucket.y;
    uint2 a=(bucket*tiles+3)/4,b=((bucket+1)*tiles+3)/4;
    uint h=(seq*0x9e3779b9u+zone*0x7feb352du);h^=h>>16;h*=0x846ca68bu;h^=h>>16;
    uint2 chosen=a+uint2(h,h>>16)%max(1u,b-a);
    if(all(group==chosen))auditPatch=auditSide+auditStride*(auditBank*1024+zone*64+(p.y&7)*8+(p.x&7));
    Patch(0,uint4(p,seq,0x41554432u));
    Patch(14,uint4(WaveReadLaneFirst(auditPixel),WaveGetLaneIndex(),WaveGetLaneCount(),0));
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
    Patch(11,uint4(auditNodeN,auditSlotN,auditSegmentN,auditPositive));
    Patch(12,uint4(auditReason,auditRoute,auditLayer,auditTex));
    PatchFloat(13,result);Patch(15,uint4(auditEvidence,asuint(depth),auditHasFlux,0x454e4432u));
    if(auditNodeN>48)AuditSum(226,1);if(auditSlotN>12)AuditSum(227,1);if(auditSegmentN>6)AuditSum(228,1);
    if(auditBank==0){
        uint word=0x80000000u|auditRoute|(auditReason<<3)|(min(auditLayer,15u)<<10)|
            (min(auditSlotN,31u)<<14)|(min(auditSegmentN,31u)<<19)|(uint(auditHasFlux)<<24)|
            (uint(auditHasLayer)<<25)|(min(auditNodeN,31u)<<26);
        u_Work.Store(auditMap+4*auditPixel,word);
    }
    AuditF(60,result);AuditU(61,uint4(asuint(depth),auditLayer,auditRoute,RtrTimingClock()-auditEntry));
    AuditU(62,uint4(auditNodes,auditSources,auditRays,auditPositive));
    AuditU(63,uint4(auditSource,auditRay,auditCandidate,0x454e4421));
    AuditBin(240,auditNodes);AuditBin(256,auditSources);AuditBin(272,auditRays);AuditBin(288,auditLayer);
    AuditSum(1,1);
}
