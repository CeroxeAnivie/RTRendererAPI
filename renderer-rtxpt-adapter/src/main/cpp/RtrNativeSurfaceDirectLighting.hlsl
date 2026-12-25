// Only primary search changes; inherit the corresponding production executor.
#define RTR_VISIBLE_SURFACE_INPUT 1
#if RTR_LIGHT_GROUP_CAPACITY == 1 && RTR_MAX_COMPOSITION == 2 && !RTR_WORK_STATISTICS
#include "RtrSingleGroupLighting.hlsl"
#else
#include "RtrNativeDirectLighting.hlsl"
#endif
