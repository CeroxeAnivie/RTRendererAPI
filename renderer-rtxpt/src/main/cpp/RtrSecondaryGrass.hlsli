// One measured cutout receiver plane in otherwise unused contour texels.
static const float RtrGrassDiagonal=0.7071067811865475;
static const uint RtrGrassGainBudget=3;
static const float RtrGrassPlaneTolerance=.0001;

bool RtrGrassOrientation(float3 n,out bool minusZ){
    minusZ=n.x*n.z<0;
    return abs(n.y)<1e-5&&all(abs(abs(n.xz)-RtrGrassDiagonal)<1e-5);
}
float3 RtrGrassNormal(bool minusZ){return float3(RtrGrassDiagonal,0,minusZ?-RtrGrassDiagonal:RtrGrassDiagonal);}
int3 RtrGrassBlock(float3 relative){return int3(floor(frac(g.cameraNear.xyz)+relative));}

float4 RtrSecondaryGrass(uint2 pixel){
    uint2 display=g.opticalViewport.xy;
    if((g.grid.z&(256|4|1))!=(256|4|1)||any((display+2)/3!=g.grid.xy))return 0;
    float4 primary=u_Geometry[pixel];bool primaryMinus;
    if(primary.w<=0||!RtrGrassOrientation(primary.xyz,primaryMinus))return 0;
    float3 primaryPosition=ReceiverRelative(pixel,primary.w);
    float primaryOffset=dot(RtrGrassNormal(primaryMinus),primaryPosition);
    int3 primaryBlock=RtrGrassBlock(primaryPosition);
    bool heterogeneous=false;
    [unroll]for(uint i=0;i<4;i++){
        int2 q=int2(pixel)+offsets[i];
        if(any(q<0)||any(q>=int2(g.grid.xy))){heterogeneous=true;continue;}
        float4 adjacent=u_Geometry[q];bool adjacentMinus;
        if(adjacent.w<=0||!RtrGrassOrientation(adjacent.xyz,adjacentMinus)){
            heterogeneous=true;continue;
        }
        float adjacentOffset=dot(RtrGrassNormal(adjacentMinus),ReceiverRelative(uint2(q),adjacent.w));
        heterogeneous|=adjacentMinus!=primaryMinus||abs(adjacentOffset-primaryOffset)>.002;
    }
    if(!heterogeneous)return 0;
    uint2 first=(2*pixel*display+g.grid.xy-1)/(2*g.grid.xy);
    uint2 end=(2*(pixel+1)*display+g.grid.xy-1)/(2*g.grid.xy);
    float2 step=float2(g.grid.xy)/float2(display);
    uint mask=0,packedGain=0,evaluations=0;float plane=0;
    [loop]for(uint bit=0;bit<9&&evaluations<RtrGrassGainBudget;bit++){
        uint2 dst=first+uint2(bit%3,bit/3);if(any(dst>=end))continue;
        float2 center=(float2(dst)+.5)*step;
        float3 direction=RtrCameraDirection(center);RtrReceiver hit;
        if(!RtrTrace(g.cameraNear.xyz,direction,1e20,1,hit))continue;
        bool minusZ;
        if(!RtrGrassOrientation(hit.geometricNormal,minusZ)||minusZ!=primaryMinus)continue;
        float3 relative=direction*hit.distance;
        float offset=dot(RtrGrassNormal(minusZ),relative);
        if(!isfinite(offset)||abs(offset)>65504||abs(offset-primaryOffset)>RtrGrassPlaneTolerance
            ||any(RtrGrassBlock(relative)!=primaryBlock))continue;
        uint index=t_Instances[hit.instance].firstGeometryIndex+hit.geometry;
        RtrGeometryAttributes mapping=t_GeometryBaselines[index];float ior;uint alphaSource;
        MaterialConstants material=RtrMaterial(t_Geometry[index],hit.primitive,mapping,ior,alphaSource);
        if(!(material.domain==MaterialDomain_AlphaTested||(material.domain==MaterialDomain_Opaque&&alphaSource!=0))
            ||(material.flags&(MaterialFlags_UseBaseOrDiffuseTexture|MaterialFlags_UseOpacityTexture))==0
            ||material.transmissionFactor!=0)continue;
        RtrPrepareCoverageAt(hit,center,step);
#ifdef RTR_APERTURE_FIELD
        rtrAperturePixel=center-.5;
#endif
        ++evaluations;
        float3 gain=RtrDirectGain(hit);
        if(!all(isfinite(gain))||any(gain<0)||any(gain>2))continue;
        uint3 q=uint3(round(gain*(127./2.)));
        uint word=q.x|(q.y<<7)|(q.z<<14)|(uint(minusZ)<<21);
        if(mask!=0&&word!=packedGain)continue;
        if(mask==0){plane=offset;packedGain=word;}
        mask|=1u<<bit;
    }
    if(!mask)return 0;
    return float4(-float(2+mask),plane,float(packedGain&2047),float(packedGain>>11));
}
