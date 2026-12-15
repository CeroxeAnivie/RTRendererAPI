// A single per-invocation witness, not history. Only double-sided, fully
// opaque geometry is eligible. A rejected test always returns to the TLAS.
static uint rtrWallAxis=3;
static float rtrWallPlane;
static float2 rtrWallMin,rtrWallMax;

void RtrStoreWall(uint axis,float plane,float2 lo,float2 hi){
#ifdef RTR_SECONDARY_GRASS_GAIN
    // The union must itself be a filled rectangle. Never bridge a slit or
    // fill the missing corner of an L, even for nearly coincident planes.
    if(axis==rtrWallAxis&&plane==rtrWallPlane){
        bool2 same=(lo==rtrWallMin)&(hi==rtrWallMax);
        if(any(same)&&all(lo<=rtrWallMax)&&all(hi>=rtrWallMin)){
            lo=min(lo,rtrWallMin);hi=max(hi,rtrWallMax);
        }
    }
#endif
    rtrWallAxis=axis;rtrWallPlane=plane;rtrWallMin=lo;rtrWallMax=hi;
}

#ifdef RTR_SECONDARY_GRASS_GAIN
// Enclose all four correlated sub-rays. At the wall the intersection is a
// convex combination of a footprint point and the same light centre. Bound
// the two extreme interpolation factors instead of testing each corner.
bool RtrWallHidesSource(RayDesc ray,float3 delta,float distance){
    if(rtrWallAxis>=3||!rtrGrassMaskReceiver)return false;
    uint axis=rtrWallAxis,u=(axis+1)%3,v=(axis+2)%3;
    float3 extent=rtrCoverageFiltering?.25*(abs(rtrReceiverDx)+abs(rtrReceiverDy)):0;
    float nearGap=(rtrWallPlane-ray.Origin[axis])*(delta[axis]<0?-1.:1.);
    float farGap=abs(delta[axis])-nearGap;
    float guard=8e-6*max(1.,max(max(abs(rtrWallPlane),abs(ray.Origin[axis])),distance));
    // Offset rays keep the centre's endpoint shortening, not a new box entry.
    if(!(nearGap-extent[axis]>ray.TMin+guard&&farGap>max(0.,distance-ray.TMax)+guard))return false;
    float2 span=nearGap+float2(-extent[axis],extent[axis]);
    float2 t=(span+float2(-guard,guard))/(span+farGap);
    float2 o=float2(ray.Origin[u],ray.Origin[v]),d=float2(delta[u],delta[v]);
    float2 margin=guard+8e-6*max(abs(o),abs(d));
    float2 radius=(1-t.x)*float2(extent[u],extent[v])+margin;
    float2 x=o+t.x*d,y=o+t.y*d;
    return all(min(x,y)>rtrWallMin+radius)&&all(max(x,y)<rtrWallMax-radius);
}
#endif

void RtrRememberWall(uint instanceIndex,uint geometryIndex,uint primitive){
    InstanceData inst=t_Instances[instanceIndex];
    if(any(inst.transform[0].xyz!=float3(1,0,0))||any(inst.transform[1].xyz!=float3(0,1,0))||
        any(inst.transform[2].xyz!=float3(0,0,1)))return;
    uint index=inst.firstGeometryIndex+geometryIndex;
    if((primitive^1u)>=t_GeometryBaselines[index].triangles)return;
    GeometryData geom=t_Geometry[index];
    ByteAddressBuffer ib=t_Buffers[NonUniformResourceIndex(geom.indexBufferIndex)];
    ByteAddressBuffer vb=t_Buffers[NonUniformResourceIndex(geom.vertexBufferIndex)];
    uint address=geom.indexOffset+(primitive&~1u)*12;
    uint3 a=ib.Load3(address),b=ib.Load3(address+12);
    // Require the indexed diagonal, not merely adjacent triangle numbers.
    if(a.z==b.x&&a.x==b.z)b=b.zxy;
    if(a.x!=b.x||a.z!=b.y)return;
    float3 p=RtrPosition(vb,geom,a.x),q=RtrPosition(vb,geom,a.y);
    float3 r=RtrPosition(vb,geom,a.z),s=RtrPosition(vb,geom,b.z);
    bool3 first=p!=q,second=p!=s;
    if(dot(float3(first),1.)!=1||dot(float3(second),1.)!=1||any(first&second)||any(r!=select(first,q,s)))return;
    uint axis=p.x==r.x?0:p.y==r.y?1:2,u=(axis+1)%3,v=(axis+2)%3;
    float3 translation=float3(inst.transform[0].w,inst.transform[1].w,inst.transform[2].w);
    p+=translation;r+=translation;
    RtrStoreWall(axis,p[axis],float2(min(p[u],r[u]),min(p[v],r[v])),
        float2(max(p[u],r[u]),max(p[v],r[v])));
}

bool RtrWallBlocks(RayDesc ray){
    if(rtrWallAxis>=3)return false;
    uint axis=rtrWallAxis,u=(axis+1)%3,v=(axis+2)%3;
    float along=ray.Direction[axis];if(abs(along)<1e-5)return false;
    float t=(rtrWallPlane-ray.Origin[axis])/along;
    float epsilon=2e-6*max(1.,max(abs(ray.Origin[axis]),abs(rtrWallPlane)))/abs(along);
    if(!(t>ray.TMin+epsilon&&t<ray.TMax-epsilon))return false;
    float2 origin=float2(ray.Origin[u],ray.Origin[v]);
    float2 slope=float2(ray.Direction[u],ray.Direction[v]);
    float2 at=origin+t*slope;
    float2 inset=abs(slope)*epsilon+2e-6*max(max(abs(origin),abs(slope*t)),max(1.,abs(at)));
    return all(at>rtrWallMin+inset)&&all(at<rtrWallMax-inset);
}
