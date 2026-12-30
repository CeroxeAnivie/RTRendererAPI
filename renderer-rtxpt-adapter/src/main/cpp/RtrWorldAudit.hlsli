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
// v3 focus: 12 rotating and 4 stationary 8x8 neighborhoods per pass. Same screen tiles
// before and after work reordering. Never alias an overflow onto another row.
static uint auditPatch=0,auditPixel=0,auditReason=0,auditNodeN=0,auditSlotN=0,auditSegmentN=0;
static uint auditKind=0,auditSlot=0xffffffffu,auditTex=0,auditEvidence=0;
static bool auditHasFlux=false,auditHasLayer=false;
static const uint auditSide=208896,auditStride=1024,auditExtra=auditSide+2048*auditStride,auditMap=auditExtra+2048*256+65536;
// Final 16 KiB of the v3 extension, after the 256 x 128-byte flux rays.
// The two passes never alias. Exported only for neighborhood frames. No
// speculative readback and no reservations in production or clock-only PSOs.
static const uint focusBase=auditMap-16384+8192*auditBank;
static uint focusReject=0,focusPrediction=0,focusMaterial=0,focusSteps=0;
static uint focusNodeCount=0,focusEvalCount=0,focusShadowCount=0;
static bool focusReference=false,focusPartial=false;
static bool pressurePacket=false;
void PressureAdd(uint key,uint n);
void FocusAdd(uint key,uint amount){
    if(amount){uint64_t old;u_Work.InterlockedAdd64(focusBase+8*key,uint64_t(amount),old);}
}
// Keys may be different in every lane. Only reduce for a uniform key.
void FocusUniform(uint key,uint amount){
    uint total=WaveActiveSum(amount);if(WaveIsFirstLane())FocusAdd(key,total);
}
void FocusSample(uint key){if(rtrTimingLane)FocusAdd(key,1);}
uint FocusBucket(float a){return !isfinite(a)?7u:a<=0?0u:a<.0001?1u:a<.001?2u:a<.004?3u:a<.01?4u:a<.1?5u:6u;}
float FocusPeak(float3 a){return max(abs(a.x),max(abs(a.y),abs(a.z)));}
void FocusWave(uint base,uint id){
    uint n=WaveActiveCountBits(true);bool equal=WaveActiveAllEqual(id);
    if(WaveIsFirstLane()){
        FocusAdd(base,1);FocusAdd(base+1,n);FocusAdd(base+2,WaveGetLaneCount());
        FocusAdd(base+3,uint(equal));FocusAdd(base+4,uint(n==1));
    }
}
void FocusRoute(uint route,float distance){
    uint reason=route==0?focusReject:route;
    FocusAdd(8+reason,1);
    uint bucket=distance<8?0:distance<16?1:distance<32?2:distance<72?3:distance<92?4:5;
    FocusAdd(64+32*bucket+reason,1);
    FocusAdd(256+32*focusMaterial+reason,1);
    FocusAdd(448+4*focusPrediction+route,1);
    FocusWave(512+5*route,reason);
}
void FocusNode(uint id,bool supported,bool branch){
    ++focusNodeCount;
    if(pressurePacket)PressureAdd(560+uint(supported)+2*uint(branch),1);
    FocusWave(640,id);
    FocusSample(645+uint(supported)+2*uint(branch));
}
void FocusQueryEnd(){
    if(rtrTimingLane){
        FocusAdd(704+min(focusNodeCount,31u),1);
        FocusAdd(736+min(focusEvalCount,15u),1);
        FocusAdd(752+min(focusShadowCount,15u),1);
        FocusAdd(768,focusNodeCount);FocusAdd(769,focusEvalCount);FocusAdd(770,focusShadowCount);
        FocusAdd(771,1);
    }
    uint cost=WaveActiveMax(focusNodeCount),work=WaveActiveSum(focusNodeCount);
    if(WaveIsFirstLane()){FocusAdd(772,cost*WaveGetLaneCount());FocusAdd(773,work);}
}
static uint auditIntegrations=0,auditWaveReason=0,auditLocalQueries=0;
static bool auditReceiverQuery=false;
static uint auditCollectFailure=0,auditCollectSteps=0;
// Separate extension, following the full route map. No address in this bank
// is visible to the retail or clock-only pipelines. Keep atomics wave-uniform
// only when every participating lane has the same key.
static uint pressureBase=0,pressureBefore=0,pressureAfter=0,pressureHeaders=0,pressurePayloads=0;
static uint pressureGroup=0,pressureChosen=0,pressureBlock=0,pressureQueries=0;
// Versioned ledger in unused neighborhood space. Flux masks end at 10992,
// ray records begin at 16384. Two disjoint 320 x uint64 banks, no new UAV.
static const uint ledgerBase=auditMap-65536+11264+2560*auditBank;
static uint ledgerWord=0,ledgerReads=0,ledgerExtra=0,ledgerArea=0,ledgerLane=0;
static uint ledgerSteps=0,ledgerIslands=0,ledgerVisits=0,ledgerAbove=0;
static uint4 ledgerWork=0;
void Ledger(uint k,uint n){
    if(n){uint64_t old;u_Work.InterlockedAdd64(ledgerBase+8*k,uint64_t(n),old);}
}
void LedgerSum(uint k,uint n){uint a=WaveActiveSum(n);if(WaveIsFirstLane())Ledger(k,a);}
void LedgerEval(uint group,uint4 before,uint elapsed){
    uint4 work=ledgerWork-before;
    uint k=256+8*group;
    Ledger(k,1);Ledger(k+1,work.x);Ledger(k+2,work.y);Ledger(k+3,work.z);Ledger(k+4,work.w);
    if(rtrTimingLane){Ledger(k+5,1);Ledger(k+6,elapsed);}
    Ledger(k+7,uint(ledgerLane<=4));
}
static bool pressureSolo=false;
void PressureAdd(uint key,uint n){
    if(n){uint64_t old;u_Work.InterlockedAdd64(pressureBase+key*8,uint64_t(n),old);}
}
void PressureSum(uint key,uint n){uint s=WaveActiveSum(n);if(WaveIsFirstLane())PressureAdd(key,s);}
void PressureStart(uint2 view,uint2 p,uint seq,bool solo){
    pressureBase=auditMap+((4*view.x*view.y+7u)&~7u)+8192*auditBank;
    pressureSolo=solo;
    if(all(p==0)){PressureAdd(0,0x505201u);PressureAdd(1,seq);PressureAdd(2,WaveGetLaneCount());PressureAdd(3,uint(solo));}
}
void PressureWave(uint base){
    uint n=WaveActiveCountBits(true);
    if(WaveIsFirstLane())PressureAdd(base+min(64u,n),1);
}
void PressurePacket(uint index,bool payload){
    if(focusReference)return;
    if(payload)++pressurePayloads;else ++pressureHeaders;
    // Actual active lanes, not an assumption of contiguous pixel ordering.
    uint4 peers=WaveMatch(index);
    uint first=peers.x?firstbitlow(peers.x):peers.y?32u+firstbitlow(peers.y):peers.z?64u+firstbitlow(peers.z):96u+firstbitlow(peers.w);
    PressureSum(payload?9:8,uint(WaveGetLaneIndex()==first));
}
void PressureQuery(uint route,uint roots,uint tasks,uint steps){
    ledgerWork+=uint4(focusNodeCount,focusEvalCount,focusShadowCount,pressureGroup);
    LedgerSum(22,steps);LedgerSum(23,roots);LedgerSum(24,tasks);
    LedgerSum(25,uint(auditReceiverQuery));
    // direct walk / accepted packet / failed packet then full walk
    uint base=352+route*16;
    PressureAdd(base,1);PressureAdd(base+1,roots);PressureAdd(base+2,tasks);PressureAdd(base+3,steps);
    PressureAdd(base+4,focusNodeCount);PressureAdd(base+5,focusEvalCount);PressureAdd(base+6,focusShadowCount);
    PressureAdd(base+7,pressureChosen);PressureAdd(base+8,pressureGroup);
    PressureAdd(400+route*16+min(15u,firstbithigh(max(1u,focusNodeCount))+uint(focusNodeCount>0)),1);
    PressureAdd(448+route*16+min(15u,firstbithigh(max(1u,roots))+uint(roots>0)),1);
    uint band=624+32*min(11u,firstbithigh(max(1u,focusNodeCount))+uint(focusNodeCount>0));
    PressureAdd(band,1);PressureAdd(band+1,focusNodeCount);PressureAdd(band+2,focusEvalCount);
    PressureAdd(band+3,focusShadowCount);PressureAdd(band+4,pressureGroup);
    PressureAdd(band+5,pressureChosen);PressureAdd(band+6,uint(auditReceiverQuery));
    PressureAdd(band+8+min(15u,focusShadowCount),1);
    pressureChosen=pressureGroup=0;++pressureQueries;
}
void AuditDetail(uint field,uint4 words){
    if(auditPatch)u_Work.Store4(auditExtra+((auditPatch-auditSide)/auditStride)*256+field*16,words);
}
uint AuditVisibility(float3 value){
    uint3 v=uint3(round(saturate(value)*1023));return 0x80000000u|v.x|(v.y<<10)|(v.z<<20);
}
void AuditSlotDetail(uint field,uint value){
    if(auditPatch&&auditSlotN&&auditSlotN<=12)
        u_Work.Store(auditExtra+((auditPatch-auditSide)/auditStride)*256+128+field*48+4*(auditSlotN-1),value);
}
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
    if(auditKind==1&&!pressureBlock)pressureBlock=status+8u*uint(t_InstanceAttributes[owner.x].rolesVisibility.w!=0);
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
void AuditVisibilityBin(uint base,float3 value){
    AuditOne(base+(!all(isfinite(value))?3u:all(value<=0)?0u:all(value>=1)?1u:2u));
}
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
    if(all(p==0)){Ledger(0,0x4c3301u);Ledger(1,seq);Ledger(2,WaveGetLaneCount());}
    uint2 tiles=(extent+7)/8,group=p/8;
    uint2 bucket=group*4/tiles;
    uint zone=bucket.x+4*bucket.y;
    uint2 a=(bucket*tiles+3)/4,b=((bucket+1)*tiles+3)/4;
    // A stationary witness in each quadrant separates changing scene facts
    // from merely seeing different coordinates in rotating spatial samples.
    bool stationary=zone==1||zone==7||zone==8||zone==14;
    uint h=((stationary?17u:seq)*0x9e3779b9u+zone*0x7feb352du);h^=h>>16;h*=0x846ca68bu;h^=h>>16;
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
    FocusUniform(0,1);if(all(p==0)){FocusAdd(1,0x464f4301);FocusAdd(2,seq);}
