package top.ceroxe.rt.renderer.rtxpt;

import top.ceroxe.rt.renderer.api.*;

/** Native finite-signal ray roles, independent of the host's instance identity. */
final class RtxptLightingRoles {
    private static final int RECEIVER = 1;
    private static final int SHADOW = 2;
    private static final int BOUNCE = 4;
    // A finite instance ray mask and a publication's surface flags are
    // different namespaces: flag 8 already means receiver backface culling.
    static final int SECONDARY_MASK = 8;
    static final int SECONDARY_ATTRIBUTE = 128;
    // Hardware bit 4 is reserved for raster-only faces in the strict overflow
    // query. Never let a default mask (255) promote an ordinary surface to it.
    static final int DISPLAY_MASK = 16;
    static final int DISPLAY_ATTRIBUTE = 256;
    private static final int DOUBLE_SIDED_SHADOW = 16;
    private static final int SURFACE_TRAVERSAL = RECEIVER | SHADOW | BOUNCE;
    static final int TRAVERSAL = SURFACE_TRAVERSAL | NativeLightingPublication.Instance.DIELECTRIC_BOUNDARY;
    static final int INSTANCE_MASK = TRAVERSAL | SECONDARY_MASK;
    private static final int DEFAULT_ROLES = SURFACE_TRAVERSAL | DOUBLE_SIDED_SHADOW;
    private RtxptLightingRoles() { }
    static int restrict(int requested,int mask,boolean castsShadow) {
        if(mask==DISPLAY_MASK&&!castsShadow)return DISPLAY_ATTRIBUTE;
        if(mask!=255&&(mask&~INSTANCE_MASK)!=0)throw new IllegalArgumentException("Unsupported native lighting ray mask");
        if(mask==0)return 0;
        int allowed=mask==255?TRAVERSAL:mask;
        if(!castsShadow)allowed&=~SHADOW;
        int flags=requested&(allowed|~TRAVERSAL);
        // Opt in only on an explicit mask. A surface override must still permit
        // receiver shading. In particular, mask 255 does not promote blockers.
        if(mask!=255&&(mask&SECONDARY_MASK)!=0&&(requested&RECEIVER)!=0)
            flags|=SECONDARY_ATTRIBUTE;
        return flags;
    }
    static boolean same(PrimitiveInstance a,PrimitiveInstance b) {
        return a==b||a.visibilityMask()==b.visibilityMask()&&a.castsShadow()==b.castsShadow()
            &&a.surfaceVisibility()==b.surfaceVisibility()&&a.meshAssetId()==b.meshAssetId()&&a.packedLight()==b.packedLight()
            &&a.previousTransform().equals(b.previousTransform());
    }
    static void packDefaults(float[] packed,int offset,int packedLight,float visibility,MeshAsset mesh,boolean explicitBaseline,
            int mask,boolean shadow) {
        boolean vertexBaseline=explicitBaseline||mesh.lightmapCoordinates().hasRemaining();
        packed[offset]=restrict(DEFAULT_ROLES,mask,shadow);
        packed[offset+1]=visibility;
        packed[offset+4]=vertexBaseline?1:0;
        packed[offset+5]=packed[offset+4];
        packed[offset+6]=vertexBaseline?0:(packedLight&0xffff)/240f;
        packed[offset+7]=vertexBaseline?0:(packedLight>>>16)/240f;
    }
    static void pack(float[] packed,int offset,NativeLightingPublication.Instance value,int mask,boolean shadow) {
        int coverageFlag=NativeLightingPublication.Instance.FULL_OPAQUE_COVERAGE;
        packed[offset]=restrict(value.roles() & ~coverageFlag,mask,shadow);packed[offset+1]=value.visibility();packed[offset+2]=value.fog();
        packed[offset+23]=(value.roles() & coverageFlag)!=0?1:0;
        packed[offset+4]=value.localScale();packed[offset+5]=value.skyScale();
        packed[offset+6]=value.localBias();packed[offset+7]=value.skyBias();
        packed[offset+21]=value.normalScrollU();packed[offset+22]=value.normalScrollV();
    }
    static void packHistory(float[] packed,int offset,PrimitiveInstance primitive) {
        packed[offset+3]=3; // Dynamic coverage, with an authoritative previous object-to-world transform.
        primitive.previousTransform().copyTo(packed,offset+8);
    }
}
