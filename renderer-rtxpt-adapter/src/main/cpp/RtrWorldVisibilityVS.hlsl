#define RTR_WORLD_VERTEX 1
#include "RtrWorldVisibility.hlsli"
WorldVertex main(uint vertex:SV_VertexID){
    InstanceData inst=t_Instances[instanceRow];
    GeometryData geom=t_Geometry[inst.firstGeometryIndex+localGeometry];
    ByteAddressBuffer ib=t_Buffers[NonUniformResourceIndex(geom.indexBufferIndex)];
    ByteAddressBuffer vb=t_Buffers[NonUniformResourceIndex(geom.vertexBufferIndex)];
    uint index=ib.Load(geom.indexOffset+(3*firstTriangle+vertex)*4);
    float3 p=asfloat(vb.Load3(geom.positionOffset+index*12));
    float3 translation=float3(inst.transform[0].w,inst.transform[1].w,inst.transform[2].w);
    // Subtract the camera before adding small local coordinates. Terrain seams
    // must not depend on the magnitude of the absolute chunk coordinate.
    precise float3 relative=mul((float3x3)inst.transform,p)+(translation-worldOrigin);
    WorldVertex output;
    output.position=mul(clipFromRelative,float4(relative,1));
    uint corner=vertex%3;
    output.bary=float2(corner==1?1.f:0.f,corner==2?1.f:0.f);
    return output;
}
