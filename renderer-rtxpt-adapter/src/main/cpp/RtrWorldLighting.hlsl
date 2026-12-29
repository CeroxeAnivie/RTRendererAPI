#define RTR_NATIVE_LIGHTING_LIBRARY
#define RTR_SHARED_SHADOW_TRAVERSAL
#define RTR_WORLD_RECEIVER
#define RTR_WORK_STATISTICS 0
#if RTR_OPTICAL_SINGLE_CHANNEL_GROUP
#define RTR_LIGHT_GROUP_CAPACITY 1
#define RTR_MAX_COMPOSITION 2
#define RTR_ANALYTIC_LIGHTS 0
#endif
#include "RtrNativeLighting.hlsl"
#include "RtrWorldShadingShared.hlsli"

RWStructuredBuffer<RtrWorldEvidence> u_WorldEvidence : register(u0,space6);

// Two opaque triangles may form one sheet only across a complete shared
// edge. Opposite winding across the edge and parallel face normals exclude
// overlaps and folds. Use actual corners (mesh seams can duplicate indices).
bool RtrWorldJoined(uint3 a,uint3 b){
    if(any(a.xy!=b.xy)||a.z==b.z)return false;
    uint gi=t_Instances[a.x].firstGeometryIndex+a.y;
    RtrGeometryAttributes attrs=t_GeometryBaselines[gi];
    if(a.z>=attrs.triangles||b.z>=attrs.triangles||RtrSurfaceIndex(attrs,a.z)!=RtrSurfaceIndex(attrs,b.z))return false;
    GeometryData geom=t_Geometry[gi];
    ByteAddressBuffer ib=t_Buffers[NonUniformResourceIndex(geom.indexBufferIndex)];
    ByteAddressBuffer vb=t_Buffers[NonUniformResourceIndex(geom.vertexBufferIndex)];
    uint3 ai=ib.Load3(geom.indexOffset+12*a.z),bi=ib.Load3(geom.indexOffset+12*b.z);
    float3 p[3],q[3];
    [unroll]for(uint j=0;j<3;j++){
        p[j]=RtrPosition(vb,geom,ai[j]);q[j]=RtrPosition(vb,geom,bi[j]);
    }
    float3 n=cross(p[1]-p[0],p[2]-p[0]),m=cross(q[1]-q[0],q[2]-q[0]);
    if(!(dot(normalize(n),normalize(m))>.99999))return false;
    bool edge=false;
    [unroll]for(uint i=0;i<3;i++)[unroll]for(uint k=0;k<3;k++)
        edge|=all(p[i]==q[(k+1)%3])&&all(p[(i+1)%3]==q[k]);
    return edge;
}

// Keep the centre and one additional connected component. The membership
// mask is a proof, not a hint: unknown, disconnected and layered pixels go
// through the same full integrator in the display pass.
uint RtrWorldComponents(uint2 lo,uint2 hi,uint2 center,uint3 owner,out uint second,out uint secondOwner,out bool joined){
    uint own=0,other=0;uint3 candidate=RtrWorldNull;joined=false;
    second=secondOwner=0;
    [loop]for(uint y=lo.y;y<=hi.y;y++)[loop]for(uint x=lo.x;x<=hi.x;x++){
        uint2 pixel=uint2(x,y);uint3 id=t_WorldIds[pixel].xyz;
        if(id.x==RtrWorldNull||t_WorldHeads[pixel]!=RtrWorldNull)continue;
        uint bit=RtrWorldBit(pixel-lo);
        if(all(id==owner))own|=bit;
        else{
            if(candidate.x==RtrWorldNull)candidate=id;
            if(all(id==candidate))other|=bit;
        }
    }
    uint root=RtrWorldBit(center-lo);
    uint primary=RtrWorldLinked(own,root);
    if(!other)return primary;
    if(all(candidate.xy==owner.xy)&&RtrWorldJoined(owner,candidate)){
        uint combined=RtrWorldLinked(own|other,root);
        if((combined&other)!=0){joined=true;return combined;}
    }
    // Pick the largest remaining component. A singleton is cheaper to
    // evaluate directly at display resolution and needs no stored packet.
    [loop]while(countbits(other)>1){
        uint component=RtrWorldLinked(other,1u<<firstbitlow(other));other^=component;
        if(countbits(component)>max(1u,countbits(second)))second=component;
    }
    if(second){
        uint best=0xffffffffu;
        [loop]for(uint left=second;left;left&=left-1u){
            uint k=firstbitlow(left);int2 d=int2(lo+RtrWorldOffset(k))-int2(center);
            uint distance=uint(d.x*d.x+d.y*d.y);
            if(distance<best){best=distance;secondOwner=k;}
        }
    }
    return primary;
}

