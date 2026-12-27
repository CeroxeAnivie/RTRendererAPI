// Same-frame display-centre direct light. Passes 0, 3 and 4 select work in
// decreasing order of visible contrast; 1 and 2 shade the selected sites.
#define RTR_NATIVE_LIGHTING_LIBRARY
#define RTR_DIRECT_ONLY 1
#define RTR_DISPLAY_RECEIVER 1
#define RTR_WORK_STATISTICS 0
#define RTR_SHARED_SHADOW_TRAVERSAL 1
#if RTR_RELIEF_PASS == 2
#define RTR_LIGHT_GROUP_CAPACITY 1
#define RTR_MAX_COMPOSITION 2
#define RTR_EXACT_SOLID_SHADOW 1
#define RTR_ADAPTIVE_VISIBILITY 1
#define RTR_ORDERED_CHANNEL_LIGHTS 1
#define RTR_SHADOW_RECTANGLE 1
#endif
#include "RtrNativeLighting.hlsl"
#include "RtrSunSegment.hlsli"

// Internal queue only. Grid dimensions are capped at 16384; atlas pointers stay numeric.
static const uint ShadowJob=0x80000000u;
RWTexture2D<float4> u_Refinement : register(u17);
uint2 AtlasPosition(uint index){return uint2(index%g.grid.x,index/g.grid.x);}
uint HeaderCount(){return (g.grid.x*g.grid.y+3)/4;}
#if RTR_RELIEF_PASS == 0 || RTR_RELIEF_PASS >= 3
Texture2D<float4> t_Gain : register(t17);
Texture2D<float> t_Depth : register(t18);
Texture2D<float4> t_Receiver : register(t19);
Texture2D<float4> t_Contours : register(t20);
RWByteAddressBuffer u_Jobs : register(u18);
RWByteAddressBuffer u_Dispatch : register(u19);
static const uint PriorityBins=16;
uint TileCount(){return (HeaderCount()+63)/64;}
// [job count, cutoff bucket, cutoff count, cutoff admitted, jobs..., tile bin prefixes...]
uint TileOffset(uint tile){return 4*(4+g.opticalViewport.z+PriorityBins*tile);}

#if RTR_RELIEF_PASS == 0
groupshared uint tileHistogram[PriorityBins];
// A discontinuity can leave a display centre with no representative on its
// sheet, or with only the opposite side of a shadow. Do not extend a profile
// through that gap. Rank the affected footprints in the existing job budget.
float3 GridDirection(int2 cell){
    float2 scale=float2(g.opticalViewport.xy)/float2(g.grid.xy);
    return RtrCameraDirection((float2(cell)+.5)*scale);
}
float Peak(float3 value){return max(value.x,max(value.y,value.z));}
bool SameSheet(float4 a,float4 b,float3 delta){
    return dot(a.xyz,b.xyz)>=.995&&max(abs(dot(delta,a.xyz)),abs(dot(delta,b.xyz)))<=.045*length(delta)+1e-5;
}
uint ContributionPriority(float risk){
    return 1+min(PriorityBins-3,uint(saturate(risk/(1.+risk))*float(PriorityBins-2)));
}
float4 Geometry(int2 cell){return RtrUnpackRefinementGeometry(t_Depth.Load(int3(cell,0)));}
// Inspect only the four incident links. A resolved same-sheet contour already
// has its own measured visibility; it does not require a second full shade.
uint DirectPriority(int2 cell){
    bool sun=(g.grid.z&256u)!=0;
    float4 here=sun?t_Contours.Load(int3(cell,0)):0;
    if(RtrInteriorShadow(here.x,here.z)||RtrInteriorShadow(here.x,here.w))return PriorityBins;
    float4 geometry=Geometry(cell);
    bool relief=geometry.w>=0&&g.opticalViewport.w!=0;
    if(!relief&&(!sun||abs(here.x)>1.5||here.x==0))return 0;
    float4 center=relief?t_Gain.Load(int3(cell,0)):0;
    relief=relief&&(!RtrCoverageEnabled()||RtrDirectEvidenceDetailEligible(center.a));
    float risk=0.;bool broken=false;
    [loop]for(int i=0;i<4;++i){
        int axis=i&1;
        int2 q=cell+(i<2?-1:1)*(axis==0?int2(1,0):int2(0,1));
        if(any(q<0)||any(q>=int2(g.grid.xy)))continue;
        float4 peer=sun?t_Contours.Load(int3(q,0)):0;
        // The lower-index endpoint owns the profile; admit both sides.
        if(i<2&&RtrInteriorShadow(peer.x,peer[2+axis]))return PriorityBins;
        bool crossing=RtrShadowTransition(here.x,peer.x);
        if(!crossing&&!relief)continue;
        float4 candidate=Geometry(q);
        if(!crossing&&candidate.w<0)continue;
        float4 a=float4(geometry.xyz,t_Receiver.Load(int3(cell,0)).w);
        float4 b=float4(candidate.xyz,t_Receiver.Load(int3(q,0)).w);
        if(!(a.w>0&&b.w>0)||dot(a.xyz,a.xyz)<.5||dot(b.xyz,b.xyz)<.5)continue;
        float3 delta=GridDirection(q)*b.w-GridDirection(cell)*a.w;
        if(!SameSheet(a,b,delta)){broken=broken||crossing;continue;}
        if(!relief||candidate.w<0)continue;
        float4 gain=t_Gain.Load(int3(q,0));
        if(RtrCoverageEnabled()&&!RtrDirectEvidenceDetailEligible(gain.a))continue;
        // This link already supplies a projected same-plane footprint. No
        // camera probes or remote relief extrema are needed for ranking.
        float span=length(delta)*float(g.grid[axis])/float(g.opticalViewport[axis]);
        float depth=max(geometry.w,candidate.w);
        risk=max(risk,Peak(abs(gain.rgb-center.rgb))*depth/max(depth+span,1e-6));
    }
    if(broken)return PriorityBins-1;
    return risk>1./255.?ContributionPriority(4.*risk):0;
}

