#pragma pack_matrix(row_major)
#ifdef RTR_WORLD_VERTEX
#include <donut/shaders/bindless.h>
StructuredBuffer<InstanceData> t_Instances : register(t1);
StructuredBuffer<GeometryData> t_Geometry : register(t2);
ByteAddressBuffer t_Buffers[] : register(t0,space1);
#else
#define RTR_NATIVE_LIGHTING_LIBRARY 1
#define RTR_DIRECT_ONLY 1
#include "RtrNativeLighting.hlsl"
#include "RtrWorldCoverage.hlsli"
#endif

cbuffer WorldCamera : register(b1){
    column_major float4x4 clipFromRelative;
    float3 worldOrigin;uint layerCapacity;
};
cbuffer WorldDraw : register(b2){uint instanceRow,localGeometry,drawFlags,firstTriangle;};
struct WorldVertex {
    float4 position : SV_Position;
    // Interpolation of one-hot corner weights is perspective correct, including
    // after clipping. This also works on hardware without SV_Barycentrics.
    float2 bary : TEXCOORD0;
};
#ifndef RTR_WORLD_VERTEX
struct WorldHit { uint4 ids:SV_Target0;float2 bary:SV_Target1; };
#endif
