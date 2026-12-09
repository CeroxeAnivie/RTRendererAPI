package top.ceroxe.rt.renderer.rtxpt;

import java.util.Set;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;
import java.util.function.Consumer;
import org.lwjgl.opengl.GL;
import top.ceroxe.rt.renderer.api.*;
import top.ceroxe.rt.renderer.rtxpt.examples.GlLightingPacketConsumer;

import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL45C.*;
import static org.lwjgl.opengl.EXTSemaphore.*;
import static org.lwjgl.opengl.EXTSemaphoreWin32.*;

/** Exercises producer-ring ownership and ordered GL reads on real shared fences. */
public final class RtxptLightingReservationNativeSelfTest {
    private static final CameraState CAMERA=CameraState.lookAt(0,0,3,0,0,0).build();
    private static final int[] NONE={};
    private static NativeLightingPlan plan(int size){
        return new NativeLightingPlan(size,size,Set.of(NativeLightingPlan.Signal.NORMAL_DISTANCE),0,6,0,NativeLightingStyle.defaults());
    }
    private static RenderFrameRequest request(long sequence,int size){
        return RenderFrameRequest.builder(sequence,size,size,CAMERA).minimumSceneRevision(1).clock(FrameClock.of(sequence*100,100)).build();
    }
    private static void require(boolean ok,String message){if(!ok)throw new AssertionError(message);}
    private static void rejected(Runnable operation){
        try{operation.run();}catch(IllegalStateException expected){return;}
        throw new AssertionError("Expected ownership rejection");
    }
    private static void callbackFails(RuntimeException marker,Runnable submit){
        try{submit.run();}catch(RuntimeException error){
            if(error!=marker||error.getSuppressed().length!=0)throw new AssertionError("Callback cleanup failed",error);
            return;
        }
        throw new AssertionError("Callback failure was lost");
    }
    private static void awaitFence(LightingFrameLease.Frame frame,long value){
        int semaphore=glGenSemaphoresEXT();
        try{
            glImportSemaphoreWin32HandleEXT(semaphore,GL_HANDLE_TYPE_D3D12_FENCE_EXT,frame.fenceHandle());
            glSemaphoreParameterui64EXT(semaphore,GL_D3D12_FENCE_VALUE_EXT,value);
            glWaitSemaphoreEXT(semaphore,NONE,NONE,NONE);
            long sync=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
            require(sync!=0&&glGetError()==GL_NO_ERROR,"Queue observation of fence "+value);
            try{
                int status=glClientWaitSync(sync,GL_SYNC_FLUSH_COMMANDS_BIT,TimeUnit.SECONDS.toNanos(5));
                require(status==GL_ALREADY_SIGNALED||status==GL_CONDITION_SATISFIED,"Fence did not reach "+value+" for frame "+frame.sequence());
            }finally{glDeleteSync(sync);}
        }finally{glDeleteSemaphoresEXT(semaphore);}
    }
    private static LightingFrameLease.Frame offer(Renderer renderer,long seq,int size,boolean early,Consumer<LightingFrameLease> callback){
        return offer(renderer,seq,size,early,NativeLightingControl.ConsumerScheduling.INDEPENDENT,callback);
    }
    private static LightingFrameLease.Frame offer(Renderer renderer,long seq,int size,boolean early,NativeLightingControl.ConsumerScheduling scheduling,Consumer<LightingFrameLease> callback){
        var control=renderer.extension(NativeLightingControl.class).orElseThrow();
        var frames=new LightingFrameLease.Frame[1];
        var request=request(seq,size);
        var attempt=control.trySubmitLighting(request,scheduling,lease->{
            var f=lease.frame();
            require(frames[0]==null&&f.sequence()==seq&&f.sceneRevision()==1&&f.clock().equals(request.clock()),"Wrong callback identity");
            require(f.width()==size&&f.height()==size&&f.generation()>0&&f.fenceHandle()!=0&&f.readyValue()+1==f.completionValue(),"Wrong layout or timeline");
            long completed=renderer.diagnostics().latestCompletedFrameSequence();
            require(early?completed<seq:completed==seq,"Unexpected delivery phase for frame "+seq);
            frames[0]=f;callback.accept(lease);
        });
        require(attempt instanceof Renderer.FrameSubmitted accepted&&accepted.submission().frameSequence()==seq&&frames[0]!=null,"Expected one committed offer");
        require(control.acquireLightingFrame().isEmpty(),"Offered lease was acquirable twice");
        return frames[0];
    }
    private static void reused(LightingFrameLease.Frame old,LightingFrameLease.Frame next){
        require(next.generation()==old.generation()&&next.planes().equals(old.planes())&&next.fenceHandle()==old.fenceHandle()
                &&next.readyValue()==old.completionValue()+1,"Expected same storage and next fence pair");
    }
    private static void exercise()throws Exception{
        try(var renderer=RtxptRenderers.openNativeLighting(plan(32))){
            var control=renderer.extension(NativeLightingControl.class).orElseThrow();
            renderer.apply(SceneTransaction.builder(1).resetScene().build());
            RuntimeException marker=new IllegalArgumentException("listener rejected the lease");
            var failed=new LightingFrameLease.Frame[1];
            callbackFails(marker,()->offer(renderer,1,32,false,lease->{failed[0]=lease.frame();throw marker;}));
            awaitFence(failed[0],failed[0].completionValue());
            var warm=offer(renderer,2,32,true,lease->{lease.close();lease.close();rejected(lease::frame);rejected(renderer::close);});
            reused(failed[0],warm);awaitFence(warm,warm.completionValue());

            // Both an untouched lease and one explicitly returned before abort must retire once.
            for(boolean closeFirst:new boolean[]{false,true}){
                callbackFails(marker,()->offer(renderer,3,32,true,lease->{
                    failed[0]=lease.frame();if(closeFirst)lease.close();throw marker;
                }));
                reused(warm,failed[0]);warm=failed[0];
                awaitFence(warm,warm.completionValue());
                require(control.acquireLightingFrame().isEmpty(),"Aborted output was published");
            }
            var retry=offer(renderer,3,32,true,LightingFrameLease::close);reused(warm,retry);

            // Abort must unblock ready while retaining storage for the new owner. Return it only after observing ready.
            var transferred=new LightingFrameLease[1];
            var release=new FutureTask<Void>(()->{
                require(transferred[0].frame().equals(failed[0]),"Transfer changed packet identity");
                transferred[0].close();return null;
            });
            Thread consumer=new Thread(release,"reservation-consumer");
            callbackFails(marker,()->offer(renderer,4,32,true,lease->{
                failed[0]=lease.frame();transferred[0]=lease;lease.transferTo(consumer);throw marker;
            }));
            rejected(transferred[0]::close);rejected(renderer::close);
            awaitFence(failed[0],failed[0].readyValue());
            consumer.start();release.get(5,TimeUnit.SECONDS);
            awaitFence(failed[0],failed[0].completionValue());
            var afterTransfer=offer(renderer,4,32,true,NativeLightingControl.ConsumerScheduling.ORDERED,LightingFrameLease::close);reused(failed[0],afterTransfer);

            control.nativeLightingPlan(plan(48));
            var resized=offer(renderer,5,48,false,LightingFrameLease::close);
            require(resized.generation()!=afterTransfer.generation(),"Resize reused stale texture generation");
            var sameSize=offer(renderer,6,48,true,LightingFrameLease::close);reused(resized,sameSize);

            var held=new LightingFrameLease[3];
            try{
                for(int i=0;i<held.length;i++){
                    renderer.submit(request(7+i,48));held[i]=control.acquireLightingFrame().orElseThrow();
                }
                var blocked=control.trySubmitLighting(request(10,48),NativeLightingControl.ConsumerScheduling.ORDERED,lease->{throw new AssertionError("Deferred attempt called listener");});
                require(blocked instanceof Renderer.FrameSubmissionDeferred d&&d.deferralReason()==SubmissionDeferralReason.FRAME_RING_FULL,"Expected ring pressure");
                var released=held[0].frame();held[0].close();
                reused(released,offer(renderer,10,48,true,LightingFrameLease::close));
            }finally{for(var lease:held)if(lease!=null)lease.close();}

            // Fail the producer after the callback returned, while its unimported reservation is already abandoned.
            var invalid=request(11,48).toBuilder().primitiveBatch(FramePrimitiveBatch.builder().add(PrimitiveInstance.builder(99).build()).build()).build();
            boolean[] called={false};
            try{
                control.trySubmitLighting(invalid,lease->{called[0]=true;lease.close();});
                throw new AssertionError("Missing mesh accepted");
            }catch(IllegalArgumentException expected){
                require(called[0]&&expected.getMessage().contains("Missing mesh 99")&&expected.getSuppressed().length==0,"Unexpected producer failure: "+expected);
            }
            require(renderer.status()==Renderer.Status.CLOSED,"Failed producer did not retire the reservation and close");
        }
    }
    private static void orderedReads(){
        try(var renderer=RtxptRenderers.openNativeLighting(plan(32));var gl=new GlLightingPacketConsumer()){
            renderer.apply(SceneTransaction.builder(1).resetScene().build());
            var control=renderer.extension(NativeLightingControl.class).orElseThrow();
            var last=new LightingFrameLease.Frame[1];
            int copy=glCreateTextures(GL_TEXTURE_2D);
            try{
                glTextureStorage2D(copy,1,GL_RGBA32F,32,32);
                for(int seq=1;seq<=2;seq++){
                    var attempt=control.trySubmitLighting(request(seq,32),NativeLightingControl.ConsumerScheduling.ORDERED,
                            lease->gl.consume(lease,packet->{
                                last[0]=packet.frame();
                                glCopyImageSubData(packet.texture(NativeLightingPlan.Signal.NORMAL_DISTANCE),GL_TEXTURE_2D,0,0,0,0,
                                        copy,GL_TEXTURE_2D,0,0,0,0,32,32,1);
                            }));
                    require(attempt instanceof Renderer.FrameSubmitted&&last[0]!=null&&last[0].sequence()==seq,"Missing ordered read "+seq);
                }
                awaitFence(last[0],last[0].completionValue());
            }finally{glDeleteTextures(copy);}
        }
    }
    public static void main(String[] args)throws Exception{
        require(glfwInit(),"Initialize fence observer");long window=0;
        try{
            glfwWindowHint(GLFW_VISIBLE,GLFW_FALSE);glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,4);glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,5);
            window=glfwCreateWindow(16,16,"Lighting reservation fence observer",0,0);
            require(window!=0,"Create hidden GL context");glfwMakeContextCurrent(window);
            require(GL.createCapabilities().GL_EXT_semaphore_win32,"Need D3D12 shared fence import");
            exercise();orderedReads();
        }finally{GL.setCapabilities(null);if(window!=0)glfwDestroyWindow(window);glfwTerminate();}
        System.out.println("LIGHTING_RESERVATION_NATIVE PASS cold warm early-close abort transfer resize deferred retry producer-failure ordered-GL-read");
    }
}
