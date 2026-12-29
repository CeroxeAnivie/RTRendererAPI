package top.ceroxe.rt.renderer.rtxpt;

import java.util.Objects;
import java.util.Optional;
import top.ceroxe.rt.renderer.api.RenderFrameRequest;

/** D3D12 world rendering for an external host. Consumes the currently applied retained scene. */
public interface RtxptWorldAccess {
    /** An empty result means do not modify the host framebuffer or skip any original draw. */
    Optional<RtxptWorldFrameLease> submitWorld(RenderFrameRequest request, View view);

    /** Projection is column-major, Y up, reversed [0,1] Z; positions are relative to origin. */
    record View(int width, int height, long resourceGeneration, float[] viewProjection,
                float[] origin, float[] fogColor, long[] draws) {
        public View {
            if (width <= 0 || height <= 0 || width > 16384 || height > 16384 || resourceGeneration <= 0)
                throw new IllegalArgumentException("Invalid world extent or resource generation");
            viewProjection = vector(viewProjection, 16);
            origin = vector(origin, 3);
            fogColor = vector(fogColor, 4);
            draws = Objects.requireNonNull(draws).clone();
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
    }
}
