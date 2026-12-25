package top.ceroxe.rt.renderer.api;

import java.util.Arrays;
import java.util.Objects;

/**
 * Versioned CPU snapshot of the raster-visible surface for one exact frame and viewport generation.
 * Data is tightly packed in row-major order using the declared origin; optional identity arrays
 * contain one value per pixel, and barycentrics contain three consecutive values per pixel (u, v, w).
 * A compact receiver mask distinguishes background pixels from valid depth values (including zero).
 *
 * <p>This value intentionally uses primitive arrays rather than one Java object per pixel. The
 * constructor takes defensive copies, so callers may reuse their upload buffers after construction.</p>
 */
public final class VisibleSurfaceShadowInput {
    /** Current public contract version. Increment only for an incompatible layout change. */
    public static final int CONTRACT_VERSION = 1;

    /** Raster row zero location in the supplied arrays. */
    public enum Origin { TOP_LEFT, BOTTOM_LEFT }

    /** Interpretation of each float in the depth array. */
    public enum DepthFormat {
        /** Positive distance from the camera along its normalized view ray, in world units. */
        LINEAR_CAMERA_DISTANCE,
        /** Hardware depth in [0,1]. */
        ZERO_TO_ONE,
        /** Hardware depth in [-1,1]. */
        NEGATIVE_ONE_TO_ONE
    }

    private final int contractVersion;
    private final long frameSequence;
    private final long viewportGeneration;
    private final int width;
    private final int height;
    private final Origin origin;
    private final DepthFormat depthFormat;
    private final byte[] receiverMask;
    private final float[] depth;
    private final long[] instanceIds;
    private final int[] geometryIds;
    private final int[] primitiveIds;
    private final float[] barycentrics;
    private final int[] materialIds;

    /**
     * Creates a validated snapshot. Optional arrays may be null; present identity values must be
     * non-negative. Missing identity data is represented by a null whole plane, never a per-pixel
     * sentinel. For each valid barycentric triplet, values are finite and in [0,1]; consumers may
     * renormalize small rasterization error before interpolation.
     */
    public VisibleSurfaceShadowInput(int contractVersion, long frameSequence, long viewportGeneration,
            int width, int height, Origin origin, DepthFormat depthFormat, byte[] receiverMask, float[] depth,
            long[] instanceIds, int[] geometryIds, int[] primitiveIds, float[] barycentrics,
            int[] materialIds) {
        if (contractVersion != CONTRACT_VERSION) throw new IllegalArgumentException("Unsupported visible-surface contract version");
        if (frameSequence < 0 || viewportGeneration <= 0) throw new IllegalArgumentException("Invalid frame or viewport generation");
        if (width <= 0 || height <= 0 || (long) width * height > Integer.MAX_VALUE)
            throw new IllegalArgumentException("Viewport extent must be positive and addressable");
        this.contractVersion = contractVersion;
        this.frameSequence = frameSequence;
        this.viewportGeneration = viewportGeneration;
        this.width = width;
        this.height = height;
        this.origin = Objects.requireNonNull(origin, "origin");
        this.depthFormat = Objects.requireNonNull(depthFormat, "depthFormat");
        int pixels = width * height;
        this.receiverMask = Objects.requireNonNull(receiverMask, "receiverMask").clone();
        if (this.receiverMask.length != pixels) throw new IllegalArgumentException("Receiver mask requires one byte per viewport pixel");
        for (byte value : this.receiverMask) if (value != 0 && value != 1)
            throw new IllegalArgumentException("Receiver mask values must be 0 or 1");
        this.depth = Objects.requireNonNull(depth, "depth").clone();
        if (this.depth.length != pixels) throw new IllegalArgumentException("Depth requires one float per viewport pixel");
        for (float value : this.depth) {
            if (!Float.isFinite(value)) throw new IllegalArgumentException("Depth values must be finite");
            if (depthFormat == DepthFormat.LINEAR_CAMERA_DISTANCE && value < 0)
                throw new IllegalArgumentException("Linear camera distance must not be negative");
            if (depthFormat == DepthFormat.ZERO_TO_ONE && (value < 0 || value > 1))
                throw new IllegalArgumentException("Zero-to-one depth must be in [0,1]");
            if (depthFormat == DepthFormat.NEGATIVE_ONE_TO_ONE && (value < -1 || value > 1))
                throw new IllegalArgumentException("Negative-one-to-one depth must be in [-1,1]");
        }
        this.instanceIds = copyIds(instanceIds, pixels, "instanceIds");
        this.geometryIds = copyIds(geometryIds, pixels, "geometryIds");
        this.primitiveIds = copyIds(primitiveIds, pixels, "primitiveIds");
        this.materialIds = copyIds(materialIds, pixels, "materialIds");
        if (barycentrics == null) {
            this.barycentrics = null;
        } else {
            if (barycentrics.length != Math.multiplyExact(pixels, 3))
                throw new IllegalArgumentException("Barycentrics require three floats per viewport pixel");
            this.barycentrics = barycentrics.clone();
            for (float value : this.barycentrics) {
                if (!Float.isFinite(value) || value < 0 || value > 1)
                    throw new IllegalArgumentException("Barycentrics must be finite and in [0,1]");
            }
            for (int pixel=0;pixel<pixels;pixel++) if(this.receiverMask[pixel]!=0){
                int base=pixel*3;float sum=this.barycentrics[base]+this.barycentrics[base+1]+this.barycentrics[base+2];
                if(Math.abs(sum-1f)>.05f)throw new IllegalArgumentException("Valid receiver barycentrics must sum to one within raster error");
            }
        }
    }

