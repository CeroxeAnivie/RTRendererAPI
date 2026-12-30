package top.ceroxe.rt.renderer.rtxpt;

import java.nio.ByteBuffer;
import java.nio.file.Path;

/** Runtime loading and the external adapter JNI boundary. */
final class RtxptNative {
    private static final int BRIDGE_ABI_VERSION = 14;
    private static boolean loaded;
    static synchronized boolean loaded(){return loaded;}
    static synchronized void load(){ load(RtxptRuntime.binDirectory()); }
    static synchronized void load(Path runtimeBin){
        if(loaded)return;
        var dll=runtimeBin.resolve("rtrenderer_rtxpt.dll");
        for(String dependency:new String[]{"NRD.dll","omm-lib.dll"})System.load(runtimeBin.resolve(dependency).toString());
        System.load(dll.toString());
        try{if(bridgeAbiVersion()!=BRIDGE_ABI_VERSION)throw new IllegalStateException("External RTXPT bridge ABI mismatch: "+dll);}
        catch(UnsatisfiedLinkError missing){throw new IllegalStateException("Missing RTXPT bridge ABI version entry: "+dll,missing);}
        loaded=true;
    }
    private static native int bridgeAbiVersion();
    static native String[] startupProgress();
    /** Test-only: fresh process, before creating any renderer; observes the public upstream progress API. */
    static native long[] progressWindowProof();
    static native long createSession(String runtime,String cacheRoot,String scene,int width,int height,boolean externalPresentation,boolean requiresStreamline,String[] options);
    static native void officialMode(long handle);
    static native long[] executionState(long handle);
    static native void diagnosticLevel(long handle,int level);
    static native long[] boundaryDiagnostics(long handle,long generation,long nextOrdinal);
    static native long boundaryDiagnosticCursor(long handle,long generation);
    static native void frameContext(long handle,long sequence,long revision);
    static native long[] acquireVisibleSurface(long handle,long sequence,long generation,int width,int height);
    static native boolean publishVisibleSurface(long handle,long identity,long ready,long sequence,long generation,int width,int height);
    static native boolean publishRasterReceivers(long handle,long identity,long ready,long sequence,long generation,int width,int height,long[] instanceIds);
    static native void abandonVisibleSurface(long handle,long identity,long ready,boolean signaled);
    static native void quarantineVisibleSurface(long handle,long identity,long ready);
    static native void uploadVisibleSurface(long handle,long sequence,long generation,int width,int height,float[] data);
    static native void invalidateVisibleSurface(long handle);
    static native void presentation(long handle,int maxBounces,int diffuseBounces,boolean reflex,int generatedFrames);
    static native long[] presentationState(long handle);
    static native void exposure(long handle,float compensation);
    static native float[] exposureState(long handle);
    static native void quality(long handle,int sampler,int samples,int candidates,int adaptiveQuality,float localRatio,int layers,int maxDepth,int nestedQuality,boolean halfPrecision,float lodBias,boolean bloom,float bloomRadius,float bloomIntensity,boolean toneMapping,int beautyTransport);
    static native float[] qualityState(long handle);
    static native void denoiser(long handle,boolean relax);
    static native int denoiserState(long handle);
    static native long[] renderingState(long handle);
    static native String frameStatistics(long handle);
    static native double[] meshResourceState(long handle,String mesh);
    static native long[] meshStorageRanges(long handle,String mesh);
    static native double[] instanceTransformState(long handle,String instance);
    static native long[] windowState(long handle);
    static native void overlayText(long handle,String text);
    static native void overlayChoices(long handle,String[] choices,int selected);
    static native int overlaySelection(long handle);
    static native void resourcesMemory(long handle,long revision,ByteBuffer packet);
    static native void loadScene(long handle,String path);
    static native void camera(long handle,String pose,float verticalFovRadians);
    static native void lightingPatch(long handle,long[] ids,float[] records,long[] removals,float[] sun,float[] sky);
    static native void sparseLighting(long handle,long[] ids,float[] records,long[] removals,boolean reset);
    static native long[] sparseLightingTelemetry(long handle);
    static native void nativeLighting(long handle,float[] parameters);
    static native void nativeLightingContainment(long handle,float[] parameters,String[] volumes);
    static native void nativeOpticalTriangleEmitters(long handle,float[] records,long[] volumes);
    static native void nativeLightingClock(long handle,long timeNanos,long deltaNanos);
    static native void nativeLightingEncoding(long handle,int encoding);
    static native void nativeLightingReconstruction(long handle,boolean enabled,boolean reset);
    static native void nativeLightingReconstructionScale(long handle,int divisor);
    static native long[] nativeLightingReconstructionState(long handle);
    static native void nativeLightingAttributeRows(long handle,long generation,String[] instances,float[] attributes,int count,
            float[] lookup,byte[] application);
    static native void nativeLightingApplicationPatch(long handle,long generation,int offset,byte[] data);
    static native void nativeLightingClearAttributes(long handle);
    static native void nativeLightingAttributeBatch(long handle,long revision,String[] names,float[][] baselines,int[][] colors);
    static native long[] nativeLightingTelemetry(long handle);
    // Frame-external owner inspection: keys built, policy reads, geometry checks,
    // policy reuse; layout builds, packed corners, instance writes, uploaded
    // attribute bytes, local geometry writes; migration bytes, table visits.
    static native long[] lightingMetadataWork(long handle);
    // Owner-thread contract inspection; never performs a GPU readback.
    static native double[] lightingMetadataState(long handle,String instanceName,String geometryName);
    static native double[] lightingSurfaceState(long handle,String geometryName,int primitive);
    static native long[] resourceWorkState(long handle);
    // Independent gauges: current owned input bytes, lifetime peak bytes, live
    // owned packets. Shared backing packets count once, not once per mesh.
    static native long[] meshInputRetentionState(long handle);
    // Resource create/reopen, structure create/reopen, pose packets/nodes, empty packets,
    // lean native-lighting frames, full native-lighting frame fallbacks, empty-scene frames.
    static native long[] commandWorkState(long handle);
    static native void nativeLightingCapture(long handle,String path,int signal);
    static native boolean nativeLightingCanPublish(long handle);
    static native long[] reserveLightingPacket(long handle,long sequence,long revision,long attributes,long time,long delta,
            int width,int height,int mask,int encoding,float maximumGi,boolean separateDiffuse,boolean orderedConsumer);
    static native void abortLightingOutput(long handle,long sequence);
    static native void prewarmDirectChannelMaximum(long handle);
    static native boolean nativeLightingConsumersRetired(long handle);
    static native long[] nativeLightingFrame(long handle);
    static native void nativeLightingRelease(long handle,int slot,long generation,long sequence,boolean imported);
    static native void resetHistory(long handle);
    static native int frame(long handle);
    static native long[] worldFrameWithField(long handle,long sequence,long revision,long resources,
            int width,int height,int lightingWidth,int lightingHeight,float[] projection,float[] origin,float[] fogColor,long[] draws,
            long fieldVersion,int x,int y,int z,int[] cells,int[] surfaceFrame,long[] brickVersions,int[][] bricks);
    static native void releaseWorldFrame(long handle,int slot,long generation,long sequence,boolean imported);
    static native long allocateMeshInputs(int[] sizes);
    static native ByteBuffer meshInputBuffer(long ticket,int index);
    static native void releaseMeshInputs(long ticket);
    static native void resourcesMemoryOwned(long handle,long revision,ByteBuffer packet,long ticket);
    static native boolean startResourcesOwned(long handle,ByteBuffer packet,long ticket);
    static native boolean startResources(long handle,ByteBuffer packet);
    static native void waitResources(long handle);
    static native void resize(long handle,int width,int height);
    static native void awaitIdle(long handle);
    static native long window(long handle);
    static native void title(long handle,String title);
    static native void capture(long handle,String path);
    static native void close(long handle);
}
