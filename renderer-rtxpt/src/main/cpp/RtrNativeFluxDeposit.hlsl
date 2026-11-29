#include "RtrNativeDirectionalFlux.hlsl"

[numthreads(8,8,1)]
void main(uint3 group:SV_GroupID,uint3 lane:SV_GroupThreadID)
{
    [branch]if(f.finite.x!=0)RtrDepositTriangleFlux(group.xy*8+lane.xy);
    else RtrDepositDirectionalFlux(group.x,lane.xy);
}
