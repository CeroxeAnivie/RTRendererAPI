// World-space secondary transport only. No camera rays or display material
// are reconstructed from this field. A missing brick is a closed border.
Texture3D<float4> t_WorldIrradiance : register(t6,space5);
StructuredBuffer<uint> t_BounceCells : register(t7,space5);
float4 RtrIncidentField(float3 offset){
    if(world.irradianceOrigin.w==0)return 0;
    float3 cell=offset*.25,edge=min(cell,68.-cell);
    float fade=smoothstep(0.,1.5,min(edge.x,min(edge.y,edge.z)));
    return fade*t_WorldIrradiance.SampleLevel(s_TexturePolicy3,cell/68.,0);
}
uint RtrBrickOffset(int3 section){
    int3 dim=int3(5,3,5),slot=(section%dim+dim)%dim;
    uint i=slot.x+5*slot.z+25*slot.y;
    if((world.bounceReady[i>>5]&(1u<<(i&31)))==0)return 0;
    uint start=4100*i;
    int3 owner=asint(uint3(t_BounceCells[start],t_BounceCells[start+1],t_BounceCells[start+2]));
    return all(owner==section)?start+4:0;
}
uint RtrBounceCell(uint start,int3 cell){
    uint3 local=uint3(cell)&15u;
    return start?t_BounceCells[start+local.x+16*local.z+256*local.y]:1u;
}
float3 RtrDiffusePath(float3 start,float3 dir,uint entrance,uint offset){
    int3 cell=int3(floor(start));
    float3 stepDir=sign(dir),stride=rcp(max(abs(dir),.00001));
    float3 crossing=lerp(frac(start),1-frac(start),step(0.,dir))*stride;
    float3 transmission=1,filtered=0;uint levels=entrance>>24;
    [loop]for(uint i=0;i<9;i++){
        float t=min(crossing.x,min(crossing.y,crossing.z));if(t>5.5)break;
        float3 axes=step(crossing,t);int3 old=cell;cell+=int3(axes*stepDir);crossing+=axes*stride;
        if(any((old>>4)!=(cell>>4)))offset=RtrBrickOffset(cell>>4);
        uint data=RtrBounceCell(offset,cell),rgb=data&0xffffffu,tag=data>>24;
#ifdef RTR_WORLD_AUDIT
        if(!focusReference&&rtrTimingLane){
            ++focusSteps;
            FocusAdd(968+uint(any((old>>4)!=(cell>>4))),1);
            FocusAdd(!offset?970:rgb==0?971:rgb==1||tag==64?972:tag>=32&&tag<64?973:tag>=128?974:975,1);
        }
#endif
        if(rgb==0){levels=tag;continue;}
        if(rgb==1||tag==64)break;
        float3 material=float3(rgb>>16,(rgb>>8)&255,rgb&255)/255.;
        float falloff=rcp(1+.12*t*t);
        if(tag>=32&&tag<64){
            transmission*=material;levels=tag&15;float lamp=levels/15.;
            filtered=max(filtered,transmission*lamp*lamp*falloff);continue;
        }
        float3 surface=transmission*material*material*falloff;
        if(tag>=128)return max(filtered,surface*((tag-128)*(.60/15.)));
        float day=smoothstep(-.04,.18,world.daylight.y)*world.daylight.w;
        float sky=(levels>>4)/15.,lamp=(levels&15)/15.;
        float incident=sky*sky*day*(.22+.78*max(0.,dot(-axes*stepDir,world.daylight.xyz)))+lamp*lamp;
        return max(filtered,surface*(incident+tag/15.));
    }
    return filtered;
}
float3 RtrNearFill(float3 position,float3 n,float distance){
#ifdef RTR_WORLD_AUDIT
    if(!focusReference)FocusSample(!RtrHasNearField()?976:distance>=16?977:978);
#endif
    if(!RtrHasNearField()||distance>=16)return 0;
    float3 start=position+n*.035;int3 cell=int3(floor(start));uint offset=RtrBrickOffset(cell>>4);
    uint entrance=RtrBounceCell(offset,cell);
#ifdef RTR_WORLD_AUDIT
    if(!focusReference)FocusSample(!offset?979:(entrance&0xffffff)!=0?980:981);
#endif
    if((entrance&0xffffff)!=0)return 0;
    float3 t=RtrNormalize(cross(abs(n.y)<.85?float3(0,1,0):float3(0,0,1),n)),b=cross(n,t);
    float3 sum=0;
    [loop]for(uint i=0;i<4;i++){
        float3 dir=.52*n+((i&1)?-.854:.854)*(i<2?t:b);
#ifdef RTR_WORLD_AUDIT
        focusSteps=0;
#endif
        RTR_TIME_BEGIN(voxelClock,rtrTimingLane)
        sum+=RtrDiffusePath(start,dir,entrance,offset);
        RTR_TIME_END(voxelClock,WorldVoxelPath)
#ifdef RTR_WORLD_AUDIT
        if(!focusReference)FocusSample(982+min(9u,focusSteps));
#endif
    }
    return sum*(.22*(1-smoothstep(10.,16.,distance)));
}
