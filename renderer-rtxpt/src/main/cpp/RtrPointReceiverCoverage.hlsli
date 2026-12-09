// A lighting sample may round below one even when every corner has alpha 255.
// Classify authored coverage, not the barycentric interpolation used for shading.
bool RtrPointOpaqueReceiver(bool staticOpaqueMaterial,float materialOpacity,bool opacityMap,
    bool fullInstanceCoverage,unsigned int commonCornerBits,float surfaceAlphaBeforeCorners){
    return staticOpaqueMaterial && materialOpacity==1 && !opacityMap && (commonCornerBits>>24)==255u &&
        (fullInstanceCoverage || surfaceAlphaBeforeCorners==1);
}
