// Each cell keeps all of its viewport rays in the same group. The disoccluded return has its own
// colour endpoints and a three-bit selector for each exact viewport ray. All
// fields are numeric integers representable in a float, not NaN bit payloads.
groupshared float4 detailColor[64],detailPlane[64],footprintLight[64],footprintExit[64];
groupshared uint footprintMode[64],footprintVolume[64];
groupshared float4 paneFirstWall[64],paneEscape[64];
groupshared uint paneBounces[64];

// Signed difference of exit times, multiplied by both positive denominators.
// Both planes and the entry intersection are in camera-relative world space.
float RtrExitSplit(float2 pixel,float4 entry,float4 a,float4 b,float eta){
    float3 ray=RtrOpticalCameraDirection(pixel,g.opticalViewport.xy);
    float entryCos=dot(entry.xyz,ray);
    if(entryCos>=-.0001)return 1e20;
    float3 entryPoint=ray*(entry.w/entryCos);
    float3 inside=refract(ray,entry.xyz,eta);
    float2 speed=float2(dot(a.xyz,inside),dot(b.xyz,inside));
    if(any(speed<=.0001))return 1e20;
    return (a.w-dot(a.xyz,entryPoint))*speed.y-(b.w-dot(b.xyz,entryPoint))*speed.x;
}

// Box integral of a linearly varying signed split over the pixel. This agrees
// with the ray-plane solution at a planar edge without tracing extra rays.
float RtrExitBoxArea(float center,float2 gradient){
    float2 g=abs(gradient);
    float a=max(g.x,g.y),b=min(g.x,g.y),u=.5*(a+b)-center;
    if(u<=0||a<=1e-8)return 0;
    if(u>=a+b)return 1;
    if(b<=1e-8)return u/a;
    if(u<b)return u*u/(2*a*b);
    if(u>a){float v=a+b-u;return 1-v*v/(2*a*b);}
    return (u-.5*b)/a;
}

float3 RtrExitEdgeFootprint(uint local,uint2 pixel,uint2 offset,uint2 stride,float3 color){
    float4 entry=detailPlane[local],exitPlane=footprintExit[local];
    uint mode=footprintMode[local];
    if(mode==0)return color;
    float2 center=float2(pixel)+.5;
    const int2 sides[4]={int2(-1,0),int2(1,0),int2(0,-1),int2(0,1)};
    [loop]for(uint i=0;i<4;++i){
        int2 dst=int2(offset)+sides[i];
        if(any(dst<0)||any(dst>=int2(stride)))continue;
        uint j=uint(int(local)+sides[i].x+sides[i].y*int(stride.x));
        uint other=footprintMode[j];
        if(other==0||footprintVolume[j]!=footprintVolume[local])continue;
        float4 e=detailPlane[j];
        if(dot(entry.xyz,e.xyz)<.99999||abs(entry.w-e.w)>.003)continue;
        float4 a=footprintExit[j],b=exitPlane;
        if(other==mode){
            // Neither ray changes its first side-wall hit. Their last reflection
            // differs by one: compare that wall in unfolded space to the escape.
            uint here=paneBounces[local],there=paneBounces[j];
            if(mode!=2u||min(here,there)<2u||max(here,there)-min(here,there)!=1u)continue;
            float4 wall=paneFirstWall[local],wallTap=paneFirstWall[j];
            float4 end=paneEscape[local],endTap=paneEscape[j];
            if(dot(wall.xyz,wallTap.xyz)<.99999||abs(wall.w-wallTap.w)>.001||
               dot(end.xyz,endTap.xyz)<.99999||abs(end.w-endTap.w)>.001)continue;
            wall.w+=.125f*min(here,there);
            a=here<there?wall:end;
            b=here<there?end:wall;
        }
        if(abs(dot(a.xyz,b.xyz))>.001)continue;
        float4 tap=footprintLight[j];
        float3 contrast=abs(color-tap.rgb)/max(.025,max(color,tap.rgb));
        if(max(contrast.x,max(contrast.y,contrast.z))<.45)continue;
        float eta=footprintLight[local].w;
        if(abs(eta-tap.w)>1e-5)continue;
        float current=RtrExitSplit(center,entry,a,b,eta);
        float adjacent=RtrExitSplit(center+sides[i],entry,a,b,eta);
        // Trust a pair only if reversing the known hit is what its geometry predicts.
        if(current<0||current>1e10||adjacent>0)continue;
        float2 gradient=float2(
            RtrExitSplit(center+float2(.5,0),entry,a,b,eta)-RtrExitSplit(center-float2(.5,0),entry,a,b,eta),
            RtrExitSplit(center+float2(0,.5),entry,a,b,eta)-RtrExitSplit(center-float2(0,.5),entry,a,b,eta));
        if(any(abs(gradient)>1e10))continue;
        return lerp(color,tap.rgb,RtrExitBoxArea(current,gradient));
    }
    return color;
}
uint RtrPaletteWord(float3 color){uint3 q=uint3(round(saturate(color)*255));return q.x|(q.y<<8)|(q.z<<16);}
[numthreads(64,1,1)]
void main(uint local:SV_GroupIndex,uint group:SV_GroupID){
    uint2 stride=RtrRefinementStride();uint pixels=stride.x*stride.y,perGroup=RtrRefinementCellsPerGroup(stride);
    uint slot=local/pixels,lane=local-slot*pixels,base=local-lane,job=group*perGroup+slot;
    uint2 counts=t_RefinementJobs.Load2(0);bool active=slot<perGroup&&job<counts.x+counts.y,compact=job>=counts.x;
    uint2 cell=0,begin=0,end=0;
    if(active){cell=RtrAtlasPosition(t_RefinementJobs.Load(4*(2+job)));begin=RtrViewportCellBegin(cell);end=RtrViewportCellBegin(cell+1);}
    uint2 p=begin+uint2(lane%stride.x,lane/stride.x);bool used=active&&all(p<end);
    float4 sample=0;
    if(used)sample=RtrTraceViewportPixel(p);
    detailPlane[local]=used?rtrEntryPlane:0;
    footprintLight[local]=used?float4(sample.rgb,rtrEntryEta):0;
    footprintExit[local]=used?rtrFirstExitPlane:0;
    footprintVolume[local]=used?rtrFootprintVolume:0;
    footprintMode[local]=used&&sample.a>0?rtrExitMode:0;
    paneFirstWall[local]=used?rtrPaneFirstWall:0;
    paneEscape[local]=used?rtrPaneEscape:0;
    paneBounces[local]=used&&any(rtrPaneEscape.xyz!=0)?rtrPaneBounceCount:0;
    GroupMemoryBarrierWithGroupSync();
    if(used) {
        sample.rgb=RtrExitEdgeFootprint(local,p,p-begin,stride,sample.rgb);
        if(!compact)u_Refinement[RtrAtlasPosition(RtrMetadataTexels()+job*pixels+lane)]=sample;
    }
    if(group*perGroup+perGroup<=counts.x || counts.y==0)return;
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
