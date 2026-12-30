package top.ceroxe.rt.renderer.rtxpt;

import java.util.Objects;
import java.util.Optional;
import top.ceroxe.rt.renderer.api.RenderFrameRequest;

/** D3D12 world rendering for an external host. Consumes the currently applied retained scene. */
public interface RtxptWorldAccess {
    /** An empty result means do not modify the host framebuffer or skip any original draw. */
    Optional<RtxptWorldFrameLease> submitWorld(RenderFrameRequest request, View view);

    /** Immutable 4-block RGBA8 probes (RGB diffuse, A sky access), x fastest. */
    final class Irradiance {
        private static final java.util.concurrent.atomic.AtomicLong NEXT=new java.util.concurrent.atomic.AtomicLong();
        final long version=NEXT.incrementAndGet();
        final int x,y,z;
        private final int[] cells;
        public Irradiance(int x,int y,int z,int[] cells){
            if(cells.length!=68*68*68)throw new IllegalArgumentException("Invalid irradiance grid");
            this.x=x;this.y=y;this.z=z;this.cells=cells.clone();
        }
        int[] nativeCells(){return cells;}
    }
    /** One immutable 16-cubed section of secondary transport properties, x/z/y order. */
    final class BounceBrick {
        private static final java.util.concurrent.atomic.AtomicLong NEXT=new java.util.concurrent.atomic.AtomicLong();
        final long version=NEXT.incrementAndGet();
        private final int[] words=new int[4100];
        public BounceBrick(int x,int y,int z,int[] data){
            if(data.length!=4096)throw new IllegalArgumentException("Invalid bounce brick");
            words[0]=x;words[1]=y;words[2]=z;words[3]=1;
            System.arraycopy(data,0,words,4,data.length);
        }
        public boolean inColumn(int x,int z){return words[0]==x&&words[2]==z;}
        public boolean owns(int x,int y,int z){return inColumn(x,z)&&words[1]==y;}
        int[] nativeWords(){return words;}
    }
    /** Projection is column-major, Y up, reversed [0,1] Z; positions are relative to origin. */
    record View(int width, int height, long resourceGeneration, float[] viewProjection,
                float[] origin, float[] fogColor, long[] draws,Irradiance field,int[] surfaceFrame,BounceBrick[] nearby) {
        public View(int width,int height,long resourceGeneration,float[] viewProjection,float[] origin,float[] fogColor,long[] draws){
            this(width,height,resourceGeneration,viewProjection,origin,fogColor,draws,null,null,null);
        }
        public View {
            if (width <= 0 || height <= 0 || width > 16384 || height > 16384 || resourceGeneration <= 0)
                throw new IllegalArgumentException("Invalid world extent or resource generation");
            viewProjection = vector(viewProjection, 16);
            origin = vector(origin, 3);
            fogColor = vector(fogColor, 4);
            draws = Objects.requireNonNull(draws).clone();
            if(nearby!=null){
                if(nearby.length!=75)throw new IllegalArgumentException("Invalid bounce window");
                nearby=nearby.clone();
            }
            if(surfaceFrame!=null){
                if(surfaceFrame.length!=20&&surfaceFrame.length!=20+25*132)throw new IllegalArgumentException("Invalid surface frame");
                surfaceFrame=surfaceFrame.clone();
                for(int i=0;i<20;i++)if(!Float.isFinite(Float.intBitsToFloat(surfaceFrame[i])))throw new IllegalArgumentException("Non-finite surface frame");
            }
        }
        private static float[] vector(float[] value,int size) {
            if (value.length != size) throw new IllegalArgumentException("Invalid world vector length");
            var copy=value.clone();
            for(float entry:copy)if(!Float.isFinite(entry))throw new IllegalArgumentException("Non-finite world input");
            return copy;
        }
        @Override public float[] viewProjection(){return viewProjection.clone();}
        @Override public float[] origin(){return origin.clone();}
        @Override public float[] fogColor(){return fogColor.clone();}
        @Override public long[] draws(){return draws.clone();}
        @Override public int[] surfaceFrame(){return surfaceFrame==null?null:surfaceFrame.clone();}
        @Override public BounceBrick[] nearby(){return nearby==null?null:nearby.clone();}
    }
}
