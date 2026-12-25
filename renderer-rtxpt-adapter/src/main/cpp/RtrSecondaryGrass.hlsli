// One measured cutout receiver plane in otherwise unused contour texels.
static const float RtrGrassDiagonal=0.7071067811865475;
static const float RtrGrassPlaneTolerance=.0001;

bool RtrGrassOrientation(float3 n,out bool minusZ){
    minusZ=n.x*n.z<0;
    return abs(n.y)<1e-5&&all(abs(abs(n.xz)-RtrGrassDiagonal)<1e-5);
}
float3 RtrGrassNormal(bool minusZ){return float3(RtrGrassDiagonal,0,minusZ?-RtrGrassDiagonal:RtrGrassDiagonal);}
int3 RtrGrassBlock(float3 relative){return int3(floor(frac(g.cameraNear.xyz)+relative));}

struct RtrGrassCell {int3 block;float offset,rayLimit;bool minusZ;uint2 first,end;float2 step;};
bool RtrGrassOwner(uint2 pixel,out float4 primary){
    primary=0;
    uint2 display=g.opticalViewport.xy;
    if((g.grid.z&(256|4|1))!=(256|4|1)||any((display+2)/3!=g.grid.xy))return false;
    primary=u_Geometry[pixel];bool minusZ;
    return primary.w>0&&RtrGrassOrientation(primary.xyz,minusZ);
}
RtrGrassCell RtrGrassPrepare(uint2 pixel,float4 primary){
    RtrGrassCell cell;uint2 display=g.opticalViewport.xy;
    bool primaryMinus=primary.x*primary.z<0;cell.minusZ=primaryMinus;
    float3 primaryPosition=ReceiverRelative(pixel,primary.w);
    cell.offset=dot(RtrGrassNormal(primaryMinus),primaryPosition);
    cell.block=RtrGrassBlock(primaryPosition);
    // Only hits in primaryBlock can contribute. Bound by its farthest corner
    // plus roundoff, retaining the entire foreground occlusion segment.
    float3 blockCenter=float3(cell.block)+.5-frac(g.cameraNear.xyz);
    float farCorner=length(abs(blockCenter)+.5);
    cell.rayLimit=farCorner+max(.001,farCorner*1e-5);
    cell.first=(2*pixel*display+g.grid.xy-1)/(2*g.grid.xy);
    cell.end=(2*(pixel+1)*display+g.grid.xy-1)/(2*g.grid.xy);
    cell.step=float2(g.grid.xy)/float2(display);
    return cell;
}
#ifdef RTR_UNIFORM_GRASS_PACKET
// Use the primary field only as a flatness test. The actual gain comes from
// a fresh display-centre measurement and holes still require their own ray.
bool RtrUniformGrass(uint2 pixel,float4 primary){
    if(any(pixel==0)||any(pixel+1>=g.grid.xy))return false;
    float4 anchor=u_Direct[pixel];
    if(anchor.w==0||!all(isfinite(anchor))||any(anchor.xyz<0)||any(anchor.xyz>2))return false;
    float3 origin=ReceiverRelative(pixel,primary.w);
    uint support=0;
    [unroll]for(int j=-1;j<=1;j++)[unroll]for(int i=-1;i<=1;i++){
        if(i==0&&j==0)continue;
        uint2 q=uint2(int2(pixel)+int2(i,j));float4 other=u_Geometry[q];
        if(any(abs(other.xyz-primary.xyz)>1e-5)||other.w<=0||abs(other.w-primary.w)>.09)continue;
        float3 delta=ReceiverRelative(q,other.w)-origin;
        if(abs(dot(primary.xyz,delta))>RtrGrassPlaneTolerance)continue;
        if(!all(abs(u_Direct[q].xyz-anchor.xyz)<.025))return false;
        ++support;
    }
    return support>=3;
}
#endif
float3 RtrGrassGain(RtrGrassCell cell,uint bit,bool uniformLight=false){
    uint2 dst=cell.first+uint2(bit%3,bit/3);if(any(dst>=cell.end))return -1;
    RTR_TIME_BEGIN(camera,rtrTimingLane)
    float2 center=(float2(dst)+.5)*cell.step;
    float3 direction=RtrCameraDirection(center);RtrReceiver hit;
    RTR_TIME_END(camera,EdgeSampleCamera)
    bool coverageOnly=false;
#ifdef RTR_ADAPTIVE_VISIBILITY
    coverageOnly=(bit&1)!=0||(uniformLight&&bit!=4);
#endif
    RTR_TIME_BEGIN(trace,rtrTimingLane) bool found=RtrTrace(g.cameraNear.xyz,direction,cell.rayLimit,1,hit,coverageOnly); RTR_TIME_END(trace,EdgeSampleTrace)
    if(!found)return -1;
    RTR_TIME_BEGIN(reject,rtrTimingLane)
    bool minusZ;
    if(!RtrGrassOrientation(hit.geometricNormal,minusZ)||minusZ!=cell.minusZ){RTR_TIME_END(reject,EdgeSampleReject) return -1;}
    float3 relative=direction*hit.distance;
    float offset=dot(RtrGrassNormal(minusZ),relative);
    if(!isfinite(offset)||abs(offset)>65504||abs(offset-cell.offset)>RtrGrassPlaneTolerance
        ||any(RtrGrassBlock(relative)!=cell.block)||(hit.coverageTraits&RtrGrassGainMaterial)==0){RTR_TIME_END(reject,EdgeSampleReject) return -1;}
    RTR_TIME_END(reject,EdgeSampleReject)
#ifdef RTR_ADAPTIVE_VISIBILITY
    // Odd sites only validate display coverage. -2 is a visible receiver, -1
    // is an actual hole. Neither is ever encoded as a lighting measurement.
    if(coverageOnly)return -2;
#endif
    // Center the integral at the visible sample but retain the footprint
    // used to band-limit shadows at the configured lighting resolution.
    RTR_TIME_BEGIN(coverage,rtrTimingLane) RtrPrepareCoverageAt(hit,center,float2(1,1)); RTR_TIME_END(coverage,EdgeSampleCoverage)
#ifdef RTR_APERTURE_FIELD
    rtrAperturePixel=center-.5;
#endif
    RTR_TIME_BEGIN(gainTime,rtrTimingLane) float3 gain=RtrDirectGain(hit); RTR_TIME_END(gainTime,EdgeSampleGain)
    if(!all(isfinite(gain))||any(gain<0)||any(gain>2))return -1;
    return gain;
}
float4 RtrGrassPack(float3 nativeGain[9]){
    uint mask=0;float minLuma=1e10,maxLuma=-1;float3 low=0,high=0;
    [unroll]for(uint bit=0;bit<9;bit++){
        float3 gain=nativeGain[bit];if(gain.x<0)continue;
        mask|=1u<<bit;float luma=dot(gain,float3(.2126,.7152,.0722));
        if(luma<minLuma){minLuma=luma;low=gain;}
        if(luma>maxLuma){maxLuma=luma;high=gain;}
    }
    if(!mask)return 0;
    uint3 lo=uint3(round(low*15.5)),hi=uint3(round(high*15.5));
    low=float3(lo)/15.5;high=float3(hi)/15.5;
    float3 axis=high-low;float denominator=max(dot(axis,axis),1e-10);
    uint codes=0;
    [unroll]for(uint bit=0;bit<9;bit++)if(mask&(1u<<bit)){
        uint level=uint(round(6*saturate(dot(nativeGain[bit]-low,axis)/denominator)));
        float3 quantized=lerp(low,high,level/6.);
        if(all(abs(quantized-nativeGain[bit])<=.045+.03*nativeGain[bit]))codes|=(level+1u)<<(3u*bit);
    }
    if(codes==0)return 0;
    uint3 fields=uint3(codes>>12,lo.x|(lo.y<<5)|(lo.z<<10),hi.x|(hi.y<<5)|(hi.z<<10));
    // Encode 15 payload bits per half without infinities, NaNs or denormals.
    float3 payload=f16tof32(((fields&0x4000u)<<1)+(fields&0x3fffu)+0x400u);
    return float4(-f16tof32(0x6800u+(codes&4095u)),payload);
}
