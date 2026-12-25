package top.ceroxe.rt.renderer.rtxpt;

import java.util.Arrays;
import java.util.Set;
import top.ceroxe.rt.renderer.api.*;

/** First motion must not turn a clean transform refresh into a topology publication. */
public final class RtxptPoseGroupingNativeSelfTest {
    private static final int RESIDENT = 256; // First scene size eligible for moving groups.
    private static final int SIZE = 64;
    private static final CameraState CAMERA = CameraState.lookAt(0,0,3,0,0,0).build();

    public static void main(String[] args) throws Exception {
        var plan = new NativeLightingPlan(SIZE,SIZE,Set.of(NativeLightingPlan.Signal.NORMAL_DISTANCE),0,6,0,NativeLightingStyle.defaults());
        try (var renderer = RtxptRenderers.openNativeLighting(plan)) {
            var access = renderer.extension(RtxptAccess.class).orElseThrow();
            var lighting = renderer.extension(NativeLightingControl.class).orElseThrow();
            access.diagnosticLevel(RtxptDiagnostics.Level.DEEP);
            var base = pose(0,0); var away = pose(10,0); var moved = pose(.25f,0);
            var shear = pose(.5f,.25f); var regrouped = pose(.75f,-.5f);
            var bootstrap = SceneTransaction.builder(1).resetScene().upsert(MaterialAsset.builder(1).doubleSided(true).build())
                    .upsert(MeshAsset.builder(1,new float[]{-1,-1,0,1,-1,0,0,1,0},new int[]{0,1,2},new long[]{1})
                            .normals(new float[]{0,0,1,0,0,1,0,0,1}).build());
            for (int id=1; id<=RESIDENT; ++id) bootstrap.upsert(instance(id,id==1 ? base : away));
            frame(renderer,access,lighting,bootstrap.build());
            frame(renderer,access,lighting,SceneTransaction.builder(2).build());
            var field = RtxptRenderer.class.getDeclaredField("handle"); field.setAccessible(true);
            long handle = field.getLong(renderer);
            var monitor = access.nativeDiagnosticMonitor();

            frame(renderer,access,lighting,SceneTransaction.builder(3).upsert(instance(1,moved)).build());
            work(monitor,3,false,0); poses(handle,1,moved,base); poses(handle,2,away,away);
            frame(renderer,access,lighting,SceneTransaction.builder(4).build());
            poses(handle,1,moved,moved); monitor.skipToLatest();

            // The first shear needs a new parent. It must not promote either this
            // instance or the ordinary move that shares the same input batch.
            frame(renderer,access,lighting,SceneTransaction.builder(5).upsert(instance(1,shear)).upsert(instance(2,base)).build());
            work(monitor,5,true,0); poses(handle,1,shear,moved); poses(handle,2,base,away);

            // Genuine membership changes allow the already split affine subtree to move as one.
            frame(renderer,access,lighting,SceneTransaction.builder(6).removeInstance(RESIDENT)
                    .upsert(instance(RESIDENT+1,away)).upsert(instance(1,regrouped)).build());
            work(monitor,6,true,1); poses(handle,1,regrouped,shear); poses(handle,2,base,base);
            var shared = RtxptNative.meshResourceState(handle,"i2");
            if (shared[0]==0 || !Arrays.equals(shared,RtxptNative.meshResourceState(handle,"i1"))
                    || !Arrays.equals(shared,RtxptNative.meshResourceState(handle,"i"+(RESIDENT+1))))
                throw new AssertionError("Regrouping lost the shared mesh");
            try {
                RtxptNative.instanceTransformState(handle,"i"+RESIDENT);
                throw new AssertionError("Removed instance still exists");
            } catch (IllegalStateException expected) {
                if (!expected.getMessage().contains("Unknown adapter instance: i"+RESIDENT)) throw expected;
            }

            frame(renderer,access,lighting,SceneTransaction.builder(7).removeInstance(RESIDENT+1)
                    .upsert(instance(RESIDENT,away)).upsert(instance(1,moved)).build());
            work(monitor,7,true,0); poses(handle,1,moved,regrouped);
            frame(renderer,access,lighting,SceneTransaction.builder(8).upsert(instance(1,shear)).build());
            work(monitor,8,false,0); poses(handle,1,shear,moved);
            frame(renderer,access,lighting,SceneTransaction.builder(9).build());
            poses(handle,1,shear,shear);
        }
        System.out.println("POSE_GROUPING_NATIVE PASS");
    }

    private static AffineTransform pose(float x,float shear) { return new AffineTransform(1,shear,0,x,0,1,0,0,0,0,1,0); }
    private static SceneInstance instance(int id,AffineTransform pose) { return SceneInstance.builder(id,1).transform(pose).build(); }

    private static void frame(Renderer renderer,RtxptAccess access,NativeLightingControl lighting,SceneTransaction tx) {
        renderer.apply(tx);
        renderer.submit(RenderFrameRequest.builder(tx.revision(),SIZE,SIZE,CAMERA).minimumSceneRevision(tx.revision()).build());
        access.awaitIdle();
        try (var lease = lighting.acquireLightingFrame().orElseThrow()) {
            if (lease.frame().sequence()!=tx.revision()) throw new AssertionError("Stale frame at "+tx.revision());
        }
    }

    private static void poses(long handle,int id,AffineTransform current,AffineTransform previous) {
        var actual = RtxptNative.instanceTransformState(handle,"i"+id);
        for (int i=0; i<24; ++i) {
            float expected = (i<12 ? current : previous).element(i%12);
            if (!(Math.abs(actual[i]-expected)<=1e-5))
                throw new AssertionError("i"+id+" pose["+i+"]: expected "+expected+", got "+actual[i]);
        }
    }

    private static void work(RtxptDiagnostics.NativeMonitor monitor,int frame,boolean topology,int promotions) {
        var snapshot = monitor.poll();
        if (snapshot.lostEvents()!=0) throw new AssertionError("Lost diagnostics at frame "+frame);
        var events = snapshot.events();
        var graphs = events.stream().filter(e -> e.stage().equals("SceneGraphRefresh")).toList();
        if (graphs.size()!=1) throw new AssertionError("Graph refreshes at frame "+frame+": "+graphs.size());
        var parent = events.stream().filter(e -> e.scopeId()==graphs.getFirst().parentScopeId()).findFirst().orElseThrow();
        if (!parent.stage().equals(topology ? "ResourcePlan" : "Preparation"))
            throw new AssertionError("Unexpected graph refresh path at frame "+frame+": "+parent.stage());
        long subject = 0xcbf29ce484222325L; // Native diagnostics use FNV-1a for scope subjects.
        for (char c : "native-pose-group-promotion".toCharArray()) subject = (subject^c)*0x100000001b3L;
        final long promotionSubject = subject;
        long count = events.stream().filter(e -> e.stage().equals("ResourceIndex") && e.subject()==promotionSubject).count();
        if (count!=promotions) throw new AssertionError("Promotions at frame "+frame+": expected "+promotions+", got "+count);
    }
}
