#define RTR_PAGE_CLASSIFY
struct Frame {uint4 view;float4 origin;uint4 bounceReady;};
static const Frame world={uint4(69,53,0,0),float4(0,0,0,PAGE_X+256*PAGE_Y+65536*WORKERS),uint4(0,0,0,0)};
struct Source {float4 position,cone,extent;};
static const Source t_Sources[1]={(Source)0};
bool RtrRegionLookup(float3 p,out uint s,out uint c){s=c=0;return false;}
RWByteAddressBuffer u_Work:register(u0);
#include "RtrWorldBatch.hlsli"
#include "RtrWorldPages.hlsli"
// Actual shipping indexing, barriers and indirect argument production.
// Entirely empty, single-kind, mixed and partial tiles share one dispatch.
[numthreads(RTR_PAGE_THREADS,1,1)]
void produce(uint page:SV_GroupID,uint lane:SV_GroupIndex){
    if(page>=RtrPageCount())return;
    RtrBatchBegin(lane);
    for(uint i=lane;i<RtrPageArea();i+=RTR_PAGE_THREADS){
        uint2 p=RtrPagePixel(page,i);rtrTickets[i]=0xffffffffu;
        if(any(p>=world.view.xy)||p.x<16)continue;
        uint bin=p.x<32?0:p.y<16?15:(13*p.x+p.y)%16;
        rtrTickets[i]=RtrReserve(bin)|(bin<<24);
    }
    RtrBatchPrefix(lane);
    if(!lane){RtrPublishPages(page,0,0,rtrBinStart[14]);RtrPublishPages(page,1,rtrBinStart[14],rtrBatchTotal-rtrBinStart[14]);}
    for(uint j=lane;j<RtrPageArea();j+=RTR_PAGE_THREADS){
        uint key=rtrTickets[j];if(key==0xffffffffu)continue;
        uint at=rtrBinStart[(key>>16)&15]+(key&65535);
        u_Work.Store(RtrPageAddress(page,at),j|((key>>24)<<12));
    }
}
[numthreads(WORKERS,1,1)]
void consume(uint2 group:SV_GroupID,uint lane:SV_GroupIndex){
    uint2 p;uint ticket;
    if(!RtrPageFetch(group,lane,KIND,p,ticket))return;
    uint old;
    if(any(p>=world.view.xy)){u_Work.InterlockedAdd(0,1,old);return;}
    u_Work.InterlockedAdd(160000+4*(p.x+69*p.y),1+32*KIND+2*(ticket>>12),old);
}