// The footprint belongs to this receiver, not to the caster alpha policy.
// Intersect opposite cell edges with its plane. Reject grazing/horizon
// crossings instead of inventing a world-space tolerance or borrowing a ray.
float3 RtrWorldSpan(float2 center,float2 axis,float3 normal,float plane){
    float3 a=RtrCameraDirection(center-axis),b=RtrCameraDirection(center+axis);
    float u=dot(a,normal),v=dot(b,normal);
    if(!(u*plane>0&&v*plane>0&&min(abs(u),abs(v))>1e-6))return 0;
    return (b*u-a*v)*(plane/(u*v));
}

[numthreads(8,8,1)]
void main(uint2 cell:SV_DispatchThreadID){
    if(any(cell>=g.grid.xy))return;
#ifdef RTR_INTERNAL_GPU_TIMING
    RtrTimingSelect(cell/8,(cell.y%8)*8+cell.x%8);
    RTR_TIME_BEGIN(pair,rtrTimingLane) RTR_TIME_END(pair,WorldClockPair)
#endif
    RTR_TIME_BEGIN(total,rtrTimingLane)
    uint2 pixel=RtrWorldCenter(cell);
    uint address=RtrWorldEvidenceIndex(cell);
#ifdef RTR_WORLD_AUDIT
    AuditStart(cell,g.grid.xy,world.view.z);
    AuditU(10,uint4(pixel,world.view.w,t_WorldHeads[pixel]));
    AuditU(56,uint4(world.view.xy,cell));AuditU(57,t_WorldIds[pixel]);
    if(any(RtrWorldCell(pixel)!=cell))AuditSum(14,1);
#endif
    RtrWorldEvidence packet=(RtrWorldEvidence)0;
    RtrWorldLayer s=RtrWorldOpaqueLayer(pixel);
#ifdef RTR_WORLD_AUDIT
    // Count distinct visible opaque owners. This is NOT a count of connected
    // surfaces. Layer heads, gaps and ownership changes are reported separately.
    uint2 begin=RtrWorldCellBegin(cell),end=RtrWorldCellBegin(cell+1u);
    uint area=(end.x-begin.x)*(end.y-begin.y);
    if(area<=16){
        uint uniqueCount=0,holes=0,layers=0,changes=0;
        [loop]for(uint i=0;i<area;i++){
            uint2 q=begin+uint2(i%(end.x-begin.x),i/(end.x-begin.x));
            uint3 id=t_WorldIds[q].xyz;layers+=uint(t_WorldHeads[q]!=RtrWorldNull);
            if(id.x==RtrWorldNull){++holes;continue;}
            bool first=true;
            [loop]for(uint j=0;j<i;j++){
                uint2 v=begin+uint2(j%(end.x-begin.x),j/(end.x-begin.x));
                if(all(t_WorldIds[v].xyz==id)){first=false;break;}
            }
            uniqueCount+=uint(first);changes+=uint(all(id.xy==s.ids.xy)&&id.z!=s.ids.z);
        }
        AuditOne(368+min(16u,uniqueCount));AuditSum(385,holes);AuditSum(386,layers);AuditSum(387,changes);
    }else AuditSum(388,1);
    if(s.ids.x==RtrWorldNull)AuditSum(15,1);else if(t_WorldHeads[pixel]!=RtrWorldNull)AuditSum(16,1);else AuditSum(17,1);
#endif
    uint2 lo=RtrWorldCellBegin(cell),hi=RtrWorldCellBegin(cell+1u)-1u;
    uint secondaryMask=0,secondaryLane=0,primaryMask=0;
    bool joined=false;
    RtrWorldEvidence primaryPacket=(RtrWorldEvidence)0;
    [loop]for(uint bank=0;bank<2;++bank){
    if(bank!=0){
        if(secondaryMask==0)break;
        pixel=lo+RtrWorldOffset(secondaryLane);s=RtrWorldOpaqueLayer(pixel);
        packet=(RtrWorldEvidence)0;
    }
    // A single opaque centre is always eligible for its exact output pixel;
    // only a proven continuous cell obtains a shared footprint integral.
    if(s.ids.x!=RtrWorldNull&&t_WorldHeads[pixel]==RtrWorldNull){
        RTR_TIME_BEGIN(scan,rtrTimingLane)
        const bool exact=all(lo==hi);
        bool same=bank==0&&all(hi-lo<16u);
#ifdef RTR_WORLD_AUDIT
        AuditU(28,uint4(lo,hi));if(!same)AuditSum(18,1);if(exact)AuditSum(19,1);
#endif
        if(!exact&&bank==0&&RtrWorldSecondBank()){
            primaryMask=RtrWorldComponents(lo,hi,pixel,s.ids.xyz,secondaryMask,secondaryLane,joined);
            same=!joined&&countbits(primaryMask)==(hi.x-lo.x+1)*(hi.y-lo.y+1);
#ifdef RTR_WORLD_AUDIT
            AuditSum(450,1);AuditSum(451,uint(joined));AuditSum(452,uint(secondaryMask!=0));
#endif
        }else [loop]for(uint y=lo.y;y<=hi.y&&same;++y)
            [loop]for(uint x=lo.x;x<=hi.x;++x){
                uint2 tap=uint2(x,y);
#ifdef RTR_WORLD_AUDIT
                uint3 other=t_WorldIds[tap].xyz;
                AuditSum(20,1);
                if(any(other!=s.ids.xyz)||t_WorldHeads[tap]!=RtrWorldNull){
                    AuditU(29,uint4(tap,t_WorldHeads[tap],address));AuditU(30,t_WorldIds[tap]);
                    if(other.x!=s.ids.x)AuditSum(21,1);else if(other.y!=s.ids.y)AuditSum(22,1);
                    else if(other.z!=s.ids.z)AuditSum(23,1);else AuditSum(24,1);
                }
#endif
                if(any(t_WorldIds[tap].xyz!=s.ids.xyz)||t_WorldHeads[tap]!=RtrWorldNull){same=false;break;}
            }
        RTR_TIME_END(scan,WorldCellScan)
#ifdef RTR_WORLD_AUDIT
        if(same)AuditSum(25,1);
#endif
        float3 direction=RtrCameraDirection(RtrWorldLightingPosition(pixel));
        RtrReceiver r;
#ifdef RTR_INTERNAL_GPU_TIMING
        RTR_TIME_BEGIN(loadWorld,rtrTimingLane)
        bool loaded=RtrWorldLoad(s,direction,r);
        RTR_TIME_END(loadWorld,WorldLoad)
        if(loaded){
#else
        if(RtrWorldLoad(s,direction,r)){
#endif
            uint component=bank==0?primaryMask:secondaryMask;
            bool subset=!same&&countbits(component)>1;
            bool share=!exact&&(same||subset)&&RtrWorldCanShare(r);
            if(bank!=0&&!share)break;
#ifdef RTR_WORLD_AUDIT
            // Test even short-circuited predicates independently; never write
            // the diagnostic classification into the real packet.
            uint geomIndex=t_Instances[r.instance].firstGeometryIndex+r.geometry;
            RtrGeometryAttributes attrs=t_GeometryBaselines[geomIndex];
            MaterialConstants mat=RtrMaterial(t_Geometry[geomIndex],r.primitive,attrs);
            uint reject=uint(exact)|(uint(!same&&!subset)<<1)|(uint(r.opacity!=1)<<2)|(uint(r.transmission!=0)<<3)|
                (uint(r.reliefTexture>=0)<<4)|(uint(r.porosity>=0)<<5)|(uint((r.coverageTraits&RtrPointEdgeReceiver)==0)<<6)|
                (uint(dot(r.normal,r.geometricNormal)<.99999)<<7)|(uint((mat.flags&MaterialFlags_UseNormalTexture)!=0)<<8)|
                (uint((mat.flags&MaterialFlags_UseMetalRoughOrSpecularTexture)!=0)<<9)|
                (uint((mat.flags&MaterialFlags_UseTransmissionTexture)!=0)<<10)|(uint((mat.flags&MaterialFlags_UseOpacityTexture)!=0)<<11);
            AuditSum(26,1);AuditSum(27,uint(share));AuditSum(28,uint((reject==0)!=share));
            if(reject!=0)AuditOne(32+firstbitlow(reject));
            [unroll]for(uint b=0;b<12;b++)AuditSum(48+b,(reject>>b)&1u);
            AuditU(31,uint4(reject,share,mat.flags,geomIndex));AuditWave(160,share);
#endif
            float3 spanX=0,spanY=0;
            float radius=0;
            if(share){
                float plane=dot(r.position-g.cameraNear.xyz,r.geometricNormal);
                float2 center=RtrWorldLightingPosition(pixel);
                spanX=RtrWorldSpan(center,float2(.5,0),r.geometricNormal,plane);
                spanY=RtrWorldSpan(center,float2(0,.5),r.geometricNormal,plane);
                float2 span=float2(length(spanX),length(spanY));
                radius=span.x+span.y;
                share=all(span>0)&&isfinite(radius);
            }
#ifdef RTR_WORLD_TRIAL
            if(WorldTrial()!=8&&WorldTrial()!=9)
#endif
            packet=RtrWorldEvaluate(r,pixel,!share||subset);
            packet.ownerFlags.w|=RtrWorldOpaque;
            if(share){
                packet.ownerFlags.w|=RtrWorldSupport;
                if(subset){
                    uint representative=bank==0?firstbitlow(RtrWorldBit(pixel-lo)):secondaryLane;
                    packet.ownerFlags.w|=RtrWorldSubset|(representative<<8)|(component<<16);
                    if(joined&&bank==0)packet.ownerFlags.w|=RtrWorldJoinedEdge;
#ifdef RTR_WORLD_AUDIT
                    AuditSum(453+bank,1);
#endif
                }
                packet.support=float4(r.normal,radius);
#ifdef RTR_WORLD_AUDIT
                AuditF(20,float4(spanX,rtrCoverageFiltering));AuditF(21,float4(spanY,0));AuditSum(224,1);
#endif
                packet.indirect.w=r.baseline.x;
                packet.specular.w=r.baseline.y;
            }
        }
    }
    if(bank==0)primaryPacket=packet;
    else if((packet.ownerFlags.w&RtrWorldSupport)!=0){
        u_WorldEvidence[address+g.grid.x*g.grid.y]=packet;
        primaryPacket.ownerFlags.w|=RtrWorldExtra;
    }
    }
    packet=primaryPacket;
    u_WorldEvidence[address]=packet;
#ifdef RTR_WORLD_AUDIT
    AuditU(32,packet.ownerFlags);AuditF(33,packet.direct);AuditF(34,packet.indirect);AuditF(35,packet.specular);AuditF(36,packet.support);
    AuditFinish(packet.direct,packet.support.w);
#endif
    RTR_TIME_END(total,WorldTotal)
}
