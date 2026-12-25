package top.ceroxe.rt.renderer.rtxpt;

/** A borrowed D3D12 RGBA32_FLOAT surface and shared fence for one exact lighting frame.
 * Row zero is the viewport top. Store positive normalized-ray distance in R and an
 * optional world-space geometric plane normal in GBA. Zero R means no hint.
 * This is a traversal hint only; it cannot replace native hit or material identity.
 */
public record VisibleSurfaceShadowTarget(long identity, long adapterLuid, long memoryHandle, long allocationBytes,
        long fenceHandle, long readyValue, long frameSequence, long viewportGeneration,
        int viewportWidth, int viewportHeight, int gridWidth, int gridHeight) {
    public VisibleSurfaceShadowTarget {
        if (identity <= 0 || memoryHandle == 0 || fenceHandle == 0 || readyValue <= 0 || (readyValue & 1) == 0
                || frameSequence < 0 || viewportGeneration <= 0 || viewportWidth <= 0 || viewportHeight <= 0
                || gridWidth <= 0 || gridHeight <= 0 || gridWidth > viewportWidth || gridHeight > viewportHeight
                || viewportWidth > 16384 || viewportHeight > 16384 || allocationBytes < 16L * gridWidth * gridHeight)
            throw new IllegalArgumentException("Invalid shared visible-surface target");
    }

    /** Native has completed reading the preceding reservation at this value. */
    public long acquireValue() { return readyValue - 1; }
}
