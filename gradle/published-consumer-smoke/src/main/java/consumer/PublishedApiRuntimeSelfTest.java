package consumer;

import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.DigestInputStream;
import java.security.MessageDigest;
import java.util.HexFormat;
import java.util.ServiceLoader;
import java.util.zip.ZipFile;
import top.ceroxe.rt.renderer.api.CameraState;
import top.ceroxe.rt.renderer.api.RenderFrameRequest;
import top.ceroxe.rt.renderer.rtxpt.RtxptBackendProvider;
import top.ceroxe.rt.renderer.rtxpt.RtxptRuntime;
import top.ceroxe.rt.renderer.spi.RendererBackendProvider;

/** Checks the published runtime closure without device initialization. */
public final class PublishedApiRuntimeSelfTest {
    private PublishedApiRuntimeSelfTest() { }

    public static void main(String[] args) throws Exception {
        var providers = ServiceLoader.load(RendererBackendProvider.class).stream().toList();
        if (providers.size() != 1 || providers.getFirst().type() != RtxptBackendProvider.class) {
            throw new AssertionError("Published provider closure is not RTXPT-only");
        }
        if (System.getProperty("top.ceroxe.rt.rtxpt.runtime") != null) {
            throw new AssertionError("Remove the external runtime override to test the published JAR");
        }
        var jar = Path.of(RtxptRuntime.class.getProtectionDomain().getCodeSource().getLocation().toURI());
        try (var zip = new ZipFile(jar.toFile())) {
            String prefix = "META-INF/native/windows-x86_64/";
            var archive = zip.getEntry(prefix + "rtxpt-runtime.zip");
            var digest = zip.getEntry(prefix + "rtxpt-runtime.sha256");
            if (archive == null || digest == null) throw new AssertionError("Missing embedded runtime");
            var hash = MessageDigest.getInstance("SHA-256");
            try (var input = new DigestInputStream(zip.getInputStream(archive), hash)) {
                input.transferTo(OutputStream.nullOutputStream());
            }
            try (var input = zip.getInputStream(digest)) {
                String expected = new String(input.readAllBytes(), StandardCharsets.US_ASCII).trim();
                if (!HexFormat.of().formatHex(hash.digest()).equals(expected)) {
                    throw new AssertionError("Embedded runtime digest mismatch");
                }
            }
        }

        // The application owns the JVM. Only the development bundle ships a separate host.
        var bin = RtxptRuntime.binDirectory();
        if (!Files.isRegularFile(bin.resolve("PrecompiledShaders/player-v1"))) {
            throw new AssertionError("Missing precompiled player runtime marker");
        }
        for (String file : new String[]{"rtrenderer_jvm_host.exe", "PrecompiledShaders/sources.tsv",
                "ShaderDynamic/Tools", "ShaderDynamic/Source"}) {
            if (Files.exists(bin.resolve(file))) throw new AssertionError("Development content in player runtime: " + file);
        }
        var camera = CameraState.lookAt(0, 0, 3, 0, 0, 0).build();
        if (RenderFrameRequest.builder(1, 64, 64, camera).build().width() != 64) {
            throw new AssertionError("Published frame contract failed");
        }
        Files.writeString(Path.of(args[0]), bin.toString());
        System.out.println("PUBLISHED_RUNTIME PASS provider=RTXPT hashVerified=true playerRuntime=true noGpu=true");
    }
}
