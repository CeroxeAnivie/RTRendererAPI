// Direct light without scene or sparse emitters retains directional shadows
// and all receiver outputs without compiling the local source traversal.
#define RTR_NO_LOCAL_LIGHTS
#define RTR_WORK_STATISTICS 0
#include "RtrNativeDirectLighting.hlsl"