[numthreads(64,1,1)]
void main(uint2 thread:SV_DispatchThreadID,uint lane:SV_GroupIndex){
    uint header=thread.x+thread.y*65536u;
    if((header>>6)>=TileCount())return;
    if(lane<PriorityBins)tileHistogram[lane]=0;
    GroupMemoryBarrierWithGroupSync();
    if(header<HeaderCount()){
        float4 flags=0;
        [loop]for(uint k=0;k<4;k++){
            uint index=header*4+k;
            if(index>=g.grid.x*g.grid.y)break;
            int2 cell=int2(AtlasPosition(index));
            uint priority=DirectPriority(cell);
            bool shadow=priority>=PriorityBins-1;
            // Negative scratch entries retain the reason through quota selection.
            if(priority){flags[k]=shadow?-float(priority):float(priority);InterlockedAdd(tileHistogram[priority-1],1);}
        }
        u_Refinement[AtlasPosition(header)]=flags;
    }
    GroupMemoryBarrierWithGroupSync();
    if(lane<PriorityBins)u_Jobs.Store(TileOffset(header>>6)+4*lane,tileHistogram[lane]);
}
#elif RTR_RELIEF_PASS == 3
groupshared uint spans[256];
groupshared uint totals[PriorityBins];

[numthreads(256,1,1)]
void main(uint lane:SV_GroupIndex){
    uint bin=lane/16,section=lane%16,tiles=TileCount(),span=(tiles+15)/16;
    uint first=section*span,end=min(tiles,first+span);
    uint sum=0;
    for(uint tile=first;tile<end;++tile){
        uint address=TileOffset(tile)+4*bin;
        uint count=u_Jobs.Load(address);
        u_Jobs.Store(address,sum);sum+=count;
    }
    spans[lane]=sum;GroupMemoryBarrierWithGroupSync();
    uint prefix=0,total=0;
    [unroll]for(uint i=0;i<16;++i){uint count=spans[16*bin+i];if(i<section)prefix+=count;total+=count;}
    if(section==0){totals[bin]=total;u_Jobs.Store(TileOffset(tiles)+4*bin,total);}
    for(uint tile=first;tile<end;++tile){uint at=TileOffset(tile)+4*bin;u_Jobs.Store(at,prefix+u_Jobs.Load(at));}
    GroupMemoryBarrierWithGroupSync();
    if(lane==0){
        uint jobs=0,cutoff=1,count=0,admitted=0;
        // Priority changes order only. The planner has already charged all
        // display sites, including coverage repairs, to the same capacity.
        uint limit=g.opticalViewport.z;
        for(int i=int(PriorityBins)-1;i>=0;--i){
            if(!totals[i])continue;
            cutoff=i+1;count=totals[i];admitted=min(count,limit-jobs);jobs+=admitted;
            if(jobs==limit)break;
        }
        u_Jobs.Store4(0,uint4(jobs,cutoff,count,admitted));
        uint2 stride=(g.opticalViewport.xy+g.grid.xy-1)/g.grid.xy;
        uint perGroup=64/(stride.x*stride.y);
        u_Dispatch.Store3(0,uint3((jobs+perGroup-1)/perGroup,1,1));
    }
}
#else
groupshared uint priorities[256],ranks[64];

