#ifndef RTR_WORLD_PARAMETERS
#define RTR_WORLD_PARAMETERS
struct RtrWorldParameters {
    float4 fogColor;uint4 view;column_major float4x4 viewProjection;float4 origin;float4 irradianceOrigin;
    float4 daylight,zenith,weather,minerals,liquid;
    uint4 columns[25*33];
    uint4 bounceReady;
};
ConstantBuffer<RtrWorldParameters> world : register(b0,space5);
bool RtrCompactWorld(){return (world.bounceReady.w&2u)!=0;}
bool RtrHasNearField(){return (world.bounceReady.w&1u)!=0;}
#endif
