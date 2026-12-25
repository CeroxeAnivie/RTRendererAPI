// Homogeneous dynamic layers require only one independent winner set.
// DXC 1.10 crashes optimizing the specialized analytic four-group kernel. The
// uniform source header carries exactly the same predicate as PSO selection;
// use the general kernel's test here, without changing winners or ray budgets.
#if !(RTR_ANALYTIC_LIGHTS && RTR_LIGHT_GROUP_CAPACITY == 4)
#define RTR_ALL_DYNAMIC 1
#endif
#include "RtrNativeLighting.hlsl"
