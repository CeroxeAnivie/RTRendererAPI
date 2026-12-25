package top.ceroxe.rt.renderer.rtxpt;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.Set;
import top.ceroxe.rt.renderer.api.*;

/** Streaming a remote mesh must preserve live geometry slots and the visible hit. */
public final class RtxptGeometryPlacementNativeSelfTest {
    private static final int SIZE = 64;

    private static void add(SceneTransaction.Builder tx, int id) {
        float x = id == 1 ? 0 : id * 3;
        tx.upsert(MeshAsset.builder(id, new float[]{x-1,-1,0, x+1,-1,0, x,1,0},
                new int[]{0,1,2}, new long[]{1}).normals(new float[]{0,0,1, 0,0,1, 0,0,1}).build());
        tx.upsert(SceneInstance.builder(id,id).build());
    }

    public static void main(String[] args) throws Exception {
        Path output = Files.createDirectories(Path.of(args[0]));
        int resident = args.length > 1 ? Integer.parseInt(args[1]) : 1024;
        if (resident <= 0 || resident % 1024 != 0) throw new IllegalArgumentException("Expected a native capacity boundary");
        var plan = new NativeLightingPlan(SIZE,SIZE,Set.of(NativeLightingPlan.Signal.NORMAL_DISTANCE),
                0,6,0,NativeLightingStyle.defaults());
        try (var renderer = RtxptRenderers.openNativeLighting(plan)) {
            var access = renderer.extension(RtxptAccess.class).orElseThrow();
            var lighting = renderer.extension(NativeLightingControl.class).orElseThrow();
            access.diagnosticLevel(RtxptDiagnostics.Level.DEEP);
            var camera = CameraState.lookAt(0,0,3,0,0,0).build();
            var handle = RtxptRenderer.class.getDeclaredField("handle");
            handle.setAccessible(true);
            byte[] baseline = null;
            RtxptDiagnostics.NativeMonitor monitor = null;
            int exercised = 0;
            long growthVisits = -1, growthLayouts = -1;
            long[] previousWork = null;
            for (int frame = 1; frame <= 14; frame++) {
                var tx = SceneTransaction.builder(frame);
                if (frame == 1) {
                    tx.resetScene().upsert(MaterialAsset.builder(1).doubleSided(true).build());
                    for (int id = 1; id <= resident; id++) add(tx,id);
                } else if (frame == 12) {
                    int id=resident+100;
                    float x=id*3;
                    tx.upsert(MaterialAsset.builder(2).doubleSided(true).build());
                    tx.upsert(MeshAsset.builder(id,new float[]{x-1,-1,0,x+1,-1,0,x,1,0,x+2,1,0},
                            new int[]{0,1,2,1,3,2},new long[]{1,2}).normals(new float[]{0,0,1,0,0,1,0,0,1,0,0,1}).build());
                    tx.upsert(SceneInstance.builder(id,id).build());
                } else if (frame == 13) {
                    // Removing a one-group owner swaps in the final two-group
                    // owner. Every following geometry-instance prefix changes.
                    tx.removeInstance(2);
                } else if (frame == 14) {
                    tx.removeInstance(resident+100).removeMesh(resident+100);
                    tx.upsert(SceneInstance.builder(2,2).build());
                } else if (frame == 10 || frame == 11) {
                    for (int i=0; i<16; i++) {
                        int id=2+i*(resident/16);
                        if(frame==10) tx.removeInstance(id);
                        else tx.upsert(SceneInstance.builder(id,id).build());
                    }
                } else if ((frame & 1) == 0) add(tx,resident+frame);
                else tx.removeInstance(resident+frame-1).removeMesh(resident+frame-1);
                renderer.apply(tx.build());
                renderer.submit(RenderFrameRequest.builder(frame,SIZE,SIZE,camera).minimumSceneRevision(frame).build());
                access.awaitIdle();
                try (var result = lighting.acquireLightingFrame().orElseThrow()) {
                    if (result.frame().sequence() != frame) throw new AssertionError("Stale frame " + frame);
                }
                if (monitor == null) monitor = access.nativeDiagnosticMonitor();
                var snapshot = monitor.poll();
                if (snapshot.lostEvents() != 0) throw new AssertionError("Missing native row diagnostics");
                var work = RtxptNative.lightingMetadataWork(handle.getLong(renderer));
                if (frame == 2) {
                    boolean grew = snapshot.events().stream().anyMatch(e -> e.stage().equals("SceneTopologyFallback"));
                    if (!grew) throw new AssertionError("Capacity boundary did not exercise native table growth");
                    growthLayouts = work[4] - previousWork[4];
                    growthVisits = work[10] - previousWork[10];
                    var lightingScopes = snapshot.events().stream().filter(e -> e.stage().equals("LightingResourceUpdates"))
                            .map(RtxptDiagnostics.NativeEvent::scopeId).collect(java.util.stream.Collectors.toSet());
                    long indexNs = snapshot.events().stream().filter(e -> e.stage().equals("ResourceIndex") && lightingScopes.contains(e.parentScopeId()))
                            .mapToLong(RtxptDiagnostics.NativeEvent::inclusiveNanos).sum();
                    System.out.println("GROWTH receiverVisits="+growthVisits+", layoutBuilds="+growthLayouts+", instanceWrites="+(work[6]-previousWork[6])+", lightingIndexNs="+indexNs);
                }
                previousWork = work;
                if(frame==10||frame==11){
                    var publication=snapshot.events().stream().filter(e -> e.stage().equals("SceneInstanceRows"))
                            .mapToLong(RtxptDiagnostics.NativeEvent::items).max().orElseThrow();
                    System.out.println("Instance rows written after 16 dispersed edits: "+publication);
                    if(publication>32)throw new AssertionError("Dispersed streaming edits republished "+publication+" instance rows");
                    long examined=snapshot.events().stream().filter(e -> e.stage().equals("SceneInstanceRows"))
                            .mapToLong(RtxptDiagnostics.NativeEvent::tasks).max().orElseThrow();
                    if(examined>32)throw new AssertionError("Dispersed streaming edits examined "+examined+" instance rows");
                }
                for (var event : snapshot.events()) {
                    if (frame == 1 || frame >= 10 || !event.stage().equals("SceneGeometryRows")) continue;
                    exercised++;
                    if (event.tasks() > 4) throw new AssertionError("Examined " + event.tasks() + " rows at frame " + frame);
                    if (event.items() > 2) throw new AssertionError("Changed " + event.items() + " rows at frame " + frame);
                }
                var file = output.resolve("normal-distance-"+frame+".pfm");
                RtxptNative.nativeLightingCapture(handle.getLong(renderer),file.toAbsolutePath().toString(),2);
                byte[] pixels = Files.readAllBytes(file);
                if (baseline == null) {
                    int start = 0;
                    for (int line=0; line<3; line++) while (pixels[start++] != '\n') {}
                    float z = ByteBuffer.wrap(pixels).order(ByteOrder.LITTLE_ENDIAN)
                            .getFloat(start+((SIZE-1-SIZE/2)*SIZE+SIZE/2)*12+8);
                    if (Math.abs(z-1) > .001 || !Float.isFinite(z)) throw new AssertionError("Missing foreground hit");
                    baseline = pixels;
                } else if (!Arrays.equals(baseline,pixels)) throw new AssertionError("Streaming changed visible geometry");
            }
            if (exercised < 7) throw new AssertionError("Topology changes exercised: " + exercised);
            if (growthLayouts != 0 || growthVisits < 1 || growthVisits > 4)
                throw new AssertionError("Receiver index rebuilt across capacity growth: layouts="+growthLayouts+", visits="+growthVisits);
            System.out.println("GEOMETRY_PLACEMENT PASS: checks="+exercised+", resident="+resident+", examinedRows<=4, changedRows<=2, mixedGeometryPrefixes=true, identicalPixels=true");
        }
    }
}
