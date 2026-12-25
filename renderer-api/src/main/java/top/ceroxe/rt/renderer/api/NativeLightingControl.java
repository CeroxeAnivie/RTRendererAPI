package top.ceroxe.rt.renderer.api;

/** Owner-thread controls for the independent deterministic lighting execution plan. */
public interface NativeLightingControl {
    NativeLightingPlan nativeLightingPlan();
    /** Reconfigure at a frame boundary, after validating the complete requested plan. */
    void nativeLightingPlan(NativeLightingPlan plan);
    /** Validate and accept one immutable attribute delta; it becomes GPU-visible at the next submit. */
    void publishLightingAttributes(NativeLightingPublication publication);
    /**
     * Replaces the CPU-visible raster surface snapshot used to seed native shadow receivers.
     * The provider must accept only data matching the exact submitted frame sequence and current
     * viewport generation. Every invocation first invalidates the previous snapshot; if validation,
     * matching, or upload fails, no prior snapshot may remain usable. This input is independent of
     * the coarse native-lighting grid and is not implicitly retained across frame generations.
     *
     * @param input validated, versioned tightly packed per-pixel data
     */
    default void writeVisibleSurfaceShadow(VisibleSurfaceShadowInput input) {
        throw new UnsupportedOperationException("Visible-surface receiver input is not supported by this provider");
    }
    /** Explicitly discards any pending CPU-visible surface snapshot. */
    default void clearVisibleSurfaceShadow() { }
    /** Patch an existing application byte range; capacity stays fixed and generations share the publication timeline. */
    void patchLightingApplicationData(NativeLightingApplicationPatch patch);
    /** Reconstruct the diffuse GI radiance at the lighting-grid extent. Gain and
     * host base color never enter RR. NONE selects the deterministic raw path.
     * DLSS_RR requires {@link NativeLightingPlan.DiffuseOutput#MATERIAL_APPLIED}. */
    void lightingReconstruction(NativeLightingReconstruction value);
    /** GI-only RR evaluation divisor, 1 or 2 per axis. Default 1 preserves the
     * lighting-grid evaluation. Direct gain and both published HDR extents stay
     * at the plan extent. Divisor 2 trades GI reconstruction detail for cost. */
    void lightingReconstructionScale(int divisor);
    /** Explicitly reset layer history after a discontinuity not described by scene or camera updates. */
    void resetLightingReconstruction();
    record ReconstructionState(NativeLightingReconstruction requested,NativeLightingReconstruction actual,int width,int height,
            long evaluatedFrames,long historyResets,boolean guidesValid) { }
    ReconstructionState lightingReconstruction();
    record Execution(boolean active,int gridWidth,int gridHeight,int actualSignalMask,
            long lightingFrames,long fullBeautyFrames,long attributeUploads,long attributeGeneration) { }
    Execution nativeLightingExecution();
    /** Acquire the latest unleased packet, empty before output or after it was acquired. */
    java.util.Optional<LightingFrameLease> acquireLightingFrame();
    /** Submit a frame and give the listener its exact external output lease once. On a warm,
     * matching layout the callback can run before native rendering finishes, allowing another
     * thread to enqueue GPU work waiting on the lease's ready fence. The listener must transfer
     * or return the lease and must not wait for submit to finish in the callback. A deferred
     * attempt never invokes the listener. Only a successful return commits the frame for display:
     * on failure queued consumers are unblocked, their results must be discarded and their
     * leases must still be returned. Cold or changed layouts deliver the lease after rendering. */
    default Renderer.FrameSubmissionAttempt trySubmitLighting(RenderFrameRequest frame,
            java.util.function.Consumer<LightingFrameLease> output) {
        return trySubmitLighting(frame,ConsumerScheduling.INDEPENDENT,output);
    }

    enum ConsumerScheduling {
        INDEPENDENT,
        /** The consumer enqueues each frame's reads and completion without depending on a later frame. */
        ORDERED
    }

    /** Same lease and deferral contract as the two-argument overload. With ORDERED the producer
     * may schedule GPU work behind the previous returned lease's completion instead of competing
     * with its reader. No CPU completion wait is introduced. Consumers that batch reads across
     * frames or share packets with independent queues should use INDEPENDENT (the default). */
    Renderer.FrameSubmissionAttempt trySubmitLighting(RenderFrameRequest frame, ConsumerScheduling scheduling,
            java.util.function.Consumer<LightingFrameLease> output);
}
