package consumer;
import top.ceroxe.rt.renderer.api.*;
import top.ceroxe.rt.renderer.rtxpt.*;
/** Renders a retained triangle using only the published API and provider. */
public final class PublishedRendererConsumer {
    private PublishedRendererConsumer() { }

    public static void main(String[] args) {
        try (var renderer = Renderer.open(RendererConfig.presentation())) {
            var scene = SceneTransaction.builder(1).resetScene()
                    .upsert(MaterialAsset.builder(1).emissive(new Rgb(1, 0, 0)).doubleSided(true).build())
                    .upsert(MeshAsset.builder(1, new float[]{-1, -1, 0, 1, -1, 0, 0, 1, 0},
                            new int[]{0, 1, 2}, new long[]{1}).build())
                    .upsert(SceneInstance.builder(1, 1).build()).build();
            if (renderer.apply(scene).acceptedSceneRevision() != 1) {
                throw new AssertionError("Published renderer did not accept the scene");
            }
            var camera = CameraState.lookAt(0, 0, 3, 0, 0, 0).build();
            var frame = renderer.submit(RenderFrameRequest.builder(1, 320, 320, camera)
                    .minimumSceneRevision(1).build());
            var access = renderer.extension(RtxptAccess.class).orElseThrow();
            access.awaitIdle();
            if (frame.frameSequence() != 1 || frame.scheduledSceneRevision() != 1
                    || access.executionState().officialPipelineFrames() < 1) {
                throw new AssertionError("Published renderer did not execute the requested frame");
            }
        }
        System.out.println("PUBLISHED_RENDERER PASS provider=RTXPT renderedSceneRevision=1 frame=1");
    }
}
