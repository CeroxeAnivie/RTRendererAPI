package top.ceroxe.rt.renderer.rtxpt;

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;

/** Replays single, scattered and multi-dispatch light updates through the production bridge. */
public final class RtxptSparseRegionScatterNativeSelfTest {
    private static final int SOURCES = 2048, SIZE = 64, STRIDE = 24;
    private static final long[] EMPTY = {};

    public static void main(String[] args) throws Exception {
        Path out = Path.of(args[0]);
        Files.createDirectories(out);
        Path runtime = Path.of(System.getProperty("top.ceroxe.rt.rtxpt.runtime"));
        RtxptNative.load(runtime);
        long handle = RtxptNative.createSession(runtime.toString(), null, null, SIZE, SIZE, true, true,
                new String[]{"--nonInteractive=true", "--stopAnimations=true"});
        try (var csv = Files.newBufferedWriter(out.resolve("frames.csv"))) {
            RtxptNative.diagnosticLevel(handle, 2);
            var monitor = RtxptDiagnostics.nativeMonitor(handle);
            RtxptNative.nativeLighting(handle, RtxptProductionProof.parameters(SIZE, SIZE));
            RtxptNative.resourcesMemory(handle, 1, RtxptProductionProof.packet(true, false));
            RtxptProductionProof.attributes(handle, 1);
            csv.write("frame,changed,regionRows,uploadNs,patchAndFrameNs,indexBytes\n");
            long previousBytes = 0, maxRows = 0;
            byte[] previousImage = null;
            int changedImages = 0;
            for (int frame = 0; frame <= 24; ++frame) {
                int count = frame == 0 || frame % 6 == 0 ? SOURCES : frame % 6 == 1 ? 1 : 384;
                long[] ids = new long[count];
                float[] rows = new float[count * STRIDE];
                for (int i = 0; i < count; ++i) {
                    // A fixed permutation interleaves nearby treelets. Source zero lights the visible receiver.
                    int slot = (i * 733) % SOURCES;
                    ids[i] = slot + 1;
                    int j = i * STRIDE;
                    int offset = ((frame & 1) == 0 ? 0 : 9);
                    rows[j] = slot == 0 ? 0 : (slot % 32) * 10 + offset + 30;
                    rows[j + 1] = slot == 0 ? 0 : ((slot / 32) % 16) * 10;
                    rows[j + 2] = slot == 0 ? -1 : (slot / 512) * 10 - 20;
                    rows[j + 6] = -1; rows[j + 7] = 12;
                    rows[j + 8] = (frame & 1) == 0 ? 1 : .125f;
                    rows[j + 9] = .25f; rows[j + 10] = (frame & 1) == 0 ? .125f : 1;
                    rows[j + 11] = 4; rows[j + 15] = 1; rows[j + 16] = 1; rows[j + 17] = -1;
                    rows[j + 19] = 2; rows[j + 20] = 1; rows[j + 23] = 3;
                }
                long start = System.nanoTime();
                RtxptNative.sparseLighting(handle, ids, rows, EMPTY, frame == 0);
                RtxptProductionProof.render(handle, 1, SIZE, SIZE, 1);
                long end = System.nanoTime();
                var events = monitor.poll().events();
                var upload = events.stream().filter(e -> e.stage().equals("SparseUpload") && e.inclusiveNanos() > 0)
                        .findFirst().orElseThrow(() -> new AssertionError("Missing sparse upload timing"));
                long bytes = RtxptNative.sparseLightingTelemetry(handle)[6];
                csv.write(frame + "," + count + "," + upload.tasks() + "," + upload.inclusiveNanos() + "," + (end-start) + "," + (bytes-previousBytes) + "\n");
                csv.flush();
                if (frame > 0) maxRows = Math.max(maxRows, upload.tasks());
                previousBytes = bytes;
                Path image = out.resolve("direct-" + frame + ".pfm");
                RtxptNative.nativeLightingCapture(handle, image.toString(), 0);
                byte[] pixels = Files.readAllBytes(image);
                if (previousImage != null && !Arrays.equals(previousImage, pixels)) ++changedImages;
                previousImage = pixels;
            }
            if (maxRows < 512 || changedImages == 0) throw new AssertionError("rows=" + maxRows + ", changedImages=" + changedImages);
            System.out.println("PASS changedImages=" + changedImages + " maxRegionalRows=" + maxRows);
        } finally {
            RtxptNative.close(handle);
        }
    }
}
