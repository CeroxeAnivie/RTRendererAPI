package top.ceroxe.rt.renderer.rtxpt;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Locale;
import java.util.Set;

/** Paths needed to launch a consumer beside the unmodified upstream runtime. */
public final class RtxptRuntime {
    private RtxptRuntime() { }

    /**
     * Returns the verified native runtime bin directory. A packaged runtime is
     * extracted once; developers can explicitly set {@code top.ceroxe.rt.rtxpt.runtime}.
     * This method does not initialize a device or start a renderer.
     * @return absolute runtime bin directory, with official Assets beside it
     */
    public static Path binDirectory() {
        return binDirectory(null);
    }

    /**
     * Returns the verified native runtime bin directory, using a consumer-owned
     * cache root for the packaged runtime. The {@code top.ceroxe.rt.rtxpt.runtime}
     * override takes precedence when set.
     *
     * @param cacheRoot packaged runtime cache root, or {@code null} to use the default
     * @return absolute runtime bin directory, with official Assets beside it
     */
    public static Path binDirectory(Path cacheRoot) {
        if (!System.getProperty("os.name", "").toLowerCase(Locale.ROOT).startsWith("windows")
                || !Set.of("amd64", "x86_64").contains(System.getProperty("os.arch", "").toLowerCase(Locale.ROOT))) {
            throw new IllegalStateException("RTXPT requires Windows x86-64");
        }
        String override = System.getProperty("top.ceroxe.rt.rtxpt.runtime");
        if (override == null) return RtxptRuntimeBundle.extract(cacheRoot);
        Path bin = Path.of(override).toAbsolutePath().normalize();
        try {
            RtxptRuntimeBundle.verifyBin(bin);
            if (!Files.isDirectory(bin.resolve("../Assets").normalize()))
                throw new IOException("Missing official RTXPT Assets beside runtime bin");
            if (!Files.isDirectory(bin.resolve("../Assets/EnvironmentMaps").normalize()))
                throw new IOException("Missing RTXPT EnvironmentMaps directory (it may be empty)");
        } catch (IOException failure) {
            throw new IllegalStateException("RTXPT runtime is incomplete: " + bin, failure);
        }
        return bin;
    }

    /**
     * Returns the JNI Invocation host executable used as the consumer's process.
     * @return absolute executable path
     * @throws IllegalStateException if the consumer installed the player-only runtime without development tools
     */
    public static Path jvmHostExecutable() {
        Path host = binDirectory().resolve("rtrenderer_jvm_host.exe");
        if (!Files.isRegularFile(host)) throw new IllegalStateException("The player runtime does not include the development JVM host");
        return host;
    }
}