// Spread only the tied cutoff class when over budget. Higher risk cells are
// always contiguous, and no low-risk cell can displace a higher-risk cell.
uint CutoffPrefix(uint prefix,uint admitted,uint count){return uint(uint64_t(prefix)*admitted/max(count,1));}
uint CountPrefix(uint lane,uint count){
    ranks[lane]=count;GroupMemoryBarrierWithGroupSync();
    [unroll]for(uint step=1;step<64;step*=2){
        uint add=lane>=step?ranks[lane-step]:0;
        GroupMemoryBarrierWithGroupSync();ranks[lane]+=add;GroupMemoryBarrierWithGroupSync();
    }
    return ranks[lane]-count;
}
[numthreads(64,1,1)]
void main(uint2 thread:SV_DispatchThreadID,uint lane:SV_GroupIndex){
    uint header=thread.x+thread.y*65536u,tile=header>>6;
    if(tile>=TileCount())return;
    uint4 quota=u_Jobs.Load4(0);
    if(quota.x==0){
        if(header<HeaderCount())u_Refinement[AtlasPosition(header)]=0;
        return;
    }
    uint cutoff=quota.y,bin=cutoff-1;
    uint first=u_Jobs.Load(TileOffset(tile)+4*bin),end=u_Jobs.Load(TileOffset(tile+1)+4*bin);
    uint tiedBegin=CutoffPrefix(first,quota.w,quota.z),tiedEnd=CutoffPrefix(end,quota.w,quota.z);
    bool valid=header<HeaderCount();
    float4 flags=valid?u_Refinement[AtlasPosition(header)]:0;
    uint4 p=uint4(abs(flags));
    uint base=4*lane;
    if(tiedEnd-tiedBegin<end-first){
        [unroll]for(uint k=0;k<4;++k)priorities[base+k]=p[k];
        GroupMemoryBarrierWithGroupSync();
        uint4 order,priority;
        [unroll]for(uint k=0;k<4;++k){order[k]=(reversebits(base+k)>>24)^((tile*157)&255);priority[k]=priorities[order[k]];}
        uint rank=CountPrefix(lane,countbits((priority.x==cutoff?1u:0)|(priority.y==cutoff?2u:0)|(priority.z==cutoff?4u:0)|(priority.w==cutoff?8u:0)));
        [unroll]for(uint k=0;k<4;++k){uint cls=priority[k];if(cls==cutoff&&rank++>=tiedEnd-tiedBegin)cls=0;priorities[order[k]]=cls;}
        GroupMemoryBarrierWithGroupSync();
        p=uint4(priorities[base],priorities[base+1],priorities[base+2],priorities[base+3]);
    }
    uint begin=tiedBegin;
    for(uint k=cutoff;k<PriorityBins;++k)begin+=u_Jobs.Load(TileOffset(tile)+4*k);
    uint4 admitted=uint4(p>=cutoff);
    uint rank=CountPrefix(lane,admitted.x+admitted.y+admitted.z+admitted.w);
    if(valid){
        uint4 pointers=0;
        [unroll]for(uint k=0;k<4;++k)if(admitted[k]){
            uint job=begin+rank++;
            bool coverage=flags[k]<0.;
            u_Jobs.Store(4*(4+job),(header*4+k)|(coverage?ShadowJob:0u));
            pointers[k]=job+1;
        }
        u_Refinement[AtlasPosition(header)]=float4(pointers);
    }
}
#endif
#else
ByteAddressBuffer t_Jobs : register(t16);
uint2 CellBegin(uint2 cell){return (2*cell*g.opticalViewport.xy+g.grid.xy-1)/(2*g.grid.xy);}

[numthreads(64,1,1)]
void main(uint group:SV_GroupID,uint lane:SV_GroupIndex){
    uint2 stride=(g.opticalViewport.xy+g.grid.xy-1)/g.grid.xy;
    uint pixels=stride.x*stride.y,perGroup=64/pixels;
    uint job=group*perGroup+lane/pixels,site=lane%pixels;
    if(lane>=perGroup*pixels||job>=t_Jobs.Load(0))return;
    uint entry=t_Jobs.Load(4*(4+job));
    uint2 cell=AtlasPosition(entry&~ShadowJob);
    uint2 pixel=CellBegin(cell)+uint2(site%stride.x,site/stride.x);
    float4 result=0;
    if(all(pixel<CellBegin(cell+1))){
        float3 ray=RtrCameraDirection(float2(pixel)+.5);
        RtrReceiver hit;
        if(RtrTrace(g.cameraNear.xyz,ray,1e20,1,hit)
            &&((entry&ShadowJob)!=0||hit.reliefTexture>=0)
            &&hit.opacity>=.99&&hit.transmission<.01&&hit.diffuseWeight>0){
            RtrSetSourcePixel(pixel);
            RtrPrepareCoverage(hit,pixel);
            float3 gain=RtrDirectGain(hit);
            if(all(isfinite(gain)))result=float4(clamp(gain,0,65504),hit.distance);
        }
    }
    u_Refinement[AtlasPosition(HeaderCount()+job*pixels+site)]=result;
}
#endif
