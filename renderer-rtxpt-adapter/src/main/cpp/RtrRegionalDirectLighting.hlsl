#define RTR_REGIONAL_DIRECT 1
#if RTR_REGIONAL_SURFACE
#define RTR_VISIBLE_SURFACE_INPUT 1
#endif
#if RTR_LIGHT_GROUP_CAPACITY == 1 && RTR_MAX_COMPOSITION == 2
#include "RtrSingleGroupLighting.hlsl"
#else
#include "RtrNativeDirectLighting.hlsl"
#endif
