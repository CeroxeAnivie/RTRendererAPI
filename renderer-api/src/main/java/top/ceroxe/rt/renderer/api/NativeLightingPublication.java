package top.ceroxe.rt.renderer.api;

import java.nio.ByteBuffer;
import java.util.List;
import java.util.Objects;

/** Immutable attribute delta. Generation increases independently from geometry and scene revisions.
 * Null baseline lookup, application data or host response retains its previous publication. */
public record NativeLightingPublication(long generation,List<Instance> instances,List<MeshBaseline> baselines,
        float[] baselineLookup,ByteBuffer applicationData,NativeLightingHostResponse hostResponse) {
    /** Roles: receiver=1, shadow=2, bounce=4, cull receiver backfaces=8, double-sided shadow=16, dielectric boundary=32.
     * Dielectric boundary instances participate in optical queries and must carry a closed medium boundary. */
    public record Instance(long id,int roles,float visibility,float fog,float localScale,float skyScale,float localBias,float skyBias,
            float normalScrollU,float normalScrollV) {
        public static final int DIELECTRIC_BOUNDARY=32;
        /** Every triangle has opaque material, unit opacity and full vertex and texture alpha.
         * The publisher must clear this flag when a mesh or any of its materials loses that guarantee. */
        public static final int FULL_OPAQUE_COVERAGE=64;
        /** Static normal coordinates, including for hosts that do not supply a frame timeline. */
        public Instance(long id,int roles,float visibility,float fog,float localScale,float skyScale,float localBias,float skyBias){
            this(id,roles,visibility,fog,localScale,skyScale,localBias,skyBias,0,0);
        }
        public Instance {
            if(id<0||roles<0||roles>127)throw new IllegalArgumentException("Invalid instance identity or lighting roles");
            if((roles&(DIELECTRIC_BOUNDARY|FULL_OPAQUE_COVERAGE))==(DIELECTRIC_BOUNDARY|FULL_OPAQUE_COVERAGE))
                throw new IllegalArgumentException("A dielectric boundary cannot guarantee opaque coverage");
            for(float v:new float[]{visibility,fog})if(!Float.isFinite(v)||v<0||v>1)throw new IllegalArgumentException("Visibility and fog must be in [0,1]");
            for(float v:new float[]{localScale,skyScale,localBias,skyBias})if(!Float.isFinite(v))throw new IllegalArgumentException("Nonfinite baseline transform");
            normalScrollU=repeatRate(normalScrollU);
            normalScrollV=repeatRate(normalScrollV);
        }
        // Q8.16 lets the GPU evaluate a periodic offset exactly at whole seconds even on long-running timelines.
        private static float repeatRate(float rate){
            if(!Float.isFinite(rate)||Math.abs(rate)>128)throw new IllegalArgumentException("Normal scroll rate must be within +/-128 repeats per second");
            return Math.round(rate*65536f)/65536f;
        }
        /** Scrolls repeating normal maps in UV repeats per FrameClock second, rounded to 1/65536 repeat/s.
         * Zero leaves that axis stationary. Base color, geometry and medium membership remain fixed. */
        public Instance withNormalScroll(float u,float v){return new Instance(id,roles,visibility,fog,localScale,skyScale,localBias,skyBias,u,v);}
        public static Instance receiver(long id){return new Instance(id,23,1,0,1,1,0,0);}
        public static Instance shadowOnly(long id){return new Instance(id,22,1,0,1,1,0,0);}
    }
    /** Two normalized coordinates per mesh vertex; interpolation occurs before the lookup. */
    public record MeshBaseline(long meshId,float[] coordinates) {
        public MeshBaseline {
            if(meshId<0)throw new IllegalArgumentException("Negative mesh ID");coordinates=Objects.requireNonNull(coordinates).clone();
            if(coordinates.length%2!=0)throw new IllegalArgumentException("Baseline requires float2 per vertex");
            for(float v:coordinates)if(!Float.isFinite(v)||v<0||v>1)throw new IllegalArgumentException("Baseline coordinates must be in [0,1]");
        }
        @Override public float[] coordinates(){return coordinates.clone();}
    }
    public NativeLightingPublication {
        if(generation<=0)throw new IllegalArgumentException("Publication generation must be positive");
        instances=List.copyOf(instances);baselines=List.copyOf(baselines);
        if(baselineLookup!=null){baselineLookup=baselineLookup.clone();if(baselineLookup.length!=512)throw new IllegalArgumentException("Lookup requires 16x16 float2 values");
            for(float v:baselineLookup)if(!Float.isFinite(v)||v<0||v>1)throw new IllegalArgumentException("Baseline lookup values must be in [0,1]");}
        if(applicationData!=null){var source=applicationData.asReadOnlyBuffer();int bytes=source.remaining();
            if(bytes%4!=0||bytes>16*1024*1024)throw new IllegalArgumentException("Application data requires 4-byte alignment and at most 16 MiB");
            var copy=ByteBuffer.allocate(bytes);copy.put(source).flip();applicationData=copy.asReadOnlyBuffer();}
    }
    @Override public float[] baselineLookup(){return baselineLookup==null?null:baselineLookup.clone();}
    @Override public ByteBuffer applicationData(){return applicationData==null?null:applicationData.asReadOnlyBuffer();}
}
