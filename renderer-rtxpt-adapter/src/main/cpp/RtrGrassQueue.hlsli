// Compact owner pixels in screen space. Seven owners x nine independent rays
// fill a 64-lane workgroup, regardless of the density of their original tiles.
static const uint RtrGrassBatch=7;
static const uint RtrGrassDispatchWidth=1024;
#ifdef RTR_GRASS_QUEUE_CLASSIFY
RWStructuredBuffer<uint> u_GrassOwners : register(u21);
RWByteAddressBuffer u_GrassCount : register(u22);
[numthreads(8,8,1)]
void main(uint2 pixel:SV_DispatchThreadID,uint2 local:SV_GroupThreadID,uint lane:SV_GroupIndex,uint2 group:SV_GroupID)
{
    float4 contour=RtrSunContour(pixel,local,lane,group);
    bool inside=all(pixel<g.grid.xy),darkInterior=all(contour==float4(-1,0,0,0));
    if(darkInterior){
        int2 cell=int2(local)+4;
        [unroll]for(uint i=0;i<4;++i)if(Evidence(cell+offsets[i]).x>0)darkInterior=false;
    }
    float4 primary;
    bool owner=inside&&(all(contour==0)||darkInterior)&&RtrGrassOwner(pixel,primary);
    uint offset=WavePrefixCountBits(owner),count=WaveActiveCountBits(owner),base=0;
    if(WaveIsFirstLane()&&count!=0)u_GrassCount.InterlockedAdd(0,count,base);
    base=WaveReadLaneFirst(base);
    if(owner)u_GrassOwners[base+offset]=pixel.x+pixel.y*g.grid.x;
    if(inside)u_SunPenumbra[pixel]=contour;
}
#else
StructuredBuffer<uint> t_GrassOwners : register(t21);
ByteAddressBuffer t_GrassCount : register(t22);
groupshared float3 queuedGrassSamples[63];
[numthreads(64,1,1)]
void main(uint lane:SV_GroupIndex,uint2 group:SV_GroupID)
{
#ifdef RTR_INTERNAL_GPU_TIMING
    RtrTimingSelect(group,lane);
#endif
    RTR_TIME_BEGIN(total,rtrTimingTile&&lane==0)
    RTR_TIME_BEGIN(samples,rtrTimingTile&&lane==0)
    uint count=t_GrassCount.Load(0),first=(group.x+group.y*RtrGrassDispatchWidth)*RtrGrassBatch;
    uint index=first+lane/9;
    bool active=lane<63&&index<count;
    uint2 pixel=0;
    if(active){
        uint flat=t_GrassOwners[index];pixel=uint2(flat%g.grid.x,flat/g.grid.x);
        RTR_TIME_BEGIN(prepare,rtrTimingLane)
        RtrGrassCell cell=RtrGrassPrepare(pixel,u_Geometry[pixel]);
        RTR_TIME_END(prepare,EdgeGrassPrepare)
        queuedGrassSamples[lane]=RtrGrassGain(cell,lane%9);
    }
    GroupMemoryBarrierWithGroupSync();
    RTR_TIME_END(samples,EdgeSampleWork)
    if(active&&lane%9==0){
        RTR_TIME_BEGIN(pack,rtrTimingLane)
        float3 gains[9];
        [unroll]for(uint bit=0;bit<9;++bit)gains[bit]=queuedGrassSamples[lane+bit];
        float4 packet=RtrGrassPack(gains);
        if(packet.x!=0)u_SunPenumbra[pixel]=packet;
        RTR_TIME_END(pack,EdgePack)
    }
    RTR_TIME_END(total,EdgeTotal)
}
#endif
