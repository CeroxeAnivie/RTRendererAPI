package top.ceroxe.rt.renderer.rtxpt;

import top.ceroxe.rt.renderer.api.ExactProjectionState;
import top.ceroxe.rt.renderer.api.RenderFrameRequest;
import top.ceroxe.rt.renderer.api.VisibleSurfaceShadowInput;

/** Adapter-side ownership and depth conversion for the optional CPU input path. */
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

    static float[] pack(VisibleSurfaceShadowInput input, RenderFrameRequest frame, int gridWidth, int gridHeight) {
        var projection=frame.camera().hasExactProjection()?frame.camera().exactProjection():null;
        var format=input.depthFormat();
        boolean linear=format==VisibleSurfaceShadowInput.DepthFormat.LINEAR_CAMERA_DISTANCE;
        if(projection!=null && projection.jitterConvention()!=ExactProjectionState.JitterConvention.NONE)return null;
        if(!linear && (projection==null||!projection.hasPerspectiveProjection()))return null;
        int width=input.width(),height=input.height();
        if(gridWidth>width||gridHeight>height||16L*gridWidth*gridHeight>(64L<<20))return null;
        var mask=input.receiverMask();var depth=input.depth();
        double[] a=linear?null:projection.inverseClipFromView(),c=linear?null:projection.cameraToWorld();
        var packed=new float[4*gridWidth*gridHeight];
        for(int y=0;y<gridHeight;y++){
            int row=(int)(((2L*y+1)*height)/(2L*gridHeight));
            int arrayRow=input.origin()==VisibleSurfaceShadowInput.Origin.TOP_LEFT?row:height-1-row;
            for(int x=0;x<gridWidth;x++){
                int column=(int)(((2L*x+1)*width)/(2L*gridWidth));
                int source=arrayRow*width+column;
                if(mask[source]==0)continue;
                double distance=depth[source];
                if(!linear){
                    double nx=(column+.5)*2/width-1,ny=1-(row+.5)*2/height,nz=distance;
                    // The input declares the depth-plane encoding independently of the projection.
                    boolean projectionSigned=switch(projection.depthConvention()){
                        case NEGATIVE_ONE_TO_ONE,REVERSED_NEGATIVE_ONE_TO_ONE -> true;
                        default -> false;
                    };
                    if(projectionSigned&&format==VisibleSurfaceShadowInput.DepthFormat.ZERO_TO_ONE)nz=2*nz-1;
                    else if(!projectionSigned&&format==VisibleSurfaceShadowInput.DepthFormat.NEGATIVE_ONE_TO_ONE)nz=(nz+1)*.5;
                    double w=a[12]*nx+a[13]*ny+a[14]*nz+a[15];
                    if(Math.abs(w)<1e-14||Math.abs(a[14])<1e-14)continue;
                    double vx=(a[0]*nx+a[1]*ny+a[2]*nz+a[3])/w-a[2]/a[14];
                    double vy=(a[4]*nx+a[5]*ny+a[6]*nz+a[7])/w-a[6]/a[14];
                    double vz=(a[8]*nx+a[9]*ny+a[10]*nz+a[11])/w-a[10]/a[14];
                    double dx=c[0]*vx+c[1]*vy+c[2]*vz,dy=c[4]*vx+c[5]*vy+c[6]*vz,dz=c[8]*vx+c[9]*vy+c[10]*vz;
                    distance=Math.sqrt(dx*dx+dy*dy+dz*dz);
                }
                if(distance>0&&Float.isFinite((float)distance))packed[(y*gridWidth+x)*4]=(float)distance;
            }
        }
        // Identity planes use caller IDs, not D3D TLAS indices. Do not reinterpret them.
        return packed;
    }
}
