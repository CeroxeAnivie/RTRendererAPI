// Integer tile quotas conserve the exact-pixel budget. Neither admission nor
// an atlas address depends on the order in which groups reach memory.
#if RTR_DIELECTRIC_PASS == 4
#define RTR_SCAN_WIDTH 256
#else
#define RTR_SCAN_WIDTH 64
#endif
groupshared uint rtrScan[RTR_SCAN_WIDTH];
uint RtrInclusiveScan(uint local,uint value){
    rtrScan[local]=value;GroupMemoryBarrierWithGroupSync();
    [unroll]for(uint step=1;step<RTR_SCAN_WIDTH;step*=2){
        uint add=local>=step?rtrScan[local-step]:0;
        GroupMemoryBarrierWithGroupSync();rtrScan[local]+=add;GroupMemoryBarrierWithGroupSync();
    }
    return rtrScan[local];
}
#if RTR_DIELECTRIC_PASS == 4
[numthreads(RTR_SCAN_WIDTH,1,1)]
void main(uint local:SV_GroupIndex){
    uint tiles=RtrTileCount(),span=(tiles+RTR_SCAN_WIDTH-1)/RTR_SCAN_WIDTH;
    uint begin=local*span,end=min(tiles,begin+span);uint2 sum=0;
    for(uint i=begin;i<end;++i){uint2 count=u_RefinementJobs.Load2(RtrTileWord(i));u_RefinementJobs.Store2(RtrTileWord(i),sum);sum+=count;}
    uint2 prefix,total;prefix.x=RtrInclusiveScan(local,sum.x)-sum.x;total.x=rtrScan[RTR_SCAN_WIDTH-1];GroupMemoryBarrierWithGroupSync();
    prefix.y=RtrInclusiveScan(local,sum.y)-sum.y;total.y=rtrScan[RTR_SCAN_WIDTH-1];
    for(uint i=begin;i<end;++i)u_RefinementJobs.Store2(RtrTileWord(i),prefix+u_RefinementJobs.Load2(RtrTileWord(i)));
    if(local==0){uint2 jobs=min(total,g.opticalViewport.zw);
        u_RefinementJobs.Store2(RtrTileWord(tiles),total);u_RefinementJobs.Store2(0,jobs);
        uint perGroup=RtrRefinementCellsPerGroup(RtrRefinementStride());
        u_RefinementDispatch.Store3(0,uint3((jobs.x+jobs.y+perGroup-1)/perGroup,1,1));}
}
#else
groupshared uint rtrCells[256];
uint RtrTileQuotaPrefix(uint prefix,uint jobs,uint total){return uint((uint64_t(prefix)*jobs)/total);}
uint RtrCellOrder(uint ordinal,uint tile){return (reversebits(ordinal)>>24)^((tile*157u)&255u);}
[numthreads(RTR_SCAN_WIDTH,1,1)]
void main(uint2 thread:SV_DispatchThreadID,uint local:SV_GroupIndex){
    uint header=thread.x+thread.y*65536u,tile=header>>6,tiles=RtrTileCount();if(tile>=tiles)return;
    bool valid=header<RtrMetadataTexels();uint base=local*4;
    uint4 range=u_RefinementJobs.Load4(RtrTileWord(tile));
    if(all(range.xy==range.zw))return;
    uint2 total=u_RefinementJobs.Load2(RtrTileWord(tiles)),jobs=min(total,g.opticalViewport.zw);
    uint2 begin=range.xy,end=range.zw;
    [unroll]for(uint h=0;h<2;h++)if(total[h]>jobs[h]){begin[h]=RtrTileQuotaPrefix(begin[h],jobs[h],total[h]);end[h]=RtrTileQuotaPrefix(end[h],jobs[h],total[h]);}
    uint4 flags=0;if(valid)flags=uint4(u_Refinement[RtrAtlasPosition(header)]);
    [unroll]for(uint i=0;i<4;i++)rtrCells[base+i]=flags[i];GroupMemoryBarrierWithGroupSync();
    // The permutation is an admission policy, not an execution order. Gather
    // only when a class has to drop cells, then issue surviving neighbours together.
    if(any(end-begin<range.zw-range.xy)){
        uint4 order,selected;[unroll]for(uint j=0;j<4;j++){order[j]=RtrCellOrder(base+j,tile);selected[j]=rtrCells[order[j]];}
        uint2 admitted;[unroll]for(uint h=0;h<2;h++){
            uint4 f=uint4(selected==h+1);uint n=f.x+f.y+f.z+f.w;
            admitted[h]=RtrInclusiveScan(local,n)-n;GroupMemoryBarrierWithGroupSync();}
        [unroll]for(uint j=0;j<4;j++){uint cls=selected[j];if(cls){uint h=cls-1;
            if(admitted[h]++>=end[h]-begin[h])cls=0;}
            rtrCells[order[j]]=cls;}
        GroupMemoryBarrierWithGroupSync();
        flags=uint4(rtrCells[base],rtrCells[base+1],rtrCells[base+2],rtrCells[base+3]);
    }
    uint2 rank;[unroll]for(uint h=0;h<2;h++){
        uint4 f=uint4(flags==h+1);uint count=f.x+f.y+f.z+f.w;
        rank[h]=RtrInclusiveScan(local,count)-count;GroupMemoryBarrierWithGroupSync();}
    int4 pointers=0;
    [unroll]for(uint k=0;k<4;k++){
        if(flags[k]){uint h=flags[k]-1,job=begin[h]+rank[h]++;
            pointers[k]=h==0?int(job+1):-int(job+1);
            u_RefinementJobs.Store(4*(2+(h==0?job:jobs.x+job)),tile*256+base+k);}
    }
    if(valid)u_Refinement[RtrAtlasPosition(header)]=float4(pointers);
}
#endif
