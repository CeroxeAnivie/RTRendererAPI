#include "RtrWorldVisibility.hlsli"
// Only rows with a validated full-coverage declaration reach this PS.
WorldHit main(WorldVertex v,uint tri:SV_PrimitiveID,bool frontFace:SV_IsFrontFace){
    if(!frontFace&&(drawFlags&2u)!=0)discard;
    WorldHit hit;
    hit.ids=uint4(instanceRow,localGeometry,firstTriangle+tri,asuint(v.position.z));
    hit.bary=v.bary;
    return hit;
}
