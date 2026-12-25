package top.ceroxe.rt.renderer.rtxpt;

import java.util.Arrays;
import java.util.Set;
import top.ceroxe.rt.renderer.api.*;

/** Verifies plan, JNI request and frame-specific diffuse semantics without loading the native runtime. */
public final class RtxptNativeLightingDiffuseContractSelfTest {
    private static final NativeLightingPlan.DiffuseOutput SEPARATE = NativeLightingPlan.DiffuseOutput.MATERIAL_INDEPENDENT;
    private static final NativeLightingPlan.DiffuseOutput DEFAULT = NativeLightingPlan.DiffuseOutput.MATERIAL_APPLIED;

    public static void main(String[] arguments) {
        var diffuse = NativeLightingPlan.Signal.INDIRECT_DIFFUSE;
        var direct = NativeLightingPlan.Signal.DIRECT_GAIN;
        var plan = new NativeLightingPlan(48,32,Set.of(diffuse,direct),0,1,0,NativeLightingStyle.defaults());
        require(plan.diffuseOutput() == DEFAULT, "Existing plans must use material-applied radiance");
        var separate = plan.withDiffuseOutput(SEPARATE);
        require(separate.withEncoding(NativeLightingPlan.Encoding.COMPACT_RESPONSE_UNORM8)
                .withDirectAlphaMode(NativeLightingPlan.DirectAlphaMode.RECONSTRUCTION_COVERAGE_V1)
                .withSunAngularRadius(.01f).withSurfaceWetness(.5f).withSkyOcclusion(.5f,4)
                .withWetFilmRoughnessResponse(0,1,.5f).diffuseOutput() == SEPARATE, "Plan copies must retain the diffuse contract");
        require(separate.withDiffuseOutput(DEFAULT).equals(plan), "Returning to the default must restore the original contract");
        var request = RenderFrameRequest.builder(1,48,32,CameraState.lookAt(0,1,2,0,0,0).build()).build();
        var defaultWords = RtxptNativeLightingParameters.pack(plan,request);
        var coverage=plan.withDirectAlphaMode(NativeLightingPlan.DirectAlphaMode.RECONSTRUCTION_COVERAGE_V1);
        var sparse=coverage.withDirectAlphaMode(NativeLightingPlan.DirectAlphaMode.RECONSTRUCTION_COVERAGE_WITH_SPARSE_VISIBILITY);
        var coverageWords=RtxptNativeLightingParameters.pack(coverage,request);
        var sparseWords=RtxptNativeLightingParameters.pack(sparse,request);
        require(((int)defaultWords[71]&6)==0 && ((int)coverageWords[71]&6)==2
            && (int)sparseWords[71]==((int)coverageWords[71]|4), "Sparse direct visibility must be an explicit coverage opt-in");
        sparseWords[71]=coverageWords[71];
        require(Arrays.equals(sparseWords,coverageWords), "Visibility reuse must not alter optical or source parameters");
        var optInWords = RtxptNativeLightingParameters.pack(separate,request);
        require(defaultWords.length == 98 && optInWords.length == 99 && optInWords[98] == 1
            && Arrays.equals(defaultWords,Arrays.copyOf(optInWords,98)), "Opt-in must leave the legacy parameter words intact");
        reject(IllegalArgumentException.class, () -> NativeLightingPlan.defaults(48,32).withDiffuseOutput(SEPARATE));
        var guided=new NativeLightingPlan(48,32,Set.of(direct,diffuse,NativeLightingPlan.Signal.NORMAL_DISTANCE),
                2,6,.35f,NativeLightingStyle.defaults()).withDiffuseOutput(SEPARATE);
        var guidedWords=RtxptNativeLightingParameters.pack(guided,request);
        require(guidedWords[43]==2&&guidedWords[98]==1,"Guided bounce must preserve the primary's unit-albedo contract");
        reject(IllegalArgumentException.class,()->RtxptRenderer.validateDiffuseReconstruction(guided,NativeLightingReconstruction.DLSS_RR));
        reject(IllegalArgumentException.class, () -> new NativeLightingPlan(48,32,Set.of(direct),0,1,0,
            NativeLightingStyle.defaults()).withDiffuseOutput(SEPARATE));
        RtxptRenderer.validateDiffuseReconstruction(separate, NativeLightingReconstruction.NONE);
        RtxptRenderer.validateDiffuseReconstruction(plan, NativeLightingReconstruction.DLSS_RR);
        reject(IllegalArgumentException.class, () -> RtxptRenderer.validateDiffuseReconstruction(separate, NativeLightingReconstruction.DLSS_RR));

        long[] legacy = {2,0,11,12,13,4,48,32,2,100,1,2,7,0,0,1,1,4,48*32*4,1000,2,0x40200000};
        var oldFrame = new RtxptLightingFrameLease(0,legacy).frame();
        long[] version3 = Arrays.copyOf(legacy,23);
        version3[0] = 3;
        version3[22] = 1;
        var newFrame = new RtxptLightingFrameLease(0,version3).frame();
        require(oldFrame.diffuseOutput() == DEFAULT && newFrame.diffuseOutput() == SEPARATE,
            "Packet mode must follow its recorded frame, including queued legacy packets");
        require(newFrame.encoding() == oldFrame.encoding() && newFrame.maximumGi() == 2.5f
            && newFrame.planes().equals(oldFrame.planes()), "Diffuse mode must preserve encoding and plane layout");
        version3[22] = 2;
        reject(IllegalStateException.class, () -> new RtxptLightingFrameLease(0,version3));
        version3[22] = 1;
        version3[8] = 1;
        version3[16] = 0;
        reject(IllegalStateException.class, () -> new RtxptLightingFrameLease(0,version3));
        System.out.println("NATIVE_LIGHTING_DIFFUSE_CONTRACT PASS");
    }

    private static void require(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }

    private static void reject(Class<? extends RuntimeException> type, Runnable operation) {
        try {
            operation.run();
        } catch (RuntimeException error) {
            if (type.isInstance(error)) return;
            throw error;
        }
        throw new AssertionError("Expected " + type.getSimpleName());
    }
}
