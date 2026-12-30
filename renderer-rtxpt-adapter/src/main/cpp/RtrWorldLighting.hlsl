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

RWStructuredBuffer<uint4> u_WorldEvidence : register(u0,space6);
Texture2D<float4> t_ResolvedFlux : register(t1,space6);
void RtrStorePacket(uint index,RtrWorldEvidence e){
    RTR_TIME_BEGIN(writePacket,rtrTimingLane)
    uint at=RtrPacketStart(index);
    u_WorldEvidence[at]=e.ownerFlags;
    u_WorldEvidence[at+1]=asuint(e.support);
#ifdef RTR_PAGE_PIPELINE
    // Specular is nonnegative. Transport a per-channel diffuse basis only
    // when *all* specular channels are zero. Keep the payload as uint bits.
    uint4 encoded=asuint(e.specular);encoded.x&=0x7fffffffu;
    if(all(e.specular.rgb==0)&&(e.responsePair.x&0x80000000u))encoded.xyz=e.responsePair;
    u_WorldEvidence[at+2]=encoded;
#else
    u_WorldEvidence[at+2]=asuint(e.specular);
#endif
    uint basis=0;
#ifdef RTR_GRID_BATCH
    basis=e.basis;
#endif
    if(RtrCompactWorld())u_WorldEvidence[at+3]=uint4(RtrPackResponse(e.direct.rgb),asuint(e.direct.w),asuint(e.indirect.w),basis);
    else{
        u_WorldEvidence[at+3]=asuint(e.direct);
        u_WorldEvidence[at+4]=asuint(e.indirect);
    }
    RTR_TIME_END(writePacket,WorldWritePacket)
#ifdef RTR_WORLD_AUDIT
    FocusUniform(40,1);FocusUniform(41,RtrCompactWorld()?64:80);
    FocusAdd(42+uint((e.ownerFlags.w&RtrWorldCurrent)!=0)+uint((e.ownerFlags.w&(RtrWorldSupport|RtrWorldBaseOnly))!=0),1);
#endif
}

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

// Store equal-owner edges at their left/top endpoints, never across rows.
// Four-connected growth distinguishes two islands even for the same ID.
uint RtrUncoveredComponent(uint remaining,uint right,uint down){
    uint best=0,budget=1;
    [loop]while(countbits(remaining)>budget){
#ifdef RTR_WORLD_AUDIT
        ++ledgerIslands;
#endif
        uint component=remaining&(~remaining+1u);
        [loop]for(uint j=0;j<15;++j){
#ifdef RTR_WORLD_AUDIT
            ++ledgerSteps;
#endif
            uint adjacent=((component&right)<<1)|((component>>1)&right)|
                          ((component&down)<<4)|((component>>4)&down);
            uint expanded=component|(adjacent&remaining);
            if(expanded==component)break;
            component=expanded;
        }
        uint area=countbits(component);
        if(area>budget){best=component;budget=area;}
        remaining^=component;
    }
    return best;
}