    private static long[] copyIds(long[] values, int pixels, String name) {
        if (values == null) return null;
        if (values.length != pixels) throw new IllegalArgumentException(name + " requires one value per viewport pixel");
        long[] copy = values.clone();
        if (Arrays.stream(copy).anyMatch(value -> value < 0)) throw new IllegalArgumentException(name + " must be non-negative");
        return copy;
    }

    private static int[] copyIds(int[] values, int pixels, String name) {
        if (values == null) return null;
        if (values.length != pixels) throw new IllegalArgumentException(name + " requires one value per viewport pixel");
        int[] copy = values.clone();
        if (Arrays.stream(copy).anyMatch(value -> value < 0)) throw new IllegalArgumentException(name + " must be non-negative");
        return copy;
    }

    /** @return version of this binary layout */
    public int contractVersion() { return contractVersion; }
    /** @return exact target frame sequence */
    public long frameSequence() { return frameSequence; }
    /** @return exact target viewport generation */
    public long viewportGeneration() { return viewportGeneration; }
    /** @return viewport width in pixels */
    public int width() { return width; }
    /** @return viewport height in pixels */
    public int height() { return height; }
    /** @return declared row-zero origin */
    public Origin origin() { return origin; }
    /** @return declared depth interpretation */
    public DepthFormat depthFormat() { return depthFormat; }
    /** @return defensive copy of the 0/1 receiver mask */
    public byte[] receiverMask() { return receiverMask.clone(); }
    /** @return defensive copy of packed depth, one float per pixel */
    public float[] depth() { return depth.clone(); }
    /** @return defensive copy of optional 64-bit instance IDs, or null */
    public long[] instanceIds() { return instanceIds == null ? null : instanceIds.clone(); }
    /** @return defensive copy of optional geometry IDs, or null */
    public int[] geometryIds() { return geometryIds == null ? null : geometryIds.clone(); }
    /** @return defensive copy of optional primitive IDs, or null */
    public int[] primitiveIds() { return primitiveIds == null ? null : primitiveIds.clone(); }
    /** @return defensive copy of optional packed float3 barycentrics, or null */
    public float[] barycentrics() { return barycentrics == null ? null : barycentrics.clone(); }
    /** @return defensive copy of optional material IDs, or null */
    public int[] materialIds() { return materialIds == null ? null : materialIds.clone(); }
}
