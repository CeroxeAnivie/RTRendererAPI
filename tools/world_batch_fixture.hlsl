// Compute-only correctness fixture. It includes shipping reservation, prefix,
// scatter and geometry-proof code, without scene inputs, timestamps or Present.
#define RTR_BATCH_NATIVE
struct Frame { uint4 bounceReady; };
static const Frame world={uint4(0,0,0,1024)};
struct Source { float4 position,cone,extent; };
static const Source t_Sources[1]={(Source)0};
bool RtrRegionLookup(float3 p,out uint start,out uint count){start=count=0;return false;}
#include "RtrWorldBatch.hlsli"
// These declarations are used only by the mesh loader. This fixture sets
// explicit rectangles, so all of those resource bindings are optimized out.
struct InstanceData { float3x4 transform;uint firstGeometryIndex; };
struct GeometryData { uint vertexBufferIndex,indexBufferIndex,indexOffset,triangles; };
StructuredBuffer<InstanceData> t_Instances : register(t0);
StructuredBuffer<GeometryData> t_Geometry : register(t1);
StructuredBuffer<GeometryData> t_GeometryBaselines : register(t2);
ByteAddressBuffer t_Buffers[] : register(t3);
float3 RtrPosition(ByteAddressBuffer vb,GeometryData geom,uint i){return asfloat(vb.Load3(12*i));}
#include "RtrShadowRectangle.hlsli"
RWByteAddressBuffer result : register(u0);
[numthreads(RTR_BATCH_THREADS,1,1)]
void main(uint lane:SV_GroupIndex,uint3 group:SV_GroupID){
    uint test=group.x,base=test*1032u;
    RtrBatchBegin(lane);
    uint offsets[RTR_BATCH_CAPACITY/RTR_BATCH_THREADS];
    [unroll]for(uint k=0;k<RTR_BATCH_CAPACITY/RTR_BATCH_THREADS;k++){
        uint j=k*RTR_BATCH_THREADS+lane;
        offsets[k]=0xffffffffu;
        if((j*37+test*13)%64<test)offsets[k]=RtrReserve((j*11+test)%16);
    }
    RtrBatchPrefix(lane);
    [unroll]for(uint k=0;k<RTR_BATCH_CAPACITY/RTR_BATCH_THREADS;k++)RtrBatchPut(offsets[k],k*RTR_BATCH_THREADS+lane);
    GroupMemoryBarrierWithGroupSync();
    if(lane==0)result.Store(4*base,rtrBatchTotal);
    for(uint i=lane;i<rtrBatchTotal;i+=RTR_BATCH_THREADS)result.Store(4*(base+1+i),rtrTickets[i]);
    RayDesc ray;ray.Origin=float3(0,0,0);ray.Direction=float3(0,0,1);ray.TMin=.01;ray.TMax=2;
    if(WaveIsFirstLane())RtrStoreWall(2,1,float2(-1,-1),float2(1,1));
    bool ok=RtrWorldBeamInside(ray,2,1,float4(-1,-1,1,1))&&RtrWorldWallBlocks(ray);
    ray.Origin.x=WaveIsFirstLane()?1:0;
    ok=ok&&!RtrWorldBeamInside(ray,2,1,float4(-1,-1,1,1));
    bool hit=RtrWorldWallBlocks(ray);
    ok=ok&&(hit==(ray.Origin.x==0));
    ray.Origin.x=0;ray.TMax=1;ok=ok&&!RtrWorldWallBlocks(ray);
    ray.TMax=2;ray.TMin=1;ok=ok&&!RtrWorldWallBlocks(ray);
    ray.TMin=.01;ray.Direction=float3(1,0,0);ok=ok&&!RtrWorldWallBlocks(ray);
    if(!ok){uint previous;result.InterlockedAdd(4*(base+1025),1,previous);}
    if(lane==0)result.Store(4*(base+1026),0x57564231);
}
