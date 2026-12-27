package top.ceroxe.rt.renderer.rtxpt;

import java.util.Optional;

/** Optional owner-thread renderer extension for D3D12 shared receiver hints.
 * The portable CPU snapshot remains available through NativeLightingControl. */
public interface RtxptVisibleSurfaceAccess {
    /** Borrows a slot without waiting for GPU completion. Neither handle is caller-owned.
     * Return the exact object once by publication or abandonment. */
    Optional<VisibleSurfaceShadowTarget> acquireVisibleSurfaceShadowTarget(long sequence, long viewportGeneration,
            int viewportWidth, int viewportHeight, int gridWidth, int gridHeight);
    /** Attach to the exact frame after queuing the shared fence signal. */
    void publishVisibleSurfaceShadowTarget(VisibleSurfaceShadowTarget target);
    /** Direct receiver ABI: (-distance, one-based draw row, primitive, signed axis).
     * Rows map to the same frame's authoritative opaque instance IDs, zero for unknown.
     * Implementations without this capability may only consume positive-distance hints. */
    default void publishRasterReceivers(VisibleSurfaceShadowTarget target,long[] instanceIds){
        throw new UnsupportedOperationException("Raster primitive ownership is unavailable");
    }
    /** Return an unused slot. False is only legal if no GL acquire/write was queued. */
    void abandonVisibleSurfaceShadowTarget(VisibleSurfaceShadowTarget target, boolean signaled);
    /** Retire without reusing or waiting on a slot with uncertain GL ownership. */
    void quarantineVisibleSurfaceShadowTarget(VisibleSurfaceShadowTarget target);
}
