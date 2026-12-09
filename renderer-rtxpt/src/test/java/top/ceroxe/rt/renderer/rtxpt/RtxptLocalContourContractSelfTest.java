package top.ceroxe.rt.renderer.rtxpt;

import java.util.Set;
import top.ceroxe.rt.renderer.api.LightingFrameLease;
import top.ceroxe.rt.renderer.api.NativeLightingPlan;
import top.ceroxe.rt.renderer.api.NativeLightingPlan.Signal;
import top.ceroxe.rt.renderer.api.NativeLightingStyle;

public final class RtxptLocalContourContractSelfTest {
    private static NativeLightingPlan plan(Set<Signal> signals) {
        return new NativeLightingPlan(32, 24, signals, 0, 1, 0, NativeLightingStyle.defaults());
    }
    private static void rejects(Set<Signal> signals) {
        try { plan(signals); } catch (IllegalArgumentException expected) { return; }
        throw new AssertionError("Accepted incompatible contour signal set: " + signals);
    }
    // Read through the public lease, just as a non-Minecraft host importing the two planes would.
    private static void readPacket(NativeLightingPlan.Encoding encoding) {
        var request=plan(Set.of(Signal.DIRECT_GAIN,Signal.DIRECT_SHADOW_CONTOURS)).withEncoding(encoding);
        boolean compact=encoding!=NativeLightingPlan.Encoding.HDR_FLOAT16;
        long[] packet={2,0,11,12,13,42,32,24,request.signalMask(),100,1,2,7,0,0,2,
                0,compact?4:1,32*24*(compact?4:8),1000,8,1,32*24*8,1001,
                encoding.ordinal(),Float.floatToRawIntBits(1.f)};
        var frame=new RtxptLightingFrameLease(0,packet).frame();
        if(frame.encoding()!=encoding || frame.fenceHandle()!=100 || frame.planes().size()!=2 ||
                frame.planes().getFirst().signal()!=Signal.DIRECT_GAIN ||
                frame.planes().getFirst().format()!=(compact?LightingFrameLease.Format.RGBA8_UNORM:LightingFrameLease.Format.RGBA16_FLOAT) ||
                !frame.planes().getLast().equals(new LightingFrameLease.Plane(Signal.DIRECT_SHADOW_CONTOURS,
                        LightingFrameLease.Format.RGBA16_FLOAT,32*24*8,1001)))
            throw new AssertionError("Contour plane lost its signed format or packet identity: "+encoding);
        packet[8]=33; // Legacy penumbra bit must not label a local-contour plane.
        try { new RtxptLightingFrameLease(0,packet); } catch (IllegalStateException expected) { return; }
        throw new AssertionError("Contour plane accepted under the wrong signal mask");
    }
    public static void main(String[] args) {
        if (plan(Set.of(Signal.DIRECT_GAIN, Signal.DIRECT_SHADOW_CONTOURS)).signalMask() != 257
                || plan(Set.of(Signal.DIRECT_GAIN, Signal.SUN_SHADOW_PENUMBRA)).signalMask() != 33)
            throw new AssertionError("Unexpected contour signal mask");
        rejects(Set.of(Signal.DIRECT_SHADOW_CONTOURS));
        rejects(Set.of(Signal.DIRECT_GAIN, Signal.DIRECT_SHADOW_CONTOURS, Signal.SUN_SHADOW_PENUMBRA));
        for(var encoding:NativeLightingPlan.Encoding.values())readPacket(encoding);
    }
}
