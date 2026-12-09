// Test-only exhaustive producer. The consumer and the color payload are real;
// the scan deliberately has no scheduling heuristic so a miss is attributable.
#include "RtrDisplayFootprint.hlsli"
float4 RtrTestDisplayFootprint(uint2 p,float4 fallback){
    uint2 display=uint2(PROBE_DISPLAY_WIDTH,PROBE_DISPLAY_HEIGHT);
    if(any((display+2)/3!=g.grid.xy)||(g.grid.z&256)==0)return fallback;
    float4 e=t_SunEvidence.Load(int3(p,0));if(e.x<=0)return fallback;
    float3 normal=RtrEdgeNormalDecode(e.yz);
    float4 source=RtrSunIsPrimary()?g.sun:g.moon;
    if(source.w<=0||dot(normal,source.xyz)<=0)return fallback;
    // Broad physical penumbrae belong to their existing finite-source integral.
    if(fallback.y>0||(fallback.y< -1.75&&fallback.y> -8))return fallback;
    float plane=e.x*dot(normal,RtrCameraDirection(float2(p)+.5));
    uint2 first=(2*p*display+g.grid.xy-1)/(2*g.grid.xy);
    uint2 end=(2*(p+1)*display+g.grid.xy-1)/(2*g.grid.xy);
    bool material=false,opaque=false,cutout=false;
    [loop]for(uint j=0;j<10;j++){
        uint2 dst=first+uint2(j%3,j/3);if(j!=9&&any(dst>=end))continue;
        float2 sample=j==9?float2(p)+.5:(float2(dst)+.5)*g.grid.xy/display;
        float3 eye=RtrCameraDirection(sample);float d=dot(eye,normal);if(abs(d)<1e-6||plane/d<=0)return fallback;
        RayDesc ray;ray.Origin=g.cameraNear.xyz+eye*(plane/d)+normal*g.gi.z;ray.Direction=source.xyz;ray.TMin=g.gi.z;ray.TMax=1e20;
        uint4 v=InspectRay(ray);material|=v.x!=0;cutout|=v.y!=0;opaque|=v.z!=0;
    }
    if(!material||(opaque&&!cutout))return fallback;
    RtrDisplayFootprint fp=(RtrDisplayFootprint)0;fp.center=u_Direct[p].rgb;
    [loop]for(uint j=0;j<9;j++){
        uint2 dst=first+uint2(j%3,j/3);if(any(dst>=end))continue;
        float3 eye=RtrCameraDirection((float2(dst)+.5)*g.grid.xy/display);RtrReceiver r;
        if(!RtrTrace(g.cameraNear.xyz,eye,1e20,1,r)||dot(r.geometricNormal,normal)<.9999
            ||abs(dot(r.position-g.cameraNear.xyz,normal)-plane)>max(5e-5,e.x*2e-6))return fallback;
        float2 step=float2(g.grid.xy)/float2(display);
        RtrPrepareCoverageAt(r,(float2(dst)+.5)*step,step);
        float3 gain=RtrDirectGain(r);if(!RtrFootprintAppend(fp,j,gain))return fallback;
    }
    return RtrEncodeFootprint(fp);
}