#if RTR_OPTICAL_SINGLE_CHANNEL_GROUP
    AuditSum(225,1);
#endif
}
void AuditFinish(float4 result,float depth){
    LedgerSum(3,1);LedgerSum(4,auditIntegrations);
    LedgerSum(26,ledgerWork.x);LedgerSum(27,ledgerWork.y);LedgerSum(28,ledgerWork.z);LedgerSum(29,ledgerWork.w);
    PressureSum(4,1);PressureSum(5,auditIntegrations);PressureSum(6,pressureHeaders);PressureSum(7,pressurePayloads);
    PressureSum(10,pressureQueries);PressureSum(11,auditTex);
    if(auditBank==0){
        uint word=0x80000000u|pressureBefore|(pressureAfter<<6)|(min(15u,auditIntegrations)<<12)|
            (min(31u,pressureHeaders)<<16)|(min(31u,pressurePayloads)<<21)|(min(31u,auditTex)<<26);
        u_Work.Store(pressureBase+16384+4*auditPixel,word);
    }
    AuditDetail(0,uint4(auditIntegrations,auditLocalQueries,auditWaveReason,0x33444e45u));
    AuditSum(304,uint(auditIntegrations>1));
    Patch(11,uint4(auditNodeN,auditSlotN,auditSegmentN,auditPositive));
    Patch(12,uint4(auditReason,auditRoute,auditLayer,auditTex));
    PatchFloat(13,result);Patch(15,uint4(auditEvidence,asuint(depth),auditHasFlux,0x454e4432u));
    if(auditNodeN>48)AuditSum(226,1);if(auditSlotN>12)AuditSum(227,1);if(auditSegmentN>6)AuditSum(228,1);
    if(auditBank==0){
        // v4: bits 10..23 describe only the single coarse-eligible bed;
        // partial layers cannot overwrite its result. Keep route/flux ABI.
        uint word=0x80000000u|auditRoute|(auditReason<<3)|ledgerWord|
            (uint(auditHasFlux)<<24)|(uint(auditHasLayer)<<25)|(min(auditNodeN,31u)<<26);
        u_Work.Store(auditMap+4*auditPixel,word);
    }
    AuditF(60,result);AuditU(61,uint4(asuint(depth),auditLayer,auditRoute,RtrTimingClock()-auditEntry));
    AuditU(62,uint4(auditNodes,auditSources,auditRays,auditPositive));
    AuditU(63,uint4(auditSource,auditRay,auditCandidate,0x454e4421));
    AuditBin(240,auditNodes);AuditBin(256,auditSources);AuditBin(272,auditRays);AuditBin(288,auditLayer);
    AuditSum(1,1);
    FocusUniform(3,1);
}
