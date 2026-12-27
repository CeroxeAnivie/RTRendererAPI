#ifndef RTR_REFINEMENT_GEOMETRY_HLSLI
#define RTR_REFINEMENT_GEOMETRY_HLSLI

// Private R32F scratch, not the public NORMAL_DISTANCE plane. Keep the
// geometric normal independent of the material's mapped shading normal.
// A numeric 24-bit integer round-trips through an R32F UAV exactly.
float RtrPackRefinementGeometry(float3 normal,float relief){
    if(!all(isfinite(normal))||dot(normal,normal)<.5)return -1.;
    float2 o=normal.xy/max(dot(abs(normal),float3(1.,1.,1.)),1e-5);
    if(normal.z<0.)o=(1.-abs(o.yx))*float2(o.x>=0.?1.:-1.,o.y>=0.?1.:-1.);
    uint2 n=uint2(round(saturate(o*.5+.5)*255.));
    uint depth=relief>=0.&&isfinite(relief)?1u+uint(round(saturate(relief)*254.)):0u;
    return float(n.x|(n.y<<8)|(depth<<16));
}
float4 RtrUnpackRefinementGeometry(float packed){
    if(!(packed>=0.&&packed<=16777215.))return float4(0.,0.,0.,-1.);
    uint word=uint(packed),depth=word>>16;
    float2 p=float2(word&255u,(word>>8)&255u)*(2./255.)-1.;
    float3 n=float3(p,1.-abs(p.x)-abs(p.y));
    float fold=saturate(-n.z);
    n.xy+=float2(n.x>=0.?-fold:fold,n.y>=0.?-fold:fold);
    return float4(normalize(n),depth==0u?-1.:float(depth-1u)/254.);
}
#endif