// Keep the centre and at most one additional connected component. No new
// attachment. A bed under a layer may use its own disjoint secondary
// component, never a foreground sample, an overflow list or an exposed sheet.
#ifdef RTR_PAGE_PIPELINE
static uint rtrSpareMask=0;
#endif
uint RtrWorldComponents(uint2 lo,uint2 hi,uint2 center,uint3 owner,out uint second,out uint secondOwner,out bool joined){
    uint own=0,other=0;uint3 candidate=RtrWorldNull;joined=false;
    uint valid=0,right=0,down=0,beds=0;
    uint3 previous=RtrWorldNull;
    second=secondOwner=0;
    [loop]for(uint y=lo.y;y<=hi.y;y++)[loop]for(uint x=lo.x;x<=hi.x;x++){
        uint2 pixel=uint2(x,y);uint3 id=t_WorldIds[pixel].xyz;
        uint head=t_WorldHeads[pixel];
#ifdef RTR_WORLD_AUDIT
        ++ledgerVisits;
#endif
        if(id.x==RtrWorldNull||head==RtrWorldOverflow)continue;
        bool bed=head!=RtrWorldNull;
        uint bit=RtrWorldBit(pixel-lo);
        if(bed)beds|=bit;
        uint peers=valid&(bed?beds:~beds);
        if(x>lo.x&&(peers&(bit>>1))&&all(id==previous))right|=bit>>1;
        previous=id;
        if(y>lo.y&&(peers&(bit>>4))){
            // Both endpoints on the primary triangle are already identified.
            bool above=(own&(bit>>4))!=0;
#ifdef RTR_WORLD_AUDIT
            ledgerAbove+=uint(!above);
#endif
            if(above?all(id==owner):all(id==t_WorldIds[uint2(x,y-1)].xyz))down|=bit>>4;
        }
        valid|=bit;
        if(bed)continue;
        if(all(id==owner))own|=bit;
        else if(all(id.xy==owner.xy)){
            if(candidate.x==RtrWorldNull)candidate=id;
            if(all(id==candidate))other|=bit;
        }
    }
    uint root=RtrWorldBit(center-lo);
    uint primary=RtrWorldLinked(own,root);
    if(other&&RtrWorldJoined(owner,candidate)){
        uint combined=RtrWorldLinked(own|other,root);
        if((combined&other)!=0){joined=true;primary=combined;}
    }
#ifdef RTR_WORLD_AUDIT
    uint searchClock=RtrTimingClock();
#endif
    second=RtrUncoveredComponent(valid&~primary,right,down);
#ifdef RTR_PAGE_PIPELINE
    // Reuse the connectivity scan. Only exposed, nonoverlapping islands
    // with at least three actual consumers can compete for the spare slot.
    uint remaining=valid&~(primary|second|beds);
    if((world.bounceReady.w&4096u)&&countbits(remaining)>=3u){
        uint island=RtrUncoveredComponent(remaining,right,down);
        if(countbits(island)>=3u)rtrSpareMask=island;
    }
#endif
#ifdef RTR_DIAG_NO_SEARCH
    second=0;
#endif
    if(second){
        uint best=0xffffffffu;
        [loop]for(uint left=second;left;left&=left-1u){
            uint k=firstbitlow(left);int2 d=int2(lo+RtrWorldOffset(k))-int2(center);
            uint distance=uint(d.x*d.x+d.y*d.y);
            if(distance<best){best=distance;secondOwner=k;}
        }
    }
#ifdef RTR_WORLD_AUDIT
    uint searchTicks=RtrTimingClock()-searchClock;
    if(rtrTimingLane){Ledger(13,1);Ledger(14,searchTicks);}
    LedgerSum(5,1);LedgerSum(6,ledgerVisits);LedgerSum(7,ledgerAbove);
    LedgerSum(8,ledgerIslands);LedgerSum(9,ledgerSteps);LedgerSum(10,countbits(second));
    uint peak=WaveActiveMax(ledgerSteps);
    if(WaveIsFirstLane()){Ledger(11,peak*WaveGetLaneCount());Ledger(12,1);}
    Ledger(168+min(31u,ledgerSteps),1);Ledger(200+min(16u,ledgerIslands),1);
    Ledger(32+8*countbits(second),1);
#endif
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

#ifdef RTR_GRID_BATCH
#include "RtrWorldBatch.hlsli"
groupshared RtrWorldEvidence rtrPrimary[64];
groupshared uint rtrPublished[64];
#ifdef RTR_PAGE_PIPELINE
groupshared uint rtrOffers[16];
#endif

// Recover just the point for the scheduling hint. No material, texture,
// receiver qualification or tree walk is needed here.
uint RtrGridKey(uint2 pixel){
    if((world.bounceReady.w&16u)==0||t_Sources[0].position.x==0)return 0;
    uint3 id=t_WorldIds[pixel].xyz;
    InstanceData inst=t_Instances[id.x];
    GeometryData geom=t_Geometry[inst.firstGeometryIndex+id.y];
    ByteAddressBuffer ib=t_Buffers[NonUniformResourceIndex(geom.indexBufferIndex)];
    ByteAddressBuffer vb=t_Buffers[NonUniformResourceIndex(geom.vertexBufferIndex)];
    uint3 tri=ib.Load3(geom.indexOffset+12*id.z);
    float2 b=t_WorldBary[pixel];
    float3 p=RtrPosition(vb,geom,tri.x)*(1-b.x-b.y)+RtrPosition(vb,geom,tri.y)*b.x+RtrPosition(vb,geom,tri.z)*b.y;
    return RtrBatchKey(mul(inst.transform,float4(p,1)));
}
[numthreads(8,8,1)]
void main(uint2 original:SV_DispatchThreadID,uint lane:SV_GroupIndex){
    rtrPrimary[lane]=(RtrWorldEvidence)0;rtrPublished[lane]=0;
#ifdef RTR_PAGE_PIPELINE
    uint block=((lane>>4)*4)+((lane>>1)&3u),offer=0,spareOffset=0xffffffffu,spareItem=0;
    if(lane<16)rtrOffers[lane]=0;
#endif
    RtrBatchBegin(lane);
    bool inside=all(original<g.grid.xy);
    uint2 offsets=0xffffffffu,items=0;
    if(inside){
        uint2 p=RtrWorldCenter(original),begin=RtrWorldCellBegin(original),end=RtrWorldCellBegin(original+1u)-1u;
        uint3 owner=t_WorldIds[p].xyz;
        bool primary=owner.x!=RtrWorldNull&&t_WorldHeads[p]==RtrWorldNull;
        uint first=0,second=0,k=0;bool joined=false;
        bool full=primary&&all(end-begin<16u);
        if(RtrWorldSecondBank()&&any(begin!=end)){
            first=RtrWorldComponents(begin,end,p,primary?owner:uint3(RtrWorldNull,RtrWorldNull,RtrWorldNull),second,k,joined);
            full=primary&&!joined&&countbits(first)==(end.x-begin.x+1)*(end.y-begin.y+1);
        }else if(full){
            [loop]for(uint y=begin.y;y<=end.y&&full;y++)[loop]for(uint x=begin.x;x<=end.x;x++){
                if(any(t_WorldIds[uint2(x,y)].xyz!=owner)||t_WorldHeads[uint2(x,y)]!=RtrWorldNull){full=false;break;}
            }
        }
        if(primary){
            offsets.x=RtrReserve(RtrGridKey(p));
            items.x=lane|(uint(full)<<7)|(uint(joined)<<8)|(first<<16);
        }
        // The two-pixel decision uses the proven connected island and real
        // current-frame eligibility. A layered second consumer may not survive
        // composition; don't pay for its packet on the adaptive route unless
        // both pixels are guaranteed to be visited. No history or budget cap.
        bool producePair=(world.bounceReady.w&256u)==0;
        if(countbits(second)==2&&(world.bounceReady.w&2048u)!=0){
            uint2 a=begin+RtrWorldOffset(firstbitlow(second));
            uint2 b=begin+RtrWorldOffset(firstbithigh(second));
            bool exposed=t_WorldHeads[a]==RtrWorldNull&&t_WorldHeads[b]==RtrWorldNull;
            // One saved query must cover an additional write and both reads.
            // The host supplies measured costs in common units; zero means
            // uncalibrated and deliberately leaves the normal policy intact.
            uint queryCost=world.bounceReady.w>>24;
            uint packetCost=(world.bounceReady.w>>16)&255u;
            if(queryCost&&packetCost)producePair=exposed&&packetCost<queryCost;
        }
        if(second&&(producePair||countbits(second)!=2)){
            offsets.y=RtrReserve(RtrGridKey(begin+RtrWorldOffset(k)));
            items.y=lane|64u|(k<<9)|(second<<16);
        }
#ifdef RTR_PAGE_PIPELINE
        if(rtrSpareMask){
            // Deterministic area-first election; lane breaks ties.
            offer=(countbits(rtrSpareMask)<<6)|(63u-lane);
            InterlockedMax(rtrOffers[block],offer);
        }
#endif
    }
#ifdef RTR_PAGE_PIPELINE
    if(world.bounceReady.w&4096u){
        GroupMemoryBarrierWithGroupSync();
        if(offer!=0&&offer==rtrOffers[block]){
            uint2 begin=RtrWorldCellBegin(original),p=RtrWorldCenter(original);
            uint key=0xffffffffu;
            [loop]for(uint left=rtrSpareMask;left;left&=left-1){
                uint k=firstbitlow(left);int2 delta=int2(begin+RtrWorldOffset(k))-int2(p);
                key=min(key,(uint(dot(delta,delta))<<4)|k);
            }
            spareOffset=RtrReserve(RtrGridKey(begin+RtrWorldOffset(key&15u)));
            spareItem=lane|8192u|((key&15u)<<9)|(rtrSpareMask<<16);
            RtrBatchSum(26,1);
        }
    }
#endif
    RtrBatchPrefix(lane);
    RtrBatchSum(0,uint(offsets.x!=0xffffffffu));
    RtrBatchSum(1,uint(offsets.y!=0xffffffffu));
    RtrBatchPut(offsets.x,items.x);RtrBatchPut(offsets.y,items.y);
#ifdef RTR_PAGE_PIPELINE
    RtrBatchPut(spareOffset,spareItem);
#endif
    GroupMemoryBarrierWithGroupSync();
    [loop]for(uint i=lane;i<rtrBatchTotal;i+=64){
        uint ticket=rtrTickets[i],dst=ticket&63u,bank=(ticket>>6)&1u;
#ifdef RTR_PAGE_PIPELINE
        if(ticket&8192u){bank=2;RtrBatchSum(27,1);}
        else
#endif
        {RtrBatchSum(2,1u-bank);RtrBatchSum(3,bank);}
        uint2 cell=(original&~7u)+uint2(dst%8,dst/8);
        uint2 lo=RtrWorldCellBegin(cell),hi=RtrWorldCellBegin(cell+1u)-1u;
        uint address=RtrWorldEvidenceIndex(cell),secondaryLane=(ticket>>9)&15u;
        uint2 pixel=bank?lo+RtrWorldOffset(secondaryLane):RtrWorldCenter(cell);
        uint primaryMask=ticket>>16,secondaryMask=primaryMask;
        bool joined=(ticket&256u)!=0,same=(ticket&128u)!=0,exact=all(lo==hi);
        RtrWorldLayer s=RtrWorldOpaqueLayer(pixel);
        RtrWorldEvidence packet=(RtrWorldEvidence)0;
        {
#else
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
    PressureStart(world.view.xy,cell,world.view.z,(world.bounceReady.w&8u)!=0);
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
    bool components=RtrWorldSecondBank()&&any(lo!=hi);
#ifdef RTR_WORLD_TRIAL
    components=components&&WorldTrial()!=20;
#endif
    // A missing centre owns no light, but need not invalidate the rest of
    // the cell. Keep bank zero empty so flux still checks the true centre.
    if(components&&(s.ids.x==RtrWorldNull||t_WorldHeads[pixel]!=RtrWorldNull)){
        RtrWorldComponents(lo,hi,pixel,uint3(RtrWorldNull,RtrWorldNull,RtrWorldNull),secondaryMask,secondaryLane,joined);
#ifdef RTR_WORLD_AUDIT
        AuditSum(450,1);AuditSum(452,uint(secondaryMask!=0));AuditSum(306,countbits(secondaryMask));
#endif
    }
    [loop]for(uint bank=0;bank<2;++bank){
    if(bank!=0){
#ifdef RTR_DIAG_SCAN_ONLY
        // Preserve search dataflow for all other modes; forcing a constant
        // break would let DXC remove the very search being measured.
        if(WorldTrial()==1)break;
#endif
#ifdef RTR_DIAG_SKIP_PAIR
        if(countbits(secondaryMask)==2)break;
#endif
        if(secondaryMask==0)break;
        pixel=lo+RtrWorldOffset(secondaryLane);s=RtrWorldOpaqueLayer(pixel);
        packet=(RtrWorldEvidence)0;
    }
    // A single opaque centre is always eligible for its exact output pixel;
    // only a proven continuous cell obtains a shared footprint integral.
    if(s.ids.x!=RtrWorldNull&&(bank!=0||t_WorldHeads[pixel]==RtrWorldNull)){
        RTR_TIME_BEGIN(scan,rtrTimingLane)
        const bool exact=all(lo==hi);
        bool same=bank==0&&all(hi-lo<16u);
#ifdef RTR_WORLD_AUDIT
        AuditU(28,uint4(lo,hi));if(!same)AuditSum(18,1);if(exact)AuditSum(19,1);
#endif
        if(bank==0&&components){
            primaryMask=RtrWorldComponents(lo,hi,pixel,s.ids.xyz,secondaryMask,secondaryLane,joined);
            same=!joined&&countbits(primaryMask)==(hi.x-lo.x+1)*(hi.y-lo.y+1);
#ifdef RTR_WORLD_AUDIT
            AuditSum(450,1);AuditSum(451,uint(joined));AuditSum(452,uint(secondaryMask!=0));
            AuditSum(235,uint(joined&&secondaryMask!=0));
            AuditDetail(4,uint4(primaryMask,secondaryMask,secondaryLane,joined));
            AuditSum(305,countbits(primaryMask));AuditSum(306,countbits(secondaryMask));
            AuditSum(307,uint(countbits(primaryMask)==1));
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
#endif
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
            uint2 maskAnchor=0;int maskTexture;bool maskLinear;
            bool baseOnly=false;
            // Only the exact raster-connected triangle, never an adjacent
            // triangle with a different UV chart. Do not manufacture a second
            // integral just to serve an unverified mask.
            if(!share&&(bank!=0||!joined)&&countbits(component)>1)
                baseOnly=RtrWorldMaskAnchor(r,maskAnchor,maskTexture,maskLinear);
#ifdef RTR_WORLD_AUDIT
            AuditDetail(5+bank,uint4(s.ids.xyz,share));
            if(bank){Ledger(33+8*countbits(component),1);Ledger(34+8*countbits(component),uint(share||baseOnly));}
            FocusAdd(64+bank*32+min(countbits(component),16u),1);
            FocusAdd(128+bank*16+uint(same)+2*uint(subset)+4*uint(share)+8*uint(baseOnly),1);
            if(bank!=0&&!share&&!baseOnly)AuditSum(308,1);
#endif
            // A packed lane can own another cell on its next iteration.
            if(bank!=0&&!share&&!baseOnly)continue;
#ifdef RTR_WORLD_AUDIT
            // Test even short-circuited predicates independently; never write
            // the diagnostic classification into the real packet.
            uint geomIndex=t_Instances[r.instance].firstGeometryIndex+r.geometry;
            RtrGeometryAttributes attrs=t_GeometryBaselines[geomIndex];
            MaterialConstants mat=RtrMaterial(t_Geometry[geomIndex],r.primitive,attrs);
            uint reject=uint(exact)|(uint(!same&&!subset)<<1)|(uint(r.opacity!=1)<<2)|(uint(r.transmission!=0)<<3)|
                (uint(r.reliefTexture>=0)<<4)|(uint(r.porosity>=0)<<5)|(uint((r.coverageTraits&RtrPointEdgeReceiver)==0)<<6)|
                (uint(dot(r.normal,r.geometricNormal)<.99999)<<7)|(uint(RtrWorldLightingNormal(mat.flags,attrs.normalPolicy))<<8)|
                (uint((mat.flags&MaterialFlags_UseMetalRoughOrSpecularTexture)!=0)<<9)|
                (uint((mat.flags&MaterialFlags_UseTransmissionTexture)!=0)<<10)|(uint((mat.flags&MaterialFlags_UseOpacityTexture)!=0)<<11);
            bool detailSlot=(mat.flags&MaterialFlags_UseNormalTexture)!=0&&(attrs.normalPolicy&24u)==16u;
            FocusUniform(47,uint(detailSlot));FocusUniform(48,uint(detailSlot&&share));
            AuditSum(26,1);AuditSum(27,uint(share));AuditSum(28,uint((reject==0)!=share));
            if(reject!=0)AuditOne(32+firstbitlow(reject));
            [unroll]for(uint b=0;b<12;b++)AuditSum(48+b,(reject>>b)&1u);
            AuditU(31,uint4(reject,share,mat.flags,geomIndex));AuditWave(160,share);
#endif
            float3 spanX=0,spanY=0;
            float radius=0;
            if(share||baseOnly){
                float plane=dot(r.position-g.cameraNear.xyz,r.geometricNormal);
                float2 center=RtrWorldLightingPosition(pixel);
                spanX=RtrWorldSpan(center,float2(.5,0),r.geometricNormal,plane);
                spanY=RtrWorldSpan(center,float2(0,.5),r.geometricNormal,plane);
                float2 span=float2(length(spanX),length(spanY));
                radius=span.x+span.y;
                bool validSpan=all(span>0)&&isfinite(radius);
#ifdef RTR_WORLD_AUDIT
                FocusUniform(46,uint(!validSpan));
#endif
                share=share&&validSpan;baseOnly=baseOnly&&validSpan;
            }
#ifdef RTR_WORLD_AUDIT
            uint4 priorWork=ledgerWork;ledgerLane=WaveActiveCountBits(true);
            uint evalClock=RtrTimingClock();
#endif
#ifdef RTR_WORLD_TRIAL
            if(WorldTrial()!=8&&WorldTrial()!=9)
#endif
            packet=RtrWorldEvaluate(r,pixel,!share||subset);
#ifdef RTR_WORLD_AUDIT
            LedgerEval(4*bank+(share?1u:baseOnly?2u:0u),priorWork,RtrTimingClock()-evalClock);
            if(bank){uint k=32+8*countbits(component);uint4 cost=ledgerWork-priorWork;
                Ledger(k+3,1);Ledger(k+5,cost.x);Ledger(k+6,cost.y);Ledger(k+7,cost.z);}
#endif
            packet.ownerFlags.w|=RtrWorldOpaque;
#ifdef RTR_WORLD_AUDIT
            if(baseOnly)FocusAdd(160+uint(any(packet.specular.rgb!=0))+2*uint(rtrWorldPartialShadow)+
                4*uint((packet.ownerFlags.w&7u)!=((g.grid.z&3u)|((g.grid.z&16u)>>2))),1);
            FocusAdd(176+uint(share)*8+uint(packet.ownerFlags.w&7u),1);
#endif
            if(baseOnly&&all(packet.specular.rgb==0)&&!rtrWorldPartialShadow&&
                (packet.ownerFlags.w&7u)==((g.grid.z&3u)|((g.grid.z&16u)>>2))){
                uint representative=firstbitlow(RtrWorldBit(pixel-lo));
                packet.ownerFlags.w|=RtrWorldBaseOnly|RtrWorldSubset|(representative<<8)|(component<<16);
                // Keep the bit representation normal and finite; float conversion
                // would round an anchor larger than 2^24 to another texel.
                packet.direct.w=asfloat(0x30000000u|maskAnchor.x|(maskAnchor.y<<14));
                packet.support=float4(r.normal,radius);
                packet.indirect.w=r.baseline.x;packet.specular.w=r.baseline.y;
#ifdef RTR_WORLD_AUDIT
                AuditSum(229,1);AuditSum(230,countbits(component)-1);
                if(bank!=0){AuditSum(454,1);AuditSum(310,countbits(component));}
#endif
            }
            if(share){
                packet.ownerFlags.w|=RtrWorldSupport;
                if(subset){
                    uint representative=bank==0?firstbitlow(RtrWorldBit(pixel-lo)):secondaryLane;
                    packet.ownerFlags.w|=RtrWorldSubset|(representative<<8)|(component<<16);
                    if(joined&&bank==0)packet.ownerFlags.w|=RtrWorldJoinedEdge;
#ifdef RTR_WORLD_AUDIT
                    AuditSum(453+bank,1);AuditSum(309+bank,countbits(component));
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
#ifdef RTR_GRID_BATCH
    if(bank==0)rtrPrimary[dst]=packet;
#else
    if(bank==0)primaryPacket=packet;
#endif
    else if((packet.ownerFlags.w&RtrWorldCurrent)!=0){
        // A failed mask certificate does not erase the valid exact sample.
        if((packet.ownerFlags.w&RtrWorldSubset)==0){
            packet.ownerFlags.w|=RtrWorldSubset|(secondaryLane<<8)|(1u<<(16+secondaryLane));
#ifdef RTR_WORLD_AUDIT
            AuditSum(454,1);AuditSum(310,1);
#endif
        }
#ifdef RTR_PAGE_PIPELINE
        RtrStorePacket(bank==2?RtrSpareIndex(cell):address+g.grid.x*g.grid.y,packet);
#else
        RtrStorePacket(address+g.grid.x*g.grid.y,packet);
#endif
#ifdef RTR_WORLD_AUDIT
        Ledger(36+8*countbits(packet.ownerFlags.w>>16),1);
        LedgerSum(15,uint((packet.ownerFlags.w>>16)!=(secondaryMask)));
#endif
#ifdef RTR_GRID_BATCH
#ifdef RTR_PAGE_PIPELINE
        InterlockedOr(rtrPublished[dst],bank==2?RtrWorldSpare:RtrWorldExtra);
        if(bank==2){RtrBatchSum(28,1);}else {RtrBatchSum(4,1);}
#else
        rtrPublished[dst]=RtrWorldExtra;
        RtrBatchSum(4,1);
#endif
#else
        primaryPacket.ownerFlags.w|=RtrWorldExtra;
#endif
    }
    }
#ifdef RTR_GRID_BATCH
    // The group owns the primary header. The later UAV -> SRV transition
    // publishes both banks together, including any secondary exact-only hit.
    GroupMemoryBarrierWithGroupSync();
    if(!inside)return;
    uint2 cell=original;
    uint address=RtrWorldEvidenceIndex(cell);
    RtrWorldEvidence packet=rtrPrimary[lane];
    packet.ownerFlags.w|=rtrPublished[lane];
#else
    packet=primaryPacket;
#endif
    if(RtrWorldHasFlux()){
        bool present=any(t_ResolvedFlux[cell].rgb>0);
        if(present)packet.ownerFlags.w|=RtrWorldFluxPresent;
#ifdef RTR_WORLD_AUDIT
        FocusUniform(49,uint(present));
        FocusUniform(50,uint(present&&t_WorldHeads[RtrWorldCenter(cell)]!=RtrWorldNull));
        FocusUniform(51,uint(present&&(packet.ownerFlags.w&RtrWorldCurrent)!=0));
#endif
    }
    RtrStorePacket(address,packet);
#ifdef RTR_WORLD_AUDIT
    AuditU(32,packet.ownerFlags);AuditF(33,packet.direct);AuditF(34,packet.indirect);AuditF(35,packet.specular);AuditF(36,packet.support);
    AuditDetail(7,packet.ownerFlags);
    AuditFinish(packet.direct,packet.support.w);
#endif
    RTR_TIME_END(total,WorldTotal)
}
