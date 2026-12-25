// A closed box corner has no clearance for a world-space normal bias. Step one
// representable coordinate outside a certified axis plane instead. General
// meshes keep their geometric tolerance for transform and normal error.
float3 RtrSupportRayOrigin(float3 position,float3 geometric,float3 normal,out float minimum)
{
    minimum=.001;
    if(!any(abs(geometric)==1)||dot(abs(geometric),1.0.xxx)!=1)return position+normal*.003;
    minimum=1e-6;
    int3 steps=int3(geometric)*select(position<0,-1,1);
    return select(abs(position)<.03125,position+geometric*minimum,asfloat(asint(position)+steps));
}
