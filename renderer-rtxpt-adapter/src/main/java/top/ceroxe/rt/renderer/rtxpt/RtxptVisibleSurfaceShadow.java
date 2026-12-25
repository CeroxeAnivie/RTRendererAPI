package top.ceroxe.rt.renderer.rtxpt;

import top.ceroxe.rt.renderer.api.VisibleSurfaceShadowInput;

/** Adapter-side CPU contract state. This does not imply native/GPU consumption. */
final class RtxptVisibleSurfaceShadow {
    private VisibleSurfaceShadowInput pending;
    private long viewportGeneration;
    private int width,height;

    void accept(VisibleSurfaceShadowInput input,long expectedSequence){
        pending=null;
        if(input.frameSequence()!=expectedSequence)
            throw new IllegalArgumentException("Visible surface must target the next exact frame sequence");
        if(input.width()>16384||input.height()>16384)
            throw new IllegalArgumentException("Visible surface extent exceeds the renderer viewport limit");
        if(viewportGeneration!=0){
            if(input.viewportGeneration()<viewportGeneration)
                throw new IllegalArgumentException("Visible surface viewport generation is stale");
            if((input.width()!=width||input.height()!=height)&&input.viewportGeneration()<=viewportGeneration)
                throw new IllegalArgumentException("A changed visible-surface extent requires a newer viewport generation");
        }
        pending=input;viewportGeneration=input.viewportGeneration();width=input.width();height=input.height();
    }
    void clear(){pending=null;}
    void validateFrame(long sequence,int viewportWidth,int viewportHeight){
        if(pending==null)return;
        if(pending.frameSequence()!=sequence||pending.width()!=viewportWidth||pending.height()!=viewportHeight)
            throw new IllegalArgumentException("Visible surface does not match the exact submitted frame viewport");
    }
    void retireFrame(){pending=null;}
    VisibleSurfaceShadowInput pending(){return pending;}
}
