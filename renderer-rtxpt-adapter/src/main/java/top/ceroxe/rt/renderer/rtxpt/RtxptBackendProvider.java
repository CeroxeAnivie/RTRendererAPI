package top.ceroxe.rt.renderer.rtxpt;

import java.util.Objects;
import top.ceroxe.rt.renderer.api.Renderer;
import top.ceroxe.rt.renderer.api.RendererConfig;
import top.ceroxe.rt.renderer.spi.RendererBackendProvider;

/** Provider for the original RTXPT execution chain and external API adapters. */
public final class RtxptBackendProvider implements RendererBackendProvider {
    /** Creates the RTXPT provider. */
    public RtxptBackendProvider() { }

    @Override
    public Descriptor descriptor() {
        return Descriptor.builder("rtxpt").priority(-100).build();
    }

    @Override
    public ProbeResult probe(RendererConfig config) {
        Objects.requireNonNull(config, "config");
        try {
            RtxptRuntime.binDirectory();
            return ProbeResult.compatible("NVIDIA RTXPT 1.9.0 D3D12 runtime is available");
        } catch (IllegalStateException failure) {
            return ProbeResult.unsupported(failure.getMessage());
        }
    }

    @Override
    public Renderer open(RendererConfig config) {
        return new RtxptRenderer(config);
    }
}
