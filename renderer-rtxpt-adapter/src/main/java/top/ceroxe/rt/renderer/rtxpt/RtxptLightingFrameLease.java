package top.ceroxe.rt.renderer.rtxpt;

import java.util.*;
import top.ceroxe.rt.renderer.api.*;

final class RtxptLightingFrameLease implements LightingFrameLease {
    private static final NativeLightingPlan.Signal[] SIGNALS=NativeLightingPlan.Signal.values();
    private static final NativeLightingPlan.Encoding[] ENCODINGS=NativeLightingPlan.Encoding.values();
    private volatile Thread owner=Thread.currentThread();
    private final long handle;
    private final int slot;
    private final Frame frame;
    private boolean imported,returned,closed;
    static RtxptLightingFrameLease fromNative(long handle,long[] packet){
        try{return new RtxptLightingFrameLease(handle,packet);}
        catch(RuntimeException|Error failure){
            // JNI has already leased this slot, even if decoding or allocating the Java frame fails.
            try{RtxptNative.nativeLightingRelease(handle,Math.toIntExact(packet[1]),packet[2],packet[3],false);}
            catch(RuntimeException|Error cleanup){failure.addSuppressed(cleanup);}
            throw failure;
        }
    }
    void offerTo(java.util.function.Consumer<LightingFrameLease> output){
        try{output.accept(this);}
        catch(RuntimeException|Error failure){
            // A transferred or imported packet still belongs to its consumer on submission failure.
            if(owner==Thread.currentThread()&&!imported){
                try{close();}catch(RuntimeException|Error cleanup){failure.addSuppressed(cleanup);}
            }
            throw failure;
        }
    }
    RtxptLightingFrameLease(long handle,long[] data){
        int metadataWords=data.length<16?-1:data[0]==1?0:data[0]==2?2:data[0]==3?3:-1;
        if(metadataWords<0||data[15]<1||data[15]>SIGNALS.length||data.length!=16+metadataWords+data[15]*4)
            throw new IllegalStateException("Invalid native HDR signal-packet ABI");
        this.handle=handle;slot=Math.toIntExact(data[1]);var planes=new ArrayList<Plane>(Math.toIntExact(data[15]));
        int tail=16+Math.toIntExact(data[15])*4;
        int encoding=metadataWords>=2?Math.toIntExact(data[tail]):0;
        if(encoding<0||encoding>=ENCODINGS.length)throw new IllegalStateException("Unknown lighting output encoding");
        var outputEncoding=ENCODINGS[encoding];
        int width=Math.toIntExact(data[6]),height=Math.toIntExact(data[7]);
        if(width<1||height<1||width>16384||height>16384||data[2]==0||data[9]==0
                ||(data[10]&1L)==0||data[11]==0||data[11]!=data[10]+1)
            throw new IllegalStateException("Invalid native lighting grid, generation or fence pair");
        int planeMask=0;
        for(int i=16;i<tail;i+=4){
            int ordinal=Math.toIntExact(data[i]);
            if(ordinal<0||ordinal>=SIGNALS.length||(planeMask&(1<<ordinal))!=0)
                throw new IllegalStateException("Unknown or duplicate native lighting signal");
            planeMask|=1<<ordinal;
            var signal=SIGNALS[ordinal];
            final Format format;
            try{format=Format.fromWireCode(Math.toIntExact(data[i+1]));}
            catch(IllegalArgumentException|ArithmeticException e){throw new IllegalStateException("Unknown signal format",e);}
            var plane=new Plane(signal,format,data[i+2],data[i+3]);
            if(!plane.fits(width,height,outputEncoding))
                throw new IllegalStateException("Invalid native lighting layout: "+signal);
            if(signal==NativeLightingPlan.Signal.DIRECT_GAIN_REFINEMENT&&(data[8]&5)!=5)
                throw new IllegalStateException("Direct refinement requires direct gain and normal/distance");
            if(signal==NativeLightingPlan.Signal.DIELECTRIC_REFINEMENT&&(data[8]&64)==0)
                throw new IllegalStateException("Dielectric refinement requires dielectric radiance");
            planes.add(plane);
        }
        if(planeMask!=data[8])throw new IllegalStateException("Native lighting planes do not match the packet mask");
        float maximumGi=metadataWords>=2?Float.intBitsToFloat((int)data[tail+1]):1;
        long diffuseOutput=metadataWords==3?data[tail+2]:0;
        if(diffuseOutput<0||diffuseOutput>1||diffuseOutput==1&&(planeMask&(1<<NativeLightingPlan.Signal.INDIRECT_DIFFUSE.ordinal()))==0)
            throw new IllegalStateException("Invalid native diffuse output contract");
        frame=new Frame(data[2],data[3],data[4],data[5],width,height,data[9],data[10],data[11],data[12],FrameClock.of(data[13],data[14]),planes,
            outputEncoding,maximumGi,diffuseOutput==1
                ?NativeLightingPlan.DiffuseOutput.MATERIAL_INDEPENDENT:NativeLightingPlan.DiffuseOutput.MATERIAL_APPLIED);
    }
    private void owner(){if(Thread.currentThread()!=owner)throw new IllegalStateException("Access lighting leases on their current owner thread");}
    private void active(){owner();if(closed||returned)throw new IllegalStateException("Lighting lease is no longer active");}
    @Override public Frame frame(){owner();if(closed)throw new IllegalStateException("Lighting lease closed");return frame;}
    @Override public void transferTo(Thread nextOwner){
        active();Objects.requireNonNull(nextOwner,"nextOwner");
        if(imported)throw new IllegalStateException("Transfer lighting ownership before importing the packet");
        // The volatile owner publication also publishes all prior lease state.
        owner=nextOwner;
    }
    @Override public void markImported(){active();if(imported)throw new IllegalStateException("Lighting lease already imported");imported=true;}
    @Override public void completionSignalEnqueued(){active();if(!imported)throw new IllegalStateException("Import the packet before publishing consumer completion");
        RtxptNative.nativeLightingRelease(handle,slot,frame.generation(),frame.sequence(),true);returned=true;}
    @Override public void close(){owner();if(closed)return;if(!returned){if(imported)throw new IllegalStateException("Enqueue GPU consumer completion before closing an imported lighting lease");
        RtxptNative.nativeLightingRelease(handle,slot,frame.generation(),frame.sequence(),false);returned=true;}closed=true;}
}
