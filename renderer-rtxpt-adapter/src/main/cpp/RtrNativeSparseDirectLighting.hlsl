#define RTR_SPARSE_VISIBILITY 1
// Reuse changes which visibility rays are needed; keep the same channel
// executor traversal, ordering, coverage and output as the normal path.
#if RTR_LIGHT_GROUP_CAPACITY == 1 && RTR_MAX_COMPOSITION == 2 && !RTR_WORK_STATISTICS
#include "RtrSingleGroupLighting.hlsl"
#else
#include "RtrNativeDirectLighting.hlsl"
#endif
