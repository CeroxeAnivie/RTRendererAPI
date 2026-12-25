package top.ceroxe.rt.renderer.rtxpt;

import top.ceroxe.rt.renderer.api.VisibleSurfaceShadowInput;

public final class RtxptVisibleSurfaceShadowSelfTest {
    public static void main(String[] args){
        var state=new RtxptVisibleSurfaceShadow();
        var first=input(4,1,2,2);
        state.accept(first,4);
        if(state.pending()!=first)throw new AssertionError("accepted snapshot not retained");
        state.validateFrame(4,2,2);
        expectFailure(()->state.validateFrame(5,2,2));
        expectFailure(()->state.validateFrame(4,3,2));
        state.retireFrame();
        if(state.pending()!=null)throw new AssertionError("frame retirement retained a snapshot");

        state.accept(input(5,1,2,2),5);
        expectFailure(()->state.accept(input(6,1,3,2),6));
        if(state.pending()!=null)throw new AssertionError("failed write retained the previous snapshot");
        expectFailure(()->state.accept(input(7,1,2,2),6));
        state.accept(input(6,2,3,2),6);
        state.clear();
        if(state.pending()!=null)throw new AssertionError("explicit clear retained a snapshot");
        expectFailure(()->state.accept(input(7,1,3,2),7));
        var shared=new VisibleSurfaceShadowTarget(1,2,3,256,4,3,7,2,4,4,2,2);
        if(shared.acquireValue()!=2)throw new AssertionError("GL did not inherit the previous native completion value");
        expectFailure(()->new VisibleSurfaceShadowTarget(1,2,3,256,4,2,7,2,4,4,2,2));
        expectFailure(()->new VisibleSurfaceShadowTarget(1,2,3,63,4,3,7,2,4,4,2,2));
        System.out.println("VISIBLE_SURFACE_CONTRACT PASS frameMatch=true viewportGeneration=true clearBeforeValidation=true retirement=true");
    }
    private static VisibleSurfaceShadowInput input(long sequence,long generation,int width,int height){
        return new VisibleSurfaceShadowInput(VisibleSurfaceShadowInput.CONTRACT_VERSION,sequence,generation,width,height,
                VisibleSurfaceShadowInput.Origin.TOP_LEFT,VisibleSurfaceShadowInput.DepthFormat.LINEAR_CAMERA_DISTANCE,
                new byte[width*height],new float[width*height],null,null,null,null,null);
    }
    private static void expectFailure(Runnable action){
        try{action.run();throw new AssertionError("expected validation failure");}
        catch(IllegalArgumentException expected){}
    }
}
