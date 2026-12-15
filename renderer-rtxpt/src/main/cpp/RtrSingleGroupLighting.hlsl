// Single visible light-group direct-only entry point. The host supplies the
// analytic-light and composition macros for the requested production variant.
#ifndef RTR_LIGHT_GROUP_CAPACITY
#define RTR_LIGHT_GROUP_CAPACITY 1
#endif
#define RTR_EXACT_SOLID_SHADOW 1
#define RTR_SHARED_SHADOW_TRAVERSAL 1
#define RTR_ADAPTIVE_VISIBILITY 1
#if RTR_LIGHT_GROUP_CAPACITY == 1 && RTR_MAX_COMPOSITION == 2 && !RTR_WORK_STATISTICS
#define RTR_ORDERED_CHANNEL_LIGHTS 1
#define RTR_SHADOW_RECTANGLE 1
#endif
#include "RtrNativeDirectLighting.hlsl"
