package top.ceroxe.rt.renderer.rtxpt;

import java.nio.*;
import java.nio.file.*;
import java.lang.foreign.Arena;
import java.util.*;
import top.ceroxe.rt.renderer.api.*;

/** Native allocation handoff, ordinary rendering, forged block rejection and exact release. */
public final class RtxptOwnedMeshInputsNativeSelfTest {
    private static void require(boolean value,String message){if(!value)throw new AssertionError(message);}
    private static void rejected(Runnable call){boolean rejected=false;try{call.run();}catch(RuntimeException expected){rejected=true;}require(rejected,"Invalid mesh input transfer accepted");}
    private static final float[] POSITIONS={-1,-1,0,1,-1,0,1,1,0,-1,1,0};
    private static final int[] INDICES={0,1,2,2,3,0};
    private static MeshAsset mesh(long id,float z){var positions=POSITIONS.clone();for(int i=2;i<positions.length;i+=3)positions[i]=z;
        return MeshAsset.builder(id,positions,INDICES,new long[]{1,1}).lightmapCoordinates(new float[]{.1f,.9f,.3f,.7f,.5f,.5f,.7f,.3f}).build();}
    private static void submit(Renderer renderer,NativeLightingControl lighting,RtxptAccess access,long sequence,long... ids){
        lighting.publishLightingAttributes(new NativeLightingPublication(sequence,Arrays.stream(ids).mapToObj(NativeLightingPublication.Instance::receiver).toList(),List.of(),null,null, null));
        renderer.submit(RenderFrameRequest.builder(sequence,64,64,CameraState.lookAt(0,0,3,0,0,0).build()).minimumSceneRevision(sequence).build());access.awaitIdle();
        try(var frame=lighting.acquireLightingFrame().orElseThrow()){require(frame.frame().sequence()==sequence,"Transferred geometry returned stale output");}
    }
    private static ByteBuffer storage(Arena arena,int elements,int elementBytes){
        return arena.allocate((long)elements*elementBytes,elementBytes).asByteBuffer().order(ByteOrder.nativeOrder());
    }
    private static MeshAsset archivableMesh(long id,float depth){
        int quads=512;
        float[] positions=new float[quads*12],normals=new float[quads*12],baseline=new float[quads*8];
        int[] indices=new int[quads*6],colors=new int[quads*4];
        long[] materials=new long[quads*2];
        Arrays.fill(materials,1);
        Arrays.fill(colors,0xff7f9fbf);
        for(int quad=0;quad<quads;quad++){
            System.arraycopy(POSITIONS,0,positions,quad*12,12);
            for(int vertex=0;vertex<4;vertex++){
                int base=quad*12+vertex*3;
                if(quad!=0)positions[base]+=10+quad%8;
                positions[base+2]=depth+quad%7*.001f;
                normals[base+2]=1;
                baseline[quad*8+vertex*2]=.25f;
                baseline[quad*8+vertex*2+1]=.75f;
            }
            for(int index=0;index<6;index++)indices[quad*6+index]=quad*4+INDICES[index];
        }
        return MeshAsset.builder(id,positions,indices,materials).normals(normals)
                .lightmapCoordinates(baseline).vertexColorsRgba8(colors).build();
    }
    private static void verifyAsyncArchive(NativeLightingPlan plan,Path output)throws Exception{
        try(var renderer=RtxptRenderers.openNativeLighting(RtxptRenderers.nativeLightingConfiguration(),plan)){
            var lighting=renderer.extension(NativeLightingControl.class).orElseThrow();
            var access=renderer.extension(RtxptAccess.class).orElseThrow();
            lighting.lightingReconstruction(NativeLightingReconstruction.NONE);
            var handleField=RtxptRenderer.class.getDeclaredField("handle");handleField.setAccessible(true);
            renderer.apply(SceneTransaction.builder(1).resetScene().upsert(MaterialAsset.builder(1).doubleSided(true).build())
                    .upsert(archivableMesh(1,0)).upsert(SceneInstance.builder(11,1).build()).build());
            submit(renderer,lighting,access,1,11);
            long handle=handleField.getLong(renderer);
            Path before=output.resolve("async-archive-before.pfm"),after=output.resolve("async-archive-after.pfm");
            RtxptNative.nativeLightingCapture(handle,before.toString(),2);
            long sequence=1;
            long[] retained=RtxptNative.meshInputRetentionState(handle);
            while(retained[2]!=2&&sequence<61){
                Thread.sleep(10);
                renderer.apply(SceneTransaction.builder(++sequence).build());
                submit(renderer,lighting,access,sequence,11);
                retained=RtxptNative.meshInputRetentionState(handle);
            }
            require(retained[2]==2&&retained[0]<80_000,"Geometry and receiver never compacted into separate owners");
            RtxptNative.nativeLightingCapture(handle,after.toString(),2);
            require(Files.mismatch(before,after)==-1,"Archiving changed normal or hit distance");
            double beforeBlas=RtxptNative.meshResourceState(handle,"i11")[0];
            renderer.apply(SceneTransaction.builder(++sequence).upsert(archivableMesh(1,.5f)).build());
            submit(renderer,lighting,access,sequence,11);
            Path replaced=output.resolve("async-archive-replaced.pfm");
            RtxptNative.nativeLightingCapture(handle,replaced.toString(),2);
            require(Files.mismatch(before,replaced)!=-1,"Editing archived geometry left the previous hit distance");
            require(RtxptNative.meshResourceState(handle,"i11")[0]!=0&&beforeBlas!=0,"Archived mesh lost its BLAS");
            renderer.apply(SceneTransaction.builder(++sequence).upsert(archivableMesh(1,1)).build());
            submit(renderer,lighting,access,sequence,11);
            renderer.apply(SceneTransaction.builder(++sequence).resetScene().build());
            submit(renderer,lighting,access,sequence);
            require(RtxptNative.meshInputRetentionState(handle)[0]==0,"Reset left an archived mesh generation resident");
            System.out.println("ASYNC_MESH_ARCHIVE PASS retainedBytes="+retained[0]+" unchangedNormalDistance=true edit=true reset=true");
        }
    }
    private static void verifyLargePublication(NativeLightingPlan plan)throws ReflectiveOperationException{
        // Make wire bandwidth large without millions of source triangles or
        // unrelated BLAS work. Shared optional attributes still belong to
        // distinct mesh generations, with different visible positions.
        final int meshCount=5,verticesPerMesh=1_800_000;
        var config=RtxptRenderers.nativeLightingConfiguration().copyBuilder().resources(RendererResourceOptions.high()).build();
        try(var storage=Arena.ofShared();var renderer=RtxptRenderers.openNativeLighting(config,plan)){
            var lighting=renderer.extension(NativeLightingControl.class).orElseThrow();
            var access=renderer.extension(RtxptAccess.class).orElseThrow();
            lighting.lightingReconstruction(NativeLightingReconstruction.NONE);
            renderer.apply(SceneTransaction.builder(1).resetScene().upsert(MaterialAsset.builder(1).doubleSided(true).build())
                    .upsert(mesh(1,0)).upsert(SceneInstance.builder(11,1).build()).build());
            submit(renderer,lighting,access,1,11);

            var normals=storage(storage,verticesPerMesh*3,Float.BYTES).asFloatBuffer();
            var tangents=storage(storage,verticesPerMesh*4,Float.BYTES).asFloatBuffer();
            var uvs=storage(storage,verticesPerMesh*2,Float.BYTES).asFloatBuffer().asReadOnlyBuffer();
            var colors=storage(storage,verticesPerMesh,Integer.BYTES).asIntBuffer();
            for(int i=0;i<4;i++){
                normals.put(i*3+2,1);tangents.put(i*4,1).put(i*4+3,1);colors.put(i,-1);
            }
            var indices=storage(storage,INDICES.length,Integer.BYTES).asIntBuffer().put(0,INDICES).asReadOnlyBuffer();
            var materials=storage(storage,2,Long.BYTES).asLongBuffer().put(0,1).put(1,1).asReadOnlyBuffer();
            var change=SceneTransaction.builder(2);
            var visible=new long[meshCount+1];visible[0]=11;
            long payload=0;
            for(int i=0;i<meshCount;i++){
                long id=2L+i;visible[i+1]=id+100;
                var positions=storage(storage,verticesPerMesh*3,Float.BYTES).asFloatBuffer().put(0,POSITIONS);
                for(int vertex=0;vertex<4;vertex++)positions.put(vertex*3+2,.1f*(i+1));
                var mesh=MeshAsset.wrapImmutableDirect(id,positions.asReadOnlyBuffer(),normals.asReadOnlyBuffer(),
                        tangents.asReadOnlyBuffer(),uvs,uvs,colors.asReadOnlyBuffer(),indices,materials);
                payload+=RendererResourceOptions.meshBytes(mesh);
                change.upsert(mesh).upsert(SceneInstance.builder(visible[i+1],id).build());
            }
            require(payload>(512L<<20),"Fixture must exceed the old batch limit");
            renderer.apply(change.build());submit(renderer,lighting,access,2,visible);
            var handleField=RtxptRenderer.class.getDeclaredField("handle");handleField.setAccessible(true);
            var retained=RtxptNative.meshInputRetentionState(handleField.getLong(renderer));
            require(retained[0]>(512L<<20)&&retained[2]==meshCount+1,"Large publication did not reach native geometry");
            renderer.apply(SceneTransaction.builder(3).build());submit(renderer,lighting,access,3,visible);
            renderer.apply(SceneTransaction.builder(4).resetScene().build());submit(renderer,lighting,access,4);
            require(RtxptNative.meshInputRetentionState(handleField.getLong(renderer))[0]==0,"Large publication leaked native mesh blocks");
            System.out.println("LARGE_MESH_PUBLICATION PASS payloadBytes="+payload+" nativeBytes="+retained[0]+" frames=4 resetReleased=true");
        }
    }
    public static void main(String[] args)throws Exception{
        var output=Path.of(args[0]);Files.createDirectories(output);RtxptNative.load();
        var plan=new NativeLightingPlan(64,64,Set.of(NativeLightingPlan.Signal.DIRECT_GAIN,NativeLightingPlan.Signal.NORMAL_DISTANCE),0,6,0,NativeLightingStyle.defaults());
        if(args.length>1&&args[1].equals("--large")){verifyLargePublication(plan);return;}
        if(args.length>1&&args[1].equals("--archive")){verifyAsyncArchive(plan,output);return;}
        rejected(()->RtxptNative.allocateMeshInputs(new int[0]));rejected(()->RtxptNative.allocateMeshInputs(new int[]{0}));
        rejected(()->RtxptNative.allocateMeshInputs(new int[]{-1}));
        rejected(()->RtxptNative.allocateMeshInputs(new int[]{(512<<20)+1}));
        int[] largeExtents={256<<20,256<<20,4096};
        long largeTicket=RtxptNative.allocateMeshInputs(largeExtents);
        try{
            for(int i=0;i<largeExtents.length;i++){
                var block=RtxptNative.meshInputBuffer(largeTicket,i);
                require(block.capacity()==largeExtents[i],"Large publication lost an independent block");
                block.putInt(block.capacity()-Integer.BYTES,i+1);
            }
            for(int i=0;i<largeExtents.length;i++){
                var block=RtxptNative.meshInputBuffer(largeTicket,i);
                require(block.getInt(block.capacity()-Integer.BYTES)==i+1,"Large publication blocks alias");
            }
        }finally{RtxptNative.releaseMeshInputs(largeTicket);}
        rejected(()->RtxptNative.meshInputBuffer(largeTicket,0));
        long ticket=RtxptNative.allocateMeshInputs(new int[]{64,127});
        var a=RtxptNative.meshInputBuffer(ticket,0);var b=RtxptNative.meshInputBuffer(ticket,1);
        require(a.isDirect()&&a.capacity()==64&&b.capacity()==127,"Native blocks lost their exact extent");
        a.putLong(0,0x0123456789abcdefL);require(a.getLong(0)==0x0123456789abcdefL,"Native mesh input block lost bytes");
        final long mapped=ticket;rejected(()->RtxptNative.meshInputBuffer(mapped,-1));rejected(()->RtxptNative.meshInputBuffer(mapped,2));
        RtxptNative.releaseMeshInputs(ticket);rejected(()->RtxptNative.meshInputBuffer(mapped,0));RtxptNative.releaseMeshInputs(ticket);
        try(var renderer=RtxptRenderers.openNativeLighting(RtxptRenderers.nativeLightingConfiguration(),plan)){
            var lighting=renderer.extension(NativeLightingControl.class).orElseThrow();var access=renderer.extension(RtxptAccess.class).orElseThrow();
            lighting.lightingReconstruction(NativeLightingReconstruction.NONE);
            var handleField=RtxptRenderer.class.getDeclaredField("handle");handleField.setAccessible(true);
            renderer.apply(SceneTransaction.builder(1).resetScene().upsert(MaterialAsset.builder(1).doubleSided(true).build())
                    .upsert(mesh(1,0)).upsert(SceneInstance.builder(11,1).build()).build());submit(renderer,lighting,access,1,11);
            long handle=handleField.getLong(renderer);var before=RtxptNative.meshInputRetentionState(handle);
            // A steady publication enables native per-mesh block transport. Its
            // unchanged sibling must not retain the newly deleted block later.
            renderer.apply(SceneTransaction.builder(2).upsert(mesh(2,.5f)).upsert(SceneInstance.builder(22,2).build()).build());submit(renderer,lighting,access,2,11,22);
            var both=RtxptNative.meshInputRetentionState(handle);require(both[2]==2&&both[0]>before[0],"Transferred mesh allocation not retained");
            RtxptNative.nativeLightingCapture(handle,output.resolve("two-meshes-normal.pfm").toAbsolutePath().toString(),2);
            // Packing a private mesh packet then abandoning it must release its
            // registry ticket without touching the already retained mesh data.
            var scene=new RtxptScene();scene.retain(SceneTransaction.builder(1).upsert(MaterialAsset.builder(1).doubleSided(true).build())
                .upsert(mesh(99,.75f)).upsert(SceneInstance.builder(999,99).build()).build());
            try(var pool=new RtxptMemoryResources.PacketPool()){
                pool.meshTransfers(true);var items=scene.items(RenderFrameRequest.builder(3,64,64,CameraState.lookAt(0,0,3,0,0,0).build()).build());
                var packet=RtxptMemoryResources.pack(new RtxptScene(),scene,items,List.of(new RtxptScene.Variant(1,null,1)),items,List.of(),List.of(),Map.of(),pool,List.of(),List.of(),List.of(),Map.of());
                require(packet.getInt(0)==RtxptMemoryResources.RECEIVER_PALETTE_PROTOCOL,"Owned receiver transport protocol did not activate");long abandoned=pool.pendingMeshTransfer();
                require(abandoned!=0&&RtxptNative.meshInputBuffer(abandoned,0).capacity()>0,"Missing independently owned block");
                pool.clear();rejected(()->RtxptNative.meshInputBuffer(abandoned,0));
            }
            renderer.apply(SceneTransaction.builder(3).removeInstance(22).removeMesh(2).build());submit(renderer,lighting,access,3,11);
            var remaining=RtxptNative.meshInputRetentionState(handle);require(remaining[0]==before[0]&&remaining[2]==before[2],"Deleting a transferred mesh did not release exactly its owner");
            renderer.apply(SceneTransaction.builder(4).resetScene().build());submit(renderer,lighting,access,4);
            var reset=RtxptNative.meshInputRetentionState(handle);require(reset[0]==0&&reset[2]==0,"Reset retained transferred inputs");
        }
        System.out.println("OWNED_MESH_INPUTS_NATIVE PASS allocationBounds=true over512MiB=true exactBlocks=true cancelledPacketRelease=true retiredBlockRelease=true sceneReset=true freshFrame=true");
    }
}
