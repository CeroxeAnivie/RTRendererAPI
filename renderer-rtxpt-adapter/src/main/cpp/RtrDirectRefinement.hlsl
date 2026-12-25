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
bool HasInteriorShadow(int2 cell){
    if((g.grid.z&256u)==0)return false;
    // Links are owned by their lower-index endpoint. Both endpoint cells
    // contain display centres between the taps, including across tile edges.
    float4 here=t_Contours.Load(int3(cell,0));
    if(RtrInteriorShadow(here.x,here.z)||RtrInteriorShadow(here.x,here.w))return true;
    if(cell.x>0){
        float4 left=t_Contours.Load(int3(cell-int2(1,0),0));
        if(RtrInteriorShadow(left.x,left.z))return true;
    }
    if(cell.y>0){
        float4 above=t_Contours.Load(int3(cell-int2(0,1),0));
        if(RtrInteriorShadow(above.x,above.w))return true;
    }
    return false;
}
uint DirectPriority(int2 cell){
    float depth=t_Depth.Load(int3(cell,0));
    if(depth<0)return 0;
    float distance=t_Receiver.Load(int3(cell,0)).w;
    if(distance<=0)return 0;
    float surfaceBand=max(.18,.12*distance);
    // A 3x3 reconstruction footprint alone can miss the opposite side of a
    // relief shadow after even a subpixel move. Pool over adjacent footprints
    // but exclude sky, non-relief hits and separated depth layers.
    float3 lo=t_Gain.Load(int3(cell,0)).rgb,hi=lo;
    float deepest=depth;
    [loop]for(int y=-3;y<=3;y++)[loop]for(int x=-3;x<=3;x++){
        if(x==0&&y==0)continue;
        int2 q=clamp(cell+int2(x,y),0,int2(g.grid.xy)-1);
        float d=t_Depth.Load(int3(q,0));
        if(d<0||abs(t_Receiver.Load(int3(q,0)).w-distance)>surfaceBand)continue;
        deepest=max(deepest,d);
        float3 gain=t_Gain.Load(int3(q,0)).rgb;
        lo=min(lo,gain);hi=max(hi,gain);
    }
    float3 contrast=hi-lo;
    float range=max(contrast.x,max(contrast.y,contrast.z));
    if(deepest<.008||range<=.12)return 0;
    // After the absolute floor, rank the proportional shading loss, not how
    // bright the lit texel happened to be. Reserve bins for strong variation.
    float3 relative=contrast/max(hi,.25);
    float risk=max(relative.x,max(relative.y,relative.z))*min(1.,6./max(distance,6.));
    return 1+min(PriorityBins-1,uint(max(0.,risk-.5)*40.));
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
            bool shadow=HasInteriorShadow(cell);
            uint priority=shadow?PriorityBins:DirectPriority(cell);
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
        for(int i=int(PriorityBins)-1;i>=0;--i){
            if(!totals[i])continue;
            cutoff=i+1;count=totals[i];admitted=min(count,g.opticalViewport.z-jobs);jobs+=admitted;
            if(jobs==g.opticalViewport.z)break;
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
            u_Jobs.Store(4*(4+job),(header*4+k)|(flags[k]<0?ShadowJob:0u));pointers[k]=job+1;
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
            &&((entry&ShadowJob)!=0||(hit.reliefTexture>=0&&hit.distance<24))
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
