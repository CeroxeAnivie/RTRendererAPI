// Each cell keeps all of its viewport rays in the same group. The disoccluded return has its own
// colour endpoints and a three-bit selector for each exact viewport ray. All
// fields are numeric integers representable in a float, not NaN bit payloads.
groupshared float4 detailColor[64],detailPlane[64];
uint RtrPaletteWord(float3 color){uint3 q=uint3(round(saturate(color)*255));return q.x|(q.y<<8)|(q.z<<16);}
[numthreads(64,1,1)]
void main(uint local:SV_GroupIndex,uint group:SV_GroupID){
    uint2 stride=RtrRefinementStride();uint pixels=stride.x*stride.y,perGroup=RtrRefinementCellsPerGroup(stride);
    uint slot=local/pixels,lane=local-slot*pixels,base=local-lane,job=group*perGroup+slot;
    uint2 counts=t_RefinementJobs.Load2(0);bool active=slot<perGroup&&job<counts.x+counts.y,compact=job>=counts.x;
    uint2 cell=0,begin=0,end=0;
    if(active){cell=RtrAtlasPosition(t_RefinementJobs.Load(4*(2+job)));begin=RtrViewportCellBegin(cell);end=RtrViewportCellBegin(cell+1);}
    uint2 p=begin+uint2(lane%stride.x,lane/stride.x);bool used=active&&all(p<end);
    float4 sample=0;if(used){
        sample=RtrTraceViewportPixel(p);
        if(!compact)u_Refinement[RtrAtlasPosition(RtrMetadataTexels()+job*stride.x*stride.y+lane)]=sample;
    }
    // Exact-only groups have already stored the final pixels. No palette or barrier is needed.
    if(group*perGroup+perGroup<=counts.x || counts.y==0)return;
    detailPlane[local]=used?rtrEntryPlane:0;
    float3 light=max(sample.rgb,0);detailColor[local]=float4(sqrt(light/(1+light)),used?(sample.a>0?1:-1):0);
    GroupMemoryBarrierWithGroupSync();
    if(lane||!active||!compact)return;
    uint address=g.grid.x*g.grid.y-1-(job-counts.x);
    // A single compressed tile must not bridge two entry planes. Leave an
    // invalid payload instead of painting radiance on an unrelated raster face.
    float4 plane=detailPlane[base];float3 lo=detailColor[base].rgb,hi=lo;float farthest=-1;
    [loop]for(uint i=0;i<pixels;i++){
        float4 v=detailColor[base+i];if(v.a==0)continue;
        if(v.a<0||dot(plane.xyz,detailPlane[base+i].xyz)<.99999||abs(plane.w-detailPlane[base+i].w)>.003){u_Refinement[RtrAtlasPosition(address)]=0;return;}
        float3 d=v.rgb-lo;float d2=dot(d,d);if(d2>farthest){farthest=d2;hi=v.rgb;}
    }
    farthest=-1;
    [loop]for(uint j=0;j<pixels;j++){float4 v=detailColor[base+j];if(v.a==0)continue;
        float3 d=v.rgb-hi;float d2=dot(d,d);if(d2>farthest){farthest=d2;lo=v.rgb;}}
    float3 axis=hi-lo;float inv=rcp(max(dot(axis,axis),1e-12));uint2 selectors=0;
    [loop]for(uint k=0;k<pixels;k++){float t=saturate(dot(detailColor[base+k].rgb-lo,axis)*inv);
        selectors[k>>3]|=uint(round(t*7))<<(3*(k&7));}
    u_Refinement[RtrAtlasPosition(address)]=float4(RtrPaletteWord(lo)+1,RtrPaletteWord(hi),selectors);
}
