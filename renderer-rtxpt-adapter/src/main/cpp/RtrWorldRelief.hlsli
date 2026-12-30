// Display-only relief. The visibility owner, primary hit position and alpha
// remain those of the actual triangle. Each material has an isolated tile.
float4 RtrWorldHeightTap(RtrReceiver r,float2 uv){
    return RtrSampleTexture(r.reliefTexture,uv,r.labRepeat?0u:3u);
}
float RtrWorldHeight(RtrReceiver r,float2 uv){return 1-RtrWorldHeightTap(r,uv).a;}

float RtrSurfaceFootprint(float3 tx,float3 ty,float3 n,float3 ray,float distance,float2 size){
    float3 u=cross(ty,n),v=cross(n,tx);
    float area=dot(tx,u);
    if(abs(area)<1e-10)return 1e10;
    u/=area;v/=area;
    // Screen derivatives of the ray/triangle intersection, independent of
    // the lighting lattice. No neighbouring primitive supplies derivatives.
    float footprint=0;
    [unroll]for(uint k=0;k<2;k++){
        float3 axis=mul((float3x3)g.cameraToWorld,k==0?float3(1,0,0):float3(0,1,0));
        float3 delta=axis-ray*(dot(axis,n)/min(-1e-6,dot(ray,n)));
        float z=abs(dot(ray,mul((float3x3)g.cameraToWorld,float3(0,0,1))))*distance;
        delta*=2*z*abs(g.inverseClip[k][k])/max(1u,g.opticalViewport[k]);
        footprint=max(footprint,length(float2(dot(delta,u),dot(delta,v))*size));
    }
    return footprint;
}
void RtrWorldRelief(inout RtrReceiver r,float3 a,float3 b,float2 da,float2 db,float3 ray,out float detail){
    detail=0;
    float det=da.x*db.y-da.y*db.x;
    if(abs(det)<1e-15||any(r.uv<0)||any(r.uv>1))return;
    float3 tx=(a*db.y-b*da.y)/det,ty=(b*da.x-a*db.x)/det;
    float3 n=r.geometricNormal,u=cross(ty,n),v=cross(n,tx);
    float area=dot(tx,u);
    if(abs(area)<1e-10)return;
    u/=area;v/=area;
    uint w,h;t_Textures[NonUniformResourceIndex(r.reliefTexture)].GetDimensions(w,h);
    float2 size=float2(w,h);
    float footprint=RtrSurfaceFootprint(tx,ty,n,ray,r.distance,size);
    detail=1-smoothstep(3.,12.,footprint);
    r.labFade=(1-smoothstep(12.,24.,r.distance))*(1-smoothstep(1.5,5.,footprint));
    if(r.labFade<=0)return;
    float start=RtrWorldHeight(r,r.uv);
    if(start<=0)return;
    float slab=.20*min(1.,min(length(tx),length(ty)))*r.labFade;
    r.reliefU=u*slab;r.reliefV=v*slab;
    float2 travel=float2(dot(ray,r.reliefU),dot(ray,r.reliefV))/max(.13,-dot(n,ray));
    float span=max(abs(travel.x)*w,abs(travel.y)*h);
    float depth=start;
    if(span>=.125){
        float limit=1;
        if(!r.labRepeat){
            float2 edge=lerp(.5/size,1-.5/size,step(0.,travel));
            float2 reach=abs(edge-r.uv)/max(abs(travel),1e-8);
            limit=min(1.,min(abs(travel.x)<1e-8?1.:reach.x,abs(travel.y)<1e-8?1.:reach.y));
        }
        float count=clamp(ceil(1.35*span),5.,64.);
        float lo=0,hi=0,above=start,below=0;
        [loop]for(uint i=1;i<=64;i++){
            hi=min(limit,i/count);below=RtrWorldHeight(r,r.uv+travel*hi)-hi;
            if(below<=0||hi>=limit)break;
            lo=hi;above=below;
        }
        depth=limit;
        if(below<=0){
            [unroll]for(uint j=0;j<4;j++){
                float mid=(lo+hi)*.5,gap=RtrWorldHeight(r,r.uv+travel*mid)-mid;
                if(gap>0){lo=mid;above=gap;}else{hi=mid;below=gap;}
            }
            depth=lerp(lo,hi,above/max(above-below,1e-7));
        }
    }
    r.reliefDepth=depth;
    float2 hit=r.uv+travel*depth;
    r.uv=r.labRepeat?frac(hit):clamp(hit,.5/size,1-.5/size);
    if(depth>.008){
        float2 radius=max(.015625,1./size);
        float rim=RtrWorldHeight(r,r.uv+float2(radius.x,0))+RtrWorldHeight(r,r.uv-float2(radius.x,0))+
                  RtrWorldHeight(r,r.uv+float2(0,radius.y))+RtrWorldHeight(r,r.uv-float2(0,radius.y));
        r.labCavity=r.labFade*clamp((depth-.25*rim)*4.,0.,.48);
    }
}
