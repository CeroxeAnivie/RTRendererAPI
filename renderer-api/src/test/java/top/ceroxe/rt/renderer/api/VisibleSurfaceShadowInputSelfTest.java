package top.ceroxe.rt.renderer.api;

import java.util.Arrays;

/** Packed surface input validation and defensive ownership. */
public final class VisibleSurfaceShadowInputSelfTest {
    private static int checks;
    private static void require(boolean value,String message){checks++;if(!value)throw new AssertionError(message);}
    private static void reject(Runnable operation){checks++;try{operation.run();}catch(IllegalArgumentException expected){return;}throw new AssertionError("Invalid visible-surface input accepted");}
    public static void main(String[] arguments){
        byte[] mask={1,0,1,1};float[] depth={0,1,.25f,.75f};long[] instances={7,0,8,9};
        int[] geometry={2,0,3,4},primitive={5,0,6,7},materials={8,0,9,10};
        float[] bary={.2f,.3f,.5f,0,0,0,.1f,.2f,.7f,.4f,.2f,.4f};
        var input=new VisibleSurfaceShadowInput(1,12,4,2,2,VisibleSurfaceShadowInput.Origin.TOP_LEFT,
                VisibleSurfaceShadowInput.DepthFormat.ZERO_TO_ONE,mask,depth,instances,geometry,primitive,bary,materials);
        mask[0]=0;depth[0]=1;instances[0]=99;bary[0]=1;
        require(input.receiverMask()[0]==1&&input.depth()[0]==0&&input.instanceIds()[0]==7&&input.barycentrics()[0]==.2f,
                "Constructor copies caller-owned planes");
        var returned=input.geometryIds();returned[0]=99;
        require(input.geometryIds()[0]==2&&input.frameSequence()==12&&input.viewportGeneration()==4
                &&input.origin()==VisibleSurfaceShadowInput.Origin.TOP_LEFT,"Accessors and generation metadata");
        var minimal=new VisibleSurfaceShadowInput(1,1,1,2,2,VisibleSurfaceShadowInput.Origin.BOTTOM_LEFT,
                VisibleSurfaceShadowInput.DepthFormat.LINEAR_CAMERA_DISTANCE,new byte[]{0,1,1,0},new float[]{0,1,2,3},
                null,null,null,null,null);
        require(minimal.instanceIds()==null&&minimal.barycentrics()==null&&Arrays.equals(minimal.receiverMask(),new byte[]{0,1,1,0}),
                "Optional identity planes and explicit background mask");
        reject(()->new VisibleSurfaceShadowInput(2,1,1,1,1,VisibleSurfaceShadowInput.Origin.TOP_LEFT,
                VisibleSurfaceShadowInput.DepthFormat.ZERO_TO_ONE,new byte[]{1},new float[]{0},null,null,null,null,null));
        reject(()->new VisibleSurfaceShadowInput(1,-1,1,1,1,VisibleSurfaceShadowInput.Origin.TOP_LEFT,
                VisibleSurfaceShadowInput.DepthFormat.ZERO_TO_ONE,new byte[]{1},new float[]{0},null,null,null,null,null));
        reject(()->new VisibleSurfaceShadowInput(1,1,0,1,1,VisibleSurfaceShadowInput.Origin.TOP_LEFT,
                VisibleSurfaceShadowInput.DepthFormat.ZERO_TO_ONE,new byte[]{1},new float[]{0},null,null,null,null,null));
        reject(()->new VisibleSurfaceShadowInput(1,1,1,1,1,VisibleSurfaceShadowInput.Origin.TOP_LEFT,
                VisibleSurfaceShadowInput.DepthFormat.ZERO_TO_ONE,new byte[]{2},new float[]{0},null,null,null,null,null));
        reject(()->new VisibleSurfaceShadowInput(1,1,1,1,1,VisibleSurfaceShadowInput.Origin.TOP_LEFT,
                VisibleSurfaceShadowInput.DepthFormat.ZERO_TO_ONE,new byte[]{1},new float[]{Float.NaN},null,null,null,null,null));
        reject(()->new VisibleSurfaceShadowInput(1,1,1,1,1,VisibleSurfaceShadowInput.Origin.TOP_LEFT,
                VisibleSurfaceShadowInput.DepthFormat.ZERO_TO_ONE,new byte[]{1},new float[]{1.01f},null,null,null,null,null));
        reject(()->new VisibleSurfaceShadowInput(1,1,1,1,1,VisibleSurfaceShadowInput.Origin.TOP_LEFT,
                VisibleSurfaceShadowInput.DepthFormat.NEGATIVE_ONE_TO_ONE,new byte[]{1},new float[]{-1.01f},null,null,null,null,null));
        reject(()->new VisibleSurfaceShadowInput(1,1,1,1,1,VisibleSurfaceShadowInput.Origin.TOP_LEFT,
                VisibleSurfaceShadowInput.DepthFormat.ZERO_TO_ONE,new byte[]{1},new float[]{0},new long[]{-1},null,null,null,null));
        reject(()->new VisibleSurfaceShadowInput(1,1,1,1,1,VisibleSurfaceShadowInput.Origin.TOP_LEFT,
                VisibleSurfaceShadowInput.DepthFormat.ZERO_TO_ONE,new byte[]{1},new float[]{0},null,null,null,new float[]{.5f,.5f,Float.NaN},null));
        for(float[] invalid:new float[][]{{0,0,0},{.2f,.2f,.2f},{1,1,1},{.5f,.5f}})
            reject(()->new VisibleSurfaceShadowInput(1,1,1,1,1,VisibleSurfaceShadowInput.Origin.TOP_LEFT,
                    VisibleSurfaceShadowInput.DepthFormat.ZERO_TO_ONE,new byte[]{1},new float[]{0},null,null,null,invalid,null));
        System.out.println("VISIBLE_SURFACE_SHADOW_INPUT_CPU PASS checks="+checks+" packed=true defensive=true");
    }
}
