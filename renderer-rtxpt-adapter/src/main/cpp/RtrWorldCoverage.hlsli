#ifndef RTR_WORLD_COVERAGE_INCLUDED
#define RTR_WORLD_COVERAGE_INCLUDED
// Shared by hardware visibility and the overflow retrace. Inputs refer to the
// current scene table; the local triangle number is never a global material ID.
float RtrWorldCoverage(uint row,uint geometryIndex,uint primitiveIndex,float2 bc,uint mask,out bool solid)
{
    solid=false;
    if((mask&1u)==0)return 0;
    RtrInstance attr=t_InstanceAttributes[row];
    float fade=saturate(attr.rolesVisibility.y);
    if(!isfinite(fade)||fade==0)return 0;
    if((mask&12u)==0&&RtrFullOpaqueCoverage(attr)&&uint(attr.rolesVisibility.x)!=256u){solid=fade==1;return fade;}
    uint gi=t_Instances[row].firstGeometryIndex+geometryIndex;
    GeometryData geom=t_Geometry[gi];
    RtrGeometryAttributes mapping=t_GeometryBaselines[gi];
    float ior;uint source;
    MaterialConstants m=RtrMaterial(geom,primitiveIndex,mapping,ior,source);
    bool masked=m.domain==MaterialDomain_AlphaTested||m.domain==MaterialDomain_TransmissiveAlphaTested;
    float3 w=float3(1-bc.x-bc.y,bc);
    float a=(masked?mapping.maskedOpacity:m.opacity)*attr.surfaceVisibility.x;
    bool full=fade==1&&a==1&&uint(attr.rolesVisibility.x)!=256u&&m.transmissionFactor==0&&
        (m.flags&MaterialFlags_UseTransmissionTexture)==0;
    float raw=1;
    if((m.flags&(MaterialFlags_UseBaseOrDiffuseTexture|MaterialFlags_UseOpacityTexture))!=0){
        ByteAddressBuffer ib=t_Buffers[NonUniformResourceIndex(geom.indexBufferIndex)];
        ByteAddressBuffer vb=t_Buffers[NonUniformResourceIndex(geom.vertexBufferIndex)];
        uint3 idx=ib.Load3(geom.indexOffset+primitiveIndex*12);
        float2 uv=RtrUv(vb,geom,idx.x)*w.x+RtrUv(vb,geom,idx.y)*w.y+RtrUv(vb,geom,idx.z)*w.z;
        if((m.flags&MaterialFlags_UseBaseOrDiffuseTexture)!=0){
            raw=RtrSampleTexture(m.baseOrDiffuseTextureIndex,uv,mapping.basePolicy).a;
            full=full&&raw==1;
            a*=raw;
        }
        if((m.flags&MaterialFlags_UseOpacityTexture)!=0){
            float opacity=t_Textures[NonUniformResourceIndex(m.opacityTextureIndex)].SampleLevel(s_Material,uv,0).r;
            a*=opacity;full=full&&opacity==1;
        }
    }
    if(primitiveIndex<mapping.triangles){
        uint start=mapping.offset+primitiveIndex*3;
        uint3 alpha=uint3(t_Baselines[start].color,t_Baselines[start+1].color,t_Baselines[start+2].color)>>24;
        if(any(alpha!=255u)){full=false;a*=dot(float3(alpha)/255.f,w);}
    }
    if(!isfinite(a)||a<=0||((masked||source!=0)&&((source==2)?raw:a)<m.alphaCutoff))return 0;
    // Geometric coverage and optical transmission are distinct. Never infer
    // an opaque footprint merely because the centre texel survived alpha test.
    solid=full;
    return saturate(a)*fade;
}
#endif
