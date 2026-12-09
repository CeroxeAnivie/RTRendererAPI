// Coverage in the receiving pixel, not in an axis-aligned box around the UVs.
// A point-filtered texel boundary is one half-plane after projection. At a
// texel corner the two half-planes are correlated (especially at grazing angles).
float RtrMaskHalf(float2 slope,float center){
    float2 s=abs(slope);float large=max(s.x,s.y),small=min(s.x,s.y);
    if(large<1e-12)return step(0,center);
    float t=.5*(large+small)-abs(center);
    float tail=t<=0?0:t<small?.5*t*t/(small*large):(t-.5*small)/large;
    return center>=0?1-tail:tail;
}
float RtrMaskJoint(float2 u,float a,float2 v,float b,float fu,float fv){
    if(fu<=0||fv<=0)return 0;if(fu>=1)return fv;if(fv>=1)return fu;
    const float2 square[4]={float2(-.5,-.5),float2(.5,-.5),float2(.5,.5),float2(-.5,.5)};
    float2 polygon[6];uint count=0;float2 prev=square[3];float d=dot(prev,u)+a;
    [unroll]for(uint i=0;i<4;i++){
        float2 p=square[i];float e=dot(p,u)+a;
        if((d>=0)!=(e>=0))polygon[count++]=lerp(prev,p,d/(d-e));
        if(e>=0)polygon[count++]=p;
        prev=p;d=e;
    }
    if(count<3)return 0;
    // With the area origin on the second cut, its closing segment has zero area.
    float2 origin=-b*v/max(dot(v,v),1e-30);prev=polygon[count-1];d=dot(prev,v)+b;float area=0;
    [loop]for(uint j=0;j<count;j++){
        float2 p=polygon[j];float e=dot(p,v)+b;
        float fraction=(d>=0)==(e>=0)?float(d>=0):max(d,e)/abs(d-e);
        float2 x=prev-origin,y=p-origin;area+=fraction*(x.x*y.y-x.y*y.x);prev=p;d=e;
    }
    return clamp(.5*area,max(0.,fu+fv-1.),min(fu,fv));
}
// The caller proves that the full footprint lies on this affine UV face and
// covers at most two texels in either direction. Addressing remains the host policy.
float RtrMaskResolvedCoverage(int id,uint policy,float2 size,float2 uv,float2 dx,float2 dy,int2 lo,int2 hi,float cutoff){
    float4 mask;
    float2 inverse=rcp(size);
    mask.x=RtrSampleTexture(id,(float2(lo)+.5)*inverse,policy).a;
    mask.y=hi.x==lo.x?mask.x:RtrSampleTexture(id,(float2(hi.x,lo.y)+.5)*inverse,policy).a;
    mask.z=hi.y==lo.y?mask.x:RtrSampleTexture(id,(float2(lo.x,hi.y)+.5)*inverse,policy).a;
    mask.w=hi.x==lo.x?mask.z:hi.y==lo.y?mask.y:RtrSampleTexture(id,(float2(hi)+.5)*inverse,policy).a;
    mask=step(cutoff.xxxx,mask);if(all(mask==mask.x))return mask.x;
    float2 center=uv*size-float2(lo+1),u=float2(dx.x,dy.x),v=float2(dx.y,dy.y);
    float fu=RtrMaskHalf(u,center.x),fv=RtrMaskHalf(v,center.y);
    float mixed=mask.w+mask.x-mask.y-mask.z;
    return saturate(mask.x+(mask.y-mask.x)*fu+(mask.z-mask.x)*fv+(mixed!=0?mixed*RtrMaskJoint(u,center.x,v,center.y,fu,fv):0));
}
