package top.ceroxe.rt.renderer.rtxpt;

import java.nio.LongBuffer;
import java.nio.file.Path;
import java.util.*;
import top.ceroxe.rt.renderer.api.*;

/** Retained input conversion and ownership at the original RTXPT call boundary. */
final class RtxptRenderer implements Renderer, RtxptAccess,
        SparseLightingControl, NativeLightingControl, RtxptVisibleSurfaceAccess, RtxptWorldAccess {
    private final Thread owner=Thread.currentThread();
    private final boolean externalPresentation;
    private final boolean officialOnly;
    private final Path runtimeCacheRoot;
    private final Path runtimeBin;
    private final RendererResourceOptions resources;
    private final RtxptOptions options;
    private final RendererFeatureProfile featureProfile;
    private float exposureOffset;
    private String windowTitle;
    private String overlayText="";
    private List<String> overlayChoices=List.of();
    private int overlaySelected=-1;
    private final RtxptDiagnostics.Recorder recorder=new RtxptDiagnostics.Recorder();
    private final RtxptMemoryResources.PacketPool resourcePackets=new RtxptMemoryResources.PacketPool();
    private final Map<Long,TextureAsset> memoryTextures=new HashMap<>();
    // Only semantic variant declarations, not GPU ownership or a second scene.
    // A temporary lack of geometry users does not delete a MaterialAsset.
    private final Map<Long,Map<String,RtxptScene.Variant>> memoryMaterialVariants=new HashMap<>();
    private final Map<Long,Map<String,RtxptScene.Item>> memoryMeshVariants=new HashMap<>();
    private RtxptScene scene=new RtxptScene(),residentScene=new RtxptScene();
    private List<RtxptScene.Item> previous=List.of();
    private List<OpticalTriangleEmitter> appliedOpticalEmitters=List.of();
    private RtxptOpticalEmitterPacket appliedOpticalEmitterPacket=RtxptOpticalEmitterPacket.pack(List.of());
    private long handle,revision,submitted=-1,completed=-1;
    private final RtxptVisibleSurfaceShadow visibleSurfaceShadow=new RtxptVisibleSurfaceShadow();
    private VisibleSurfaceShadowTarget sharedVisibleSurface;
    private final Map<Long,VisibleSurfaceShadowTarget> borrowedVisibleSurfaces=new HashMap<>();
    private long sharedVisibleGeneration;
    private int sharedVisibleWidth,sharedVisibleHeight,sharedVisibleGridWidth,sharedVisibleGridHeight;
    private boolean closed,scenePublished,fullReset=true,windowClosed;
    private boolean sessionRequiresStreamline;
    private int width,height;
    private Path nativeScene;
    private CameraState camera;
    private EnvironmentState environment;
    private NativeLightingPlan nativeLightingPlan;
    private long lightingAttributeGeneration,appliedLightingAttributeGeneration=-1;
    private boolean lightingAttributeReset=true;
    private final Map<Long,NativeLightingPublication.Instance> lightingInstances=new HashMap<>();
    private final Map<Long,float[]> lightingBaselines=new HashMap<>();
    private final RtxptLightingAttributeRows lightingRows=new RtxptLightingAttributeRows();
    private final Set<Long> pendingLightingInstances=new HashSet<>(),pendingLightingBaselines=new HashSet<>(),pendingLightingColors=new HashSet<>();
    private List<RtxptScene.Item> pendingGeometryVariants=List.of();
    private boolean geometryReceiversPacked;
    private float[] pendingBaselineLookup,lightingBaselineLookup;
    private NativeLightingHostResponse lightingHostResponse;
    private final RtxptApplicationData applicationData=new RtxptApplicationData();
    private int lightingApplicationBytes,lightingReconstructionDivisor=1;
    private NativeLightingReconstruction lightingReconstruction=NativeLightingReconstruction.NONE;
    private NativeLightingPlan appliedLightingPlan;
    private FramePrimitiveBatch appliedLightingPrimitives=FramePrimitiveBatch.empty();
    private NativeLightingReconstruction appliedReconstruction;
    private int appliedReconstructionDivisor;

    RtxptRenderer(RendererConfig config){this(config,false);}
    RtxptRenderer(RendererConfig config,boolean externalPresentation){this(config,externalPresentation,false);}
    RtxptRenderer(RendererConfig config,boolean externalPresentation,boolean officialOnly){this(config,externalPresentation,officialOnly,null);}
    RtxptRenderer(RendererConfig config,boolean externalPresentation,boolean officialOnly,Path runtimeCacheRoot){
        if(officialOnly)RtxptOptions.requireOfficial(config);
        this.externalPresentation=externalPresentation;
        this.officialOnly=officialOnly;
        this.runtimeCacheRoot=RtxptRuntimeBundle.cacheRoot(runtimeCacheRoot);
        runtimeBin=RtxptRuntime.binDirectory(this.runtimeCacheRoot);
        resources=config.resources();
        featureProfile=RtxptOptions.profile(config);
        options=RtxptOptions.resolve(featureProfile);
        exposureOffset=options.quality().postProcessing().exposureOffset();
        RtxptNative.load(runtimeBin);
    }
    private void ready(){
        if(closed)throw new IllegalStateException("RTXPT renderer closed");
        if(Thread.currentThread()!=owner)throw new IllegalStateException("Use the renderer on its creating thread");
    }
    @Override public Status status(){return closed?Status.CLOSED:windowClosed?Status.FAILED:Status.READY;}
    @Override public RendererDiagnostics diagnostics(){
        ready();return RendererDiagnostics.builder().status(status()).latestAcceptedSceneRevision(revision)
            .latestSubmittedFrameSequence(submitted).latestCompletedFrameSequence(completed)
            .residentMeshes(scene.meshes.size()).residentInstances(scene.instances.size()).build();
    }
    @Override public void diagnosticLevel(RtxptDiagnostics.Level level){ready();recorder.level(level);resourcePackets.diagnostics(level!=RtxptDiagnostics.Level.OFF);if(handle!=0)RtxptNative.diagnosticLevel(handle,level.ordinal());}
    @Override public RtxptDiagnostics.Snapshot diagnosticSnapshot(long afterOrdinal){ready();return recorder.snapshot(afterOrdinal);}
    @Override public RtxptDiagnostics.Monitor diagnosticMonitor(){ready();return recorder.monitor();}
    @Override public RtxptDiagnostics.NativeMonitor nativeDiagnosticMonitor(){ready();if(handle==0)throw new IllegalStateException("Submit before acquiring native diagnostics");return RtxptDiagnostics.nativeMonitor(handle);}
    @Override public <T> Optional<T> extension(Class<T> type){
        Objects.requireNonNull(type);
        if(officialOnly&&(type==NativeLightingControl.class||type==SparseLightingControl.class||type==RtxptVisibleSurfaceAccess.class))return Optional.empty();
        if(type==RtxptWorldAccess.class&&(officialOnly||!externalPresentation))return Optional.empty();
        return type.isInstance(this)?Optional.of(type.cast(this)):Optional.empty();
    }
    @Override public SceneUpdateResult apply(SceneTransaction tx){return apply(tx,List.of(),LongBuffer.allocate(0));}
    @Override public SceneUpdateResult apply(SceneTransaction tx,List<SparseLightSource> upserts,LongBuffer removals){
        ready();Objects.requireNonNull(tx);Objects.requireNonNull(upserts);Objects.requireNonNull(removals);
        if(officialOnly&&(!upserts.isEmpty()||removals.hasRemaining()))
            throw new UnsupportedOperationException("Official RTXPT accepts SceneLight publications; sparse adapter lights are unavailable");
        if(officialOnly)for(var light:tx.upserts().lights())
            if(!light.castsShadow()&&light.intensity()>0)
                throw new IllegalArgumentException("Official RTXPT has no per-light shadow-disable control");
        if(nativeScene!=null)throw new IllegalStateException("A native file scene does not accept retained transactions");
        RtxptInputContract.requireAdvancingRevision(tx.revision(),revision,scenePublished);
        var next=new RtxptScene(scene);next.retain(tx);
        if(tx.reset())next.sparseSources.clear();
        var changed=new HashSet<Long>();
        for(var source:upserts){Objects.requireNonNull(source);if(!changed.add(source.id()))throw new IllegalArgumentException("Duplicate source identity");next.sparseSources.put(source.id(),source);}
        var ids=removals.duplicate();while(ids.hasRemaining()){long id=ids.get();if(!changed.add(id))throw new IllegalArgumentException("Duplicate source identity");next.sparseSources.remove(id);}
        if(next.sparseSources.size()>262144)throw new IllegalArgumentException("Sparse source capacity exceeded");
        next.validateAssetBudget(resources);
        for(var mesh:tx.upserts().meshes()){
            var old=scene.meshes.get(mesh.id());
            if(old==null||!old.lightmapCoordinates().equals(mesh.lightmapCoordinates()))pendingLightingBaselines.add(mesh.id());
            if(old==null||!old.vertexColorsRgba8().equals(mesh.vertexColorsRgba8()))pendingLightingColors.add(mesh.id());
        }
        if(tx.reset()){lightingInstances.clear();lightingBaselines.clear();pendingLightingInstances.clear();pendingLightingBaselines.clear();pendingLightingColors.clear();lightingAttributeReset=true;}
        for(var instance:tx.upserts().instances())pendingLightingInstances.add(instance.id());
        var removedInstances=tx.removals().instanceIds();while(removedInstances.hasRemaining()){long id=removedInstances.get();lightingInstances.remove(id);pendingLightingInstances.remove(id);}
        var removedMeshes=tx.removals().meshIds();while(removedMeshes.hasRemaining()){long id=removedMeshes.get();lightingBaselines.remove(id);pendingLightingBaselines.remove(id);pendingLightingColors.remove(id);}

        scene=next;revision=tx.revision();scenePublished=true;fullReset|=tx.reset();
        return new SceneUpdateResult(revision);
    }
    @Override public FrameSubmissionAttempt trySubmit(RenderFrameRequest frame){
        ready();Objects.requireNonNull(frame);
        if(handle!=0&&nativeLightingPlan!=null&&!RtxptNative.nativeLightingCanPublish(handle))
            return new FrameSubmissionDeferred(SubmissionDeferralReason.FRAME_RING_FULL,"Return lighting leases before submitting another frame");
        return new FrameSubmitted(submit(frame,true,null,ConsumerScheduling.INDEPENDENT));
    }
    @Override public FrameSubmissionAttempt trySubmitLighting(RenderFrameRequest frame,ConsumerScheduling scheduling,java.util.function.Consumer<LightingFrameLease> output){
        nativeLightingPlan();Objects.requireNonNull(frame);Objects.requireNonNull(output);Objects.requireNonNull(scheduling);
        if(handle!=0&&!RtxptNative.nativeLightingCanPublish(handle))
            return new FrameSubmissionDeferred(SubmissionDeferralReason.FRAME_RING_FULL,"Return lighting leases before submitting another frame");
        return new FrameSubmitted(submit(frame,true,output,scheduling));
    }
    @Override public FrameSubmissionResult submit(RenderFrameRequest frame){
        return submit(frame,false,null,ConsumerScheduling.INDEPENDENT);
    }
    @Override public Optional<RtxptWorldFrameLease> submitWorld(RenderFrameRequest request,RtxptWorldAccess.View view){
        ready();Objects.requireNonNull(request);Objects.requireNonNull(view);
        if(officialOnly||!externalPresentation||nativeScene!=null||nativeLightingPlan==null||lightingReconstruction!=NativeLightingReconstruction.NONE)
            throw new IllegalStateException("Unified world requires external presentation and a managed native scene without host reconstruction");
        if(request.minimumSceneRevision()!=revision||request.sequence()<=0||!request.camera().hasExactProjection()
                ||request.camera().exactProjection().viewportWidth()!=view.width()||request.camera().exactProjection().viewportHeight()!=view.height())
            throw new IllegalArgumentException("World view does not match the retained scene or exact projection");
        if(sharedVisibleSurface!=null||visibleSurfaceShadow.pending()!=null)
            throw new IllegalStateException("A unified world cannot consume a GL receiver publication");
        var packet=new long[1][];
        submit(request,true,null,ConsumerScheduling.INDEPENDENT,view,packet);
        var p=packet[0];
        if(p.length==0)return Optional.empty();
        try{
            var lease=RtxptWorldFrameLease.fromNative(handle,p);
            var frame=lease.frame();
            if(frame.sequence()!=request.sequence()||frame.sceneRevision()!=revision||frame.resourceGeneration()!=view.resourceGeneration()
                    ||frame.width()!=view.width()||frame.height()!=view.height())throw new IllegalStateException("Final world lease disagrees with submitted frame");
            return Optional.of(lease);
        }catch(RuntimeException|Error failure){
            if(p.length>=4)try{RtxptNative.releaseWorldFrame(handle,(int)p[1],p[2],p[3],false);}catch(RuntimeException|Error cleanup){failure.addSuppressed(cleanup);}
            throw failure;
        }
    }
    private FrameSubmissionResult submit(RenderFrameRequest frame,boolean admitted,java.util.function.Consumer<LightingFrameLease> output,ConsumerScheduling scheduling){
        return submit(frame,admitted,output,scheduling,null,null);
    }
    private FrameSubmissionResult submit(RenderFrameRequest frame,boolean admitted,java.util.function.Consumer<LightingFrameLease> output,
            ConsumerScheduling scheduling,RtxptWorldAccess.View world,long[][] worldPacket){
        ready();Objects.requireNonNull(frame);long begin=recorder.clock();
        RtxptInputContract.validateFrame(frame,nativeLightingPlan!=null);
        var projection=frame.camera().hasExactProjection()?frame.camera().exactProjection():null;
        int viewportWidth=projection==null?frame.width():projection.viewportWidth();
        int viewportHeight=projection==null?frame.height():projection.viewportHeight();
        var rasterInput=visibleSurfaceShadow.pending();
        try{visibleSurfaceShadow.validateFrame(frame.sequence(),viewportWidth,viewportHeight);}
        finally{visibleSurfaceShadow.retireFrame();}
        boolean submittedVisibleSurface=sharedVisibleSurface!=null||rasterInput!=null;
        var reservedSurface=sharedVisibleSurface;
        if(frame.sequence()<=submitted||frame.minimumSceneRevision()>revision)throw new IllegalArgumentException("Frame sequence or resident revision mismatch");
        if(frame.width()>16384||frame.height()>16384)throw new IllegalArgumentException("Output extent exceeds the D3D12 limit");
        var opticalEmitters=nativeLightingPlan!=null&&nativeLightingPlan.signals().contains(NativeLightingPlan.Signal.INDIRECT_DIFFUSE)
                ?frame.opticalTriangleEmitters():List.<OpticalTriangleEmitter>of();
        boolean opticalChanged=opticalEmitters!=appliedOpticalEmitters;
        var opticalPacket=opticalChanged?RtxptOpticalEmitterPacket.pack(opticalEmitters):appliedOpticalEmitterPacket;
        if(opticalPacket.containsMedia()){
            if(frame.minimumSceneRevision()!=revision)
                throw new IllegalArgumentException("Optical emitter containment does not describe the current scene revision");
            if(opticalChanged||scene!=residentScene)opticalPacket.validateVolumes(scene);
        }
        if(nativeLightingPlan!=null&&nativeLightingPlan.style().additionMode().ordinal()>=NativeLightingStyle.AdditionMode.HOST_RESPONSE_RATIO_V1.ordinal()&&lightingHostResponse==null)
            throw new IllegalStateException("Publish the host response before HOST_RESPONSE_RATIO_V1");
        // trySubmit already checked this renderer-thread admission. No other
        // frame can be submitted between that check and this call; lease
        // returns can only make additional slots available.
        if(!admitted&&handle!=0&&nativeLightingPlan!=null&&!RtxptNative.nativeLightingCanPublish(handle))throw new IllegalStateException("Lighting output ring is full");
        recorder.add(frame.sequence(),revision,RtxptDiagnostics.Stage.VALIDATION,begin,0,0,false);
        // Independent lighting owns its requested grid and exact projection.
        // The sample's unused presentation targets need that grid, not another
        // full-size copy of the consumer's color/depth surface. Beauty keeps the
        // ordinary frame extent; never alter frame identity or camera matrices.
        int nativeWidth=nativeLightingPlan==null?frame.width():nativeLightingPlan.width();
        int nativeHeight=nativeLightingPlan==null?frame.height():nativeLightingPlan.height();
        boolean reset=fullReset,first=handle==0,extentChanged=width!=nativeWidth||height!=nativeHeight;
        RtxptMemoryResources.PacketPool.Borrow resourceBorrow=null;
        boolean reserved=false;
        // Offer before queuing any changes for this frame. A rejected reservation can then be retried.
        if(output!=null&&!first&&!extentChanged&&!reset&&lightingReconstruction==NativeLightingReconstruction.NONE){
            var plan=nativeLightingPlan;
            var packet=RtxptNative.reserveLightingPacket(handle,frame.sequence(),revision,lightingAttributeGeneration,
                    frame.clock().timeNanos(),frame.clock().deltaNanos(),plan.width(),plan.height(),plan.signalMask(),
                    plan.encoding().ordinal(),plan.style().maximumGi(),plan.diffuseOutput()==NativeLightingPlan.DiffuseOutput.MATERIAL_INDEPENDENT,
                    scheduling==ConsumerScheduling.ORDERED);
            if(packet.length!=0){
                try{RtxptLightingFrameLease.fromNative(handle,packet).offerTo(output);}
                catch(RuntimeException|Error failure){
                    try{RtxptNative.abortLightingOutput(handle,frame.sequence());}catch(RuntimeException|Error cleanup){failure.addSuppressed(cleanup);}
                    throw failure;
                }
                reserved=true;
            }
        }
        FrameSubmissionResult result;
        try{
            if(first){
                sessionRequiresStreamline=nativeLightingPlan==null||lightingReconstruction==NativeLightingReconstruction.DLSS_RR;
                handle=RtxptNative.createSession(runtimeBin.toString(),runtimeCacheRoot.toString(),nativeScene==null?null:nativeScene.toString(),nativeWidth,nativeHeight,externalPresentation,sessionRequiresStreamline,options.arguments());
                if(officialOnly)RtxptNative.officialMode(handle);
                RtxptNative.diagnosticLevel(handle,recorder.level().ordinal());
                RtxptNative.presentation(handle,options.maxBounces(),options.diffuseBounces(),options.reflex(),options.generatedFrames());
                options.applyQuality(handle);
                RtxptNative.denoiser(handle,options.relaxDenoiser());
                RtxptNative.exposure(handle,exposureOffset);
                if(windowTitle!=null)RtxptNative.title(handle,windowTitle);
                if(!overlayText.isEmpty())RtxptNative.overlayText(handle,overlayText);
                if(!overlayChoices.isEmpty())RtxptNative.overlayChoices(handle,overlayChoices.toArray(String[]::new),overlaySelected);
                width=nativeWidth;height=nativeHeight;
            }
            else if(reset&&nativeScene==null)RtxptNative.loadScene(handle,null);
            RtxptNative.frameContext(handle,frame.sequence(),revision);
            if(extentChanged&&!first){RtxptNative.resize(handle,nativeWidth,nativeHeight);width=nativeWidth;height=nativeHeight;}
            // Select the external direct pass before importing materials with explicit sampler policies.
            if(nativeLightingPlan!=null){
                var parameters=RtxptNativeLightingParameters.pack(nativeLightingPlan,frame);
                // Unified lighting evaluates penumbra from current receiver evidence,
                // without allocating a standalone contour pass or exporting its texture.
                if(world!=null)parameters[85]=(float)Math.tan(nativeLightingPlan.sunAngularRadius());
                var containment=frame.cameraMediumInstanceIds();
                if(containment.isEmpty()||!nativeLightingPlan.signals().contains(NativeLightingPlan.Signal.DIELECTRIC_RADIANCE))
                    RtxptNative.nativeLighting(handle,parameters);
                else{
                    if(frame.minimumSceneRevision()!=revision)throw new IllegalArgumentException("Camera containment does not describe the current scene revision");
                    var ids=containment.orElseThrow();
                    var volumes=new String[ids.size()];
                    for(int i=0;i<volumes.length;i++){
                        long id=ids.get(i);var instance=scene.instances.get(id);
                        if(instance==null||instance.mediumBoundary().isEmpty())
                            throw new IllegalArgumentException("Unknown camera medium instance: "+id);
                        volumes[i]="i"+id;
                    }
                    RtxptNative.nativeLightingContainment(handle,parameters,volumes);
                }
            }
            // Clear previous lighting attributes before importing any new receiver data.
            if(nativeLightingPlan!=null&&lightingAttributeReset)RtxptNative.nativeLightingClearAttributes(handle);
            var before=reset?new RtxptScene():residentScene;
            RtxptDelta.Prepared pendingMeshImport=null;
            var items=nativeScene==null?scene.items(frame):List.<RtxptScene.Item>of();
            boolean resourcesChanged=nativeScene==null&&(reset||!scene.meshes.sameSnapshot(before.meshes)||!scene.materials.sameSnapshot(before.materials)||!scene.textures.sameSnapshot(before.textures)||!RtxptScene.sameItems(items,previous));
            if(resourcesChanged){
                begin=recorder.clock();
                if(reset){memoryTextures.clear();memoryMaterialVariants.clear();memoryMeshVariants.clear();}
                geometryReceiversPacked=nativeLightingPlan!=null;
                resourcePackets.meshTransfers(geometryReceiversPacked);
                var delta=RtxptDelta.prepare(before,scene,reset?List.of():previous,items,memoryTextures,memoryMaterialVariants,memoryMeshVariants,resourcePackets,
                        geometryReceiversPacked?lightingBaselines:null);
                recorder.add(frame.sequence(),revision,RtxptDiagnostics.Stage.TRANSLATION,begin,delta.work().itemReads(),delta.memory()==null?0:delta.memory().remaining(),false);
                pendingGeometryVariants=delta.changedVariants();
                if(delta.hasWork()){
                    begin=recorder.clock();boolean failed=true;
                    try{
                        resourceBorrow=resourcePackets.borrow(delta.memory());
                        long meshTransfer=resourcePackets.pendingMeshTransfer();
                        boolean prefix=false;
                         if(world==null&&!first&&!reset&&!extentChanged&&nativeLightingPlan!=null&&delta.meshes()!=0)
                            prefix=meshTransfer!=0?RtxptNative.startResourcesOwned(handle,resourceBorrow.buffer(),meshTransfer)
                                    :RtxptNative.startResources(handle,resourceBorrow.buffer());
                        if(prefix){if(meshTransfer!=0)resourcePackets.transferred();}
                        else{
                            if(meshTransfer!=0){RtxptNative.resourcesMemoryOwned(handle,revision,resourceBorrow.buffer(),meshTransfer);resourcePackets.transferred();}
                            else RtxptNative.resourcesMemory(handle,revision,resourceBorrow.buffer());
                            resourceBorrow.close();resourceBorrow=null;
                        }
                        failed=false;
                    }finally{recorder.add(frame.sequence(),revision,RtxptDiagnostics.Stage.RESOURCES,begin,delta.meshes(),delta.memory().remaining(),failed);}
                    for(var entry:delta.translated().textures.entrySet())memoryTextures.put(entry.getKey(),entry.getValue());
                    scene.textures.forEachChanged(before.textures,(id,value)->{if(value==null)memoryTextures.remove(id);});
                    scene.materials.forEachChanged(before.materials,(id,value)->{if(value==null)memoryMaterialVariants.remove(id);});
                    for(var variant:delta.materialVariants())memoryMaterialVariants.computeIfAbsent(variant.material(),id->new LinkedHashMap<>()).put(variant.name(),variant);
                    pendingMeshImport=delta;
                }
            }
            if(!Objects.equals(camera,frame.camera())){var c=frame.camera();RtxptNative.camera(handle,c.x()+","+c.y()+","+c.z()+","+c.forwardX()+","+c.forwardY()+","+c.forwardZ()+","+c.upX()+","+c.upY()+","+c.upZ(),(float)(2*Math.atan(c.tanHalfFovY())));camera=c;}
            if(nativeScene==null){
                begin=recorder.clock();boolean failed=true;
                try{publishLights(before,frame.environment(),reset);failed=false;}
                finally{recorder.add(frame.sequence(),revision,RtxptDiagnostics.Stage.LIGHTING,begin,scene.sparseSources.size(),0,failed);}
            }
            begin=recorder.clock();boolean failed=true;
            long attributeItems=lightingAttributeReset?lightingInstances.size()+scene.meshes.size():pendingLightingInstances.size()+pendingLightingBaselines.size()+pendingLightingColors.size()+pendingGeometryVariants.size();
            try{prepareNativeLighting(frame,items);failed=false;}
            finally{recorder.add(frame.sequence(),revision,RtxptDiagnostics.Stage.ATTRIBUTES,begin,attributeItems,0,failed);}
            if(opticalChanged||(reset&&!opticalEmitters.isEmpty()))
                RtxptNative.nativeOpticalTriangleEmitters(handle,opticalPacket.records(),opticalPacket.volumes());
            if(!frame.temporalHistoryResets().isEmpty())RtxptNative.resetHistory(handle);
            if(sharedVisibleSurface!=null){
                var target=sharedVisibleSurface;sharedVisibleSurface=null;
                var owners=sharedRasterOwners;sharedRasterOwners=null;
                boolean attached=false;
                try{
                    if(target.frameSequence()==frame.sequence()&&target.viewportWidth()==viewportWidth&&target.viewportHeight()==viewportHeight
                            &&target.gridWidth()==nativeWidth&&target.gridHeight()==nativeHeight
                            &&target.viewportGeneration()==sharedVisibleGeneration
                            &&projection!=null&&projection.jitterConvention()==ExactProjectionState.JitterConvention.NONE){
                        attached=owners==null?RtxptNative.publishVisibleSurface(handle,target.identity(),target.readyValue(),target.frameSequence(),
                                target.viewportGeneration(),target.gridWidth(),target.gridHeight()):
                                RtxptNative.publishRasterReceivers(handle,target.identity(),target.readyValue(),target.frameSequence(),
                                        target.viewportGeneration(),target.gridWidth(),target.gridHeight(),owners);
                        if(attached)borrowedVisibleSurfaces.remove(target.identity());
                    }
                }catch(RuntimeException|LinkageError rejected){
                    // Optional hint transport failure must not replace the current
                    // frame's ordinary lighting. Device errors still fail in frame().
                    System.getLogger(RtxptRenderer.class.getName()).log(System.Logger.Level.DEBUG,
                            "Shared visible-surface hint was not attached",rejected);
                }finally{if(!attached)try{abandonVisibleSurfaceShadowTarget(target,true);}
                    catch(RuntimeException|LinkageError cleanup){System.getLogger(RtxptRenderer.class.getName()).log(
                            System.Logger.Level.DEBUG,"Could not return the shared visible-surface target",cleanup);}}
            }else if(rasterInput!=null){
                float[] packed=RtxptVisibleSurfaceShadow.pack(rasterInput,frame,nativeWidth,nativeHeight);
                if(packed!=null)RtxptNative.uploadVisibleSurface(handle,frame.sequence(),rasterInput.viewportGeneration(),nativeWidth,nativeHeight,packed);
            }
            begin=recorder.clock();failed=true;
            try{
                if(world!=null){
                    var field=world.field();
                    var near=world.nearby();
                    long[] versions=null;int[][] bricks=null;
                    if(near!=null){
                        versions=new long[near.length];bricks=new int[near.length][];
                        for(int i=0;i<near.length;i++)if(near[i]!=null){
                            versions[i]=near[i].version;bricks[i]=near[i].nativeWords();
                        }
                    }
                    worldPacket[0]=RtxptNative.worldFrameWithField(handle,frame.sequence(),revision,world.resourceGeneration(),
                            world.width(),world.height(),nativeWidth,nativeHeight,world.viewProjection(),world.origin(),world.fogColor(),world.draws(),
                            field==null?0:field.version,field==null?0:field.x,field==null?0:field.y,field==null?0:field.z,
                            field==null?null:field.nativeCells(),world.surfaceFrame(),versions,bricks);
                }
                else if(RtxptNative.frame(handle)==0){windowClosed=true;throw new IllegalStateException("RTXPT window closed before frame completion");}
                failed=false;
            }
            finally{recorder.add(frame.sequence(),revision,RtxptDiagnostics.Stage.RTXPT_FRAME,begin,1,0,failed);}
            if(resourceBorrow!=null){resourceBorrow.close();resourceBorrow=null;}
            if(first&&RtxptOptions.hasRequiredFeatures(featureProfile))
                RtxptOptions.validateRequired(featureProfile,renderingState(),presentationState());
            if(pendingMeshImport!=null)RtxptDelta.commitMeshVariants(memoryMeshVariants,pendingMeshImport);
            if(reset)resourcePackets.clear();
            appliedOpticalEmitters=opticalEmitters;appliedOpticalEmitterPacket=opticalPacket;
            submitted=completed=frame.sequence();residentScene=scene;previous=items;fullReset=false;scene.retireResourceSnapshots();
            var reasons=EnumSet.noneOf(HistoryInvalidationReason.class);
            if(first)reasons.add(HistoryInvalidationReason.FIRST_FRAME);
            else if(reset)reasons.add(HistoryInvalidationReason.SCENE_TOPOLOGY_CHANGED);
            else if(resourcesChanged)reasons.add(HistoryInvalidationReason.SCENE_CONTENT_CHANGED);
            if(extentChanged)reasons.add(HistoryInvalidationReason.OUTPUT_EXTENT_CHANGED);
            for(var reason:frame.temporalHistoryResets())reasons.add(HistoryInvalidationReason.valueOf(reason.name()));
            result=FrameSubmissionResult.accepted(submitted,revision,reasons);
        }catch(RuntimeException|Error failure){
            if(worldPacket!=null&&worldPacket[0]!=null&&worldPacket[0].length>=4)try{
                var packet=worldPacket[0];RtxptNative.releaseWorldFrame(handle,(int)packet[1],packet[2],packet[3],false);
            }catch(RuntimeException|Error cleanup){failure.addSuppressed(cleanup);}
            if(submittedVisibleSurface&&handle!=0)try{
                clearVisibleSurfaceShadowState();RtxptNative.invalidateVisibleSurface(handle);
                if(reservedSurface!=null){
                    borrowedVisibleSurfaces.remove(reservedSurface.identity());
                    RtxptNative.abandonVisibleSurface(handle,reservedSurface.identity(),reservedSurface.readyValue(),true);
                }
            }
                catch(RuntimeException|Error cleanup){failure.addSuppressed(cleanup);}
            if(reserved)try{RtxptNative.abortLightingOutput(handle,frame.sequence());}catch(RuntimeException|Error cleanup){failure.addSuppressed(cleanup);}
            if(resourceBorrow!=null){RtxptNative.waitResources(handle);resourceBorrow.close();}
            resourcePackets.releaseMeshTransfer();
            try{close();}catch(RuntimeException|Error cleanup){failure.addSuppressed(cleanup);}
            throw failure;
        }
        if(output!=null&&!reserved){
            var packet=RtxptNative.nativeLightingFrame(handle);
            if(packet.length==0)throw new IllegalStateException("Submitted lighting frame has no output");
            RtxptLightingFrameLease.fromNative(handle,packet).offerTo(output);
        }
        return result;
    }
    private void publishLights(RtxptScene before,EnvironmentState nextEnvironment,boolean reset){
        boolean nativeLighting=nativeLightingPlan!=null;
        boolean firstNativeLighting=nativeLighting&&appliedLightingPlan==null;
        boolean environmentChanged=reset||firstNativeLighting||!Objects.equals(environment,nextEnvironment);
        if(!reset&&scene.lights.sameSnapshot(before.lights)&&scene.sparseSources.sameSnapshot(before.sparseSources)&&!environmentChanged)return;
        var lights=new ArrayList<SceneLight>();var removedLights=new ArrayList<Long>();
        scene.lights.forEachChanged(before.lights,(id,value)->{if(value==null)removedLights.add(id);else lights.add(value);});
        if(reset||!lights.isEmpty()||!removedLights.isEmpty()||environmentChanged){
            var packet=RtxptLighting.of(nextEnvironment,lights);var all=packet.records();
            // Independent lighting keeps the map across scene resets and ignores
            // the unused constant fallback while a map is set. Keep beauty's sky
            // publication unchanged; its analytic mode also reads the header.
            var sky=!nativeLighting&&environmentChanged?packet.sky():packet.skyPatch(firstNativeLighting?null:environment);
            RtxptNative.lightingPatch(handle,lights.stream().mapToLong(SceneLight::id).toArray(),Arrays.copyOfRange(all,16,all.length),removedLights.stream().mapToLong(Long::longValue).toArray(),packet.sun(),sky);
        }
        var sources=new ArrayList<SparseLightSource>();var removed=new ArrayList<Long>();
        scene.sparseSources.forEachChanged(before.sparseSources,(id,value)->{if(value==null)removed.add(id);else sources.add(value);});
        if(!officialOnly&&(reset||!sources.isEmpty()||!removed.isEmpty()))RtxptNative.sparseLighting(handle,sources.stream().mapToLong(SparseLightSource::id).toArray(),RtxptSparseSources.pack(sources),removed.stream().mapToLong(Long::longValue).toArray(),reset);
        environment=nextEnvironment;
    }
    private NativeLightingPlan lightingPublicationPlan(){return nativeLightingPlan();}
    void prewarmDirectChannelMaximum() {
        nativeLightingPlan();
        if (handle == 0) throw new IllegalStateException("Submit a native lighting frame before prewarming variants");
        RtxptNative.prewarmDirectChannelMaximum(handle);
    }
    @Override public NativeLightingPlan nativeLightingPlan(){ready();if(nativeLightingPlan==null)throw new IllegalStateException("Select native lighting first");return nativeLightingPlan;}
    @Override public void nativeLightingPlan(NativeLightingPlan plan){
        ready();Objects.requireNonNull(plan);
        if(officialOnly)throw new UnsupportedOperationException("Official RTXPT does not provide adapter lighting-gain outputs");
        if(options.quality().beautyTransport()!=PathTracingQualityOptions.BeautyTransport.NATIVE)
            throw new IllegalArgumentException("Analytic beauty and independent lighting signals are separate output modes");
        if(!externalPresentation||nativeScene!=null||options.reconstruction()!=Reconstruction.NONE||options.standaloneDenoiser()||options.restirDi()||options.restirGi()||options.sharc())throw new IllegalArgumentException("Native lighting requires an external finite-signal configuration");
        validateDiffuseReconstruction(plan,lightingReconstruction);
        nativeLightingPlan=plan;
        scene.selectNativeLighting();
    }
    @Override public void publishLightingAttributes(NativeLightingPublication publication){
        ready();Objects.requireNonNull(publication);lightingPublicationPlan();
        if(publication.generation()<=lightingAttributeGeneration)throw new IllegalArgumentException("Lighting attribute generations must increase");
        var instanceIds=new HashSet<Long>();var meshIds=new HashSet<Long>();
        for(var value:publication.instances())if(!instanceIds.add(value.id())||!scene.instances.containsKey(value.id()))throw new IllegalArgumentException("Unknown or duplicate lighting instance: "+value.id());
        for(var value:publication.baselines())if(!meshIds.add(value.meshId())||!scene.meshes.containsKey(value.meshId())||value.coordinates().length!=scene.meshes.get(value.meshId()).vertexCount()*2)
            throw new IllegalArgumentException("Unknown, duplicate or mismatched baseline mesh: "+value.meshId());
        for(var value:publication.instances())lightingInstances.put(value.id(),value);
        for(var value:publication.baselines())lightingBaselines.put(value.meshId(),value.coordinates());
        pendingLightingInstances.addAll(instanceIds);pendingLightingBaselines.addAll(meshIds);
        var lookup=publication.baselineLookup();
        if(lookup!=null)lightingBaselineLookup=lookup;
        if(publication.hostResponse()!=null)lightingHostResponse=publication.hostResponse();
        if(lookup!=null||publication.hostResponse()!=null){
            if(lightingBaselineLookup==null){
                lightingBaselineLookup=new float[512];
                for(int sky=0;sky<16;sky++)for(int local=0;local<16;local++){
                    int index=(sky*16+local)*2;lightingBaselineLookup[index]=local/15f;lightingBaselineLookup[index+1]=sky/15f;
                }
            }
            pendingBaselineLookup=Arrays.copyOf(lightingBaselineLookup,lightingHostResponse==null?512:1280);
            if(lightingHostResponse!=null)System.arraycopy(lightingHostResponse.values(),0,pendingBaselineLookup,512,NativeLightingHostResponse.SAMPLES);
        }
        if(publication.applicationData()!=null){applicationData.publish(publication.applicationData());lightingApplicationBytes=applicationData.capacity();}
        lightingAttributeGeneration=publication.generation();
    }
    @Override public void writeVisibleSurfaceShadow(VisibleSurfaceShadowInput input){
        ready();
        // Clear first even when validation below fails: stale data is never retained.
        clearVisibleSurfaceShadowState();
        if(officialOnly)throw new UnsupportedOperationException("Official RTXPT has no raster receiver input");
        lightingPublicationPlan();visibleSurfaceShadow.accept(Objects.requireNonNull(input),submitted+1);
    }
    @Override public void clearVisibleSurfaceShadow(){ready();clearVisibleSurfaceShadowState();}
    private long[] sharedRasterOwners;
    private void clearVisibleSurfaceShadowState(){
        sharedRasterOwners=null;
        visibleSurfaceShadow.clear();
        if(sharedVisibleSurface!=null)abandonVisibleSurfaceShadowTarget(sharedVisibleSurface,true);
    }
    @Override public Optional<VisibleSurfaceShadowTarget> acquireVisibleSurfaceShadowTarget(long sequence,long generation,
            int viewportWidth,int viewportHeight,int gridWidth,int gridHeight){
        ready();
        if(officialOnly||handle==0||nativeLightingPlan==null||sequence<=submitted||generation<=0
                ||viewportWidth<=0||viewportHeight<=0||viewportWidth>16384||viewportHeight>16384
                ||gridWidth<=0||gridHeight<=0||gridWidth>viewportWidth||gridHeight>viewportHeight)return Optional.empty();
        boolean resized=viewportWidth!=sharedVisibleWidth||viewportHeight!=sharedVisibleHeight
                ||gridWidth!=sharedVisibleGridWidth||gridHeight!=sharedVisibleGridHeight;
        if(generation<sharedVisibleGeneration||(resized&&generation==sharedVisibleGeneration))return Optional.empty();
        sharedVisibleGeneration=generation;sharedVisibleWidth=viewportWidth;sharedVisibleHeight=viewportHeight;
        sharedVisibleGridWidth=gridWidth;sharedVisibleGridHeight=gridHeight;
        var d=RtxptNative.acquireVisibleSurface(handle,sequence,generation,gridWidth,gridHeight);
        if(d.length==0)return Optional.empty();
        if(d.length!=9||d[6]!=gridWidth||d[7]!=gridHeight||d[8]!=generation){
            if(d.length>=6)RtxptNative.abandonVisibleSurface(handle,d[0],d[5],false);
            throw new IllegalStateException("Invalid shared visible-surface ABI");
        }
        VisibleSurfaceShadowTarget target;
        try{target=new VisibleSurfaceShadowTarget(d[0],d[1],d[2],d[3],d[4],d[5],sequence,generation,
                viewportWidth,viewportHeight,gridWidth,gridHeight);}
        catch(IllegalArgumentException invalid){
            RtxptNative.abandonVisibleSurface(handle,d[0],d[5],false);
            throw invalid;
        }
        borrowedVisibleSurfaces.put(target.identity(),target);
        return Optional.of(target);
    }
    @Override public void publishRasterReceivers(VisibleSurfaceShadowTarget target,long[] instanceIds){
        if(instanceIds.length==0||instanceIds.length>16383)throw new IllegalArgumentException("Invalid raster owner count");
        var owned=instanceIds.clone();
        for(long id:owned)if(id<0)throw new IllegalArgumentException("Invalid receiver instance ID");
        publishVisibleSurfaceShadowTarget(target);
        sharedRasterOwners=owned;
    }
    @Override public void publishVisibleSurfaceShadowTarget(VisibleSurfaceShadowTarget target){
        ready();
        if(sharedVisibleSurface==target&&target!=null)return;
        clearVisibleSurfaceShadowState();
        if(officialOnly||handle==0||nativeLightingPlan==null)throw new UnsupportedOperationException("Shared raster receiver input is unavailable");
        if(borrowedVisibleSurfaces.get(Objects.requireNonNull(target).identity())!=target
                ||target.frameSequence()<=submitted||target.viewportGeneration()!=sharedVisibleGeneration
                ||target.viewportWidth()!=sharedVisibleWidth||target.viewportHeight()!=sharedVisibleHeight
                ||target.gridWidth()!=sharedVisibleGridWidth||target.gridHeight()!=sharedVisibleGridHeight)
            throw new IllegalArgumentException("Stale visible-surface target");
        sharedVisibleSurface=target;
    }
    @Override public void abandonVisibleSurfaceShadowTarget(VisibleSurfaceShadowTarget target,boolean signaled){
        ready();
        if(handle!=0&&borrowedVisibleSurfaces.get(target.identity())==target){
            boolean published=sharedVisibleSurface==target;
            RtxptNative.abandonVisibleSurface(handle,target.identity(),target.readyValue(),signaled||published);
            borrowedVisibleSurfaces.remove(target.identity());
            if(published){sharedVisibleSurface=null;sharedRasterOwners=null;}
        }
    }
    @Override public void quarantineVisibleSurfaceShadowTarget(VisibleSurfaceShadowTarget target){
        ready();
        if(handle!=0&&borrowedVisibleSurfaces.get(target.identity())==target){
            if(sharedVisibleSurface==target)throw new IllegalStateException("A published reservation must be retired normally");
            RtxptNative.quarantineVisibleSurface(handle,target.identity(),target.readyValue());
            borrowedVisibleSurfaces.remove(target.identity());
        }
    }
    @Override public void patchLightingApplicationData(NativeLightingApplicationPatch patch){
        ready();lightingPublicationPlan();Objects.requireNonNull(patch);
        var source=patch.data();int bytes=source.remaining();
        if(patch.generation()<=lightingAttributeGeneration)throw new IllegalArgumentException("Application patch generations must increase with attribute publications");
        if(patch.offset()>lightingApplicationBytes-bytes)
            throw new IllegalArgumentException("Application patch must remain within the existing publication and extension capacity");
        applicationData.patch(patch.offset(),source);
        lightingAttributeGeneration=patch.generation();
    }

    private void prepareNativeLighting(RenderFrameRequest frame,List<RtxptScene.Item> items){
        if(nativeLightingPlan==null)return;
        if(appliedLightingPlan==null||appliedLightingPlan.encoding()!=nativeLightingPlan.encoding()){
            RtxptNative.nativeLightingEncoding(handle,nativeLightingPlan.encoding().ordinal());
        }
        if(appliedReconstructionDivisor!=lightingReconstructionDivisor){
            RtxptNative.nativeLightingReconstructionScale(handle,lightingReconstructionDivisor);
            appliedReconstructionDivisor=lightingReconstructionDivisor;
        }
        if(appliedReconstruction!=lightingReconstruction||!frame.temporalHistoryResets().isEmpty()){
            RtxptNative.nativeLightingReconstruction(handle,lightingReconstruction==NativeLightingReconstruction.DLSS_RR,!frame.temporalHistoryResets().isEmpty());
            appliedReconstruction=lightingReconstruction;
        }
        appliedLightingPlan=nativeLightingPlan;
        RtxptNative.nativeLightingClock(handle,frame.clock().timeNanos(),frame.clock().deltaNanos());
        boolean reset=lightingAttributeReset;
        boolean geometryInputsChanged=reset||!pendingGeometryVariants.isEmpty()||!pendingLightingBaselines.isEmpty()||!pendingLightingColors.isEmpty();
        if(geometryInputsChanged){
            var variants=new LinkedHashMap<String,RtxptScene.Item>();
            if(reset)for(var item:items)variants.putIfAbsent(RtxptScene.meshName(item),item);
            else {
                if(!geometryReceiversPacked)for(var item:pendingGeometryVariants)variants.putIfAbsent(RtxptScene.meshName(item),item);
                var meshIds=new HashSet<>(pendingLightingBaselines);meshIds.addAll(pendingLightingColors);
                for(long mesh:meshIds)for(long id:scene.instancesUsingMesh(mesh)){
                    var item=scene.item(id);variants.putIfAbsent(RtxptScene.meshName(item),item);
                }
                if(!meshIds.isEmpty())for(int index=scene.instances.size();index<items.size();index++){
                    var item=items.get(index);if(meshIds.contains(item.mesh()))variants.putIfAbsent(RtxptScene.meshName(item),item);
                }
            }
            var geometryNames=new HashSet<String>();for(var item:pendingGeometryVariants)geometryNames.add(RtxptScene.meshName(item));
            var batch=new ArrayList<RtxptAttributeBatch.Entry>();
            for(var item:variants.values()){
                String name=RtxptScene.meshName(item);
                if(geometryReceiversPacked&&geometryNames.contains(name))continue;
                boolean baseline=reset||geometryNames.contains(name)||pendingLightingBaselines.contains(item.mesh());
                boolean color=reset||geometryNames.contains(name)||pendingLightingColors.contains(item.mesh());
                var mesh=scene.meshes.get(item.mesh());
                batch.add(RtxptAttributeBatch.canonical(name+":0",mesh,lightingBaselines.get(item.mesh()),baseline,color));
            }
            RtxptAttributeBatch.submit(handle,revision,batch);
        }
        pendingGeometryVariants=List.of();geometryReceiversPacked=false;
        applicationData.flushPatches(lightingAttributeGeneration,(generation,offset,bytes)->RtxptNative.nativeLightingApplicationPatch(handle,generation,offset,bytes));
        var primitiveBatch=frame.primitiveBatch();
        for(long mesh:pendingLightingBaselines)pendingLightingInstances.addAll(scene.instancesUsingMesh(mesh));
        boolean primitiveRolesChanged=reset||primitiveBatch!=appliedLightingPrimitives||!pendingLightingBaselines.isEmpty();
        if(reset||appliedLightingAttributeGeneration!=lightingAttributeGeneration||!pendingLightingInstances.isEmpty()
                ||primitiveRolesChanged){
            var instanceIds=reset?scene.instances.keySet():pendingLightingInstances;
            try{
                for(long id:instanceIds){
                    var instance=scene.instances.get(id);
                    if(instance==null)continue;
                    long mesh=instance.meshAssetId();
                    lightingRows.add(scene.item(id).name(),lightingInstances.get(id),instance.packedLight(),instance.surfaceVisibility(),
                            scene.meshes.get(mesh),lightingBaselines.containsKey(mesh),instance.visibilityMask(),instance.castsShadow(),null);
                }
                if(primitiveRolesChanged)for(int i=0;i<primitiveBatch.size();i++){
                    var primitive=primitiveBatch.primitives().get(i);
                    long mesh=primitive.meshAssetId();
                    if(!reset&&i<appliedLightingPrimitives.size()&&!pendingLightingBaselines.contains(mesh)
                            &&RtxptLightingRoles.same(primitive,appliedLightingPrimitives.primitives().get(i)))continue;
                    lightingRows.add(RtxptScene.primitiveName(i),null,primitive.packedLight(),primitive.surfaceVisibility(),
                            scene.meshes.get(mesh),lightingBaselines.containsKey(mesh),primitive.visibilityMask(),primitive.castsShadow(),primitive);
                }
                lightingRows.publish(handle,lightingAttributeGeneration,pendingBaselineLookup,applicationData.fullPublication());
            }finally{
                lightingRows.clear();
            }
            appliedLightingAttributeGeneration=lightingAttributeGeneration;
            applicationData.publicationApplied();
        }
        appliedLightingPrimitives=primitiveBatch;

        pendingLightingInstances.clear();pendingLightingBaselines.clear();pendingLightingColors.clear();pendingBaselineLookup=null;
        lightingAttributeReset=false;

    }

    @Override public Execution nativeLightingExecution(){ready();var n=handle==0?new long[8]:RtxptNative.nativeLightingTelemetry(handle);return new Execution(n[0]!=0,(int)n[1],(int)n[2],(int)n[3],n[4],n[5],n[6],n[7]);}
    @Override public Optional<LightingFrameLease> acquireLightingFrame(){ready();nativeLightingPlan();if(handle==0)return Optional.empty();var packet=RtxptNative.nativeLightingFrame(handle);return packet.length==0?Optional.empty():Optional.of(RtxptLightingFrameLease.fromNative(handle,packet));}
    @Override public void lightingReconstruction(NativeLightingReconstruction value){
        ready();Objects.requireNonNull(value);
        validateDiffuseReconstruction(nativeLightingPlan,value);
        if(handle!=0&&!sessionRequiresStreamline&&value==NativeLightingReconstruction.DLSS_RR)
            throw new IllegalStateException("Select DLSS_RR before the first submit, or reopen the renderer to enable Streamline");
        lightingReconstruction=value;
    }
    static void validateDiffuseReconstruction(NativeLightingPlan plan,NativeLightingReconstruction reconstruction){
        if(plan!=null&&plan.diffuseOutput()==NativeLightingPlan.DiffuseOutput.MATERIAL_INDEPENDENT
                &&reconstruction!=NativeLightingReconstruction.NONE)
            throw new IllegalArgumentException("Material-independent diffuse output requires reconstruction NONE");
    }
    @Override public void resetLightingReconstruction(){ready();nativeLightingPlan();if(handle!=0)RtxptNative.nativeLightingReconstruction(handle,lightingReconstruction==NativeLightingReconstruction.DLSS_RR,true);}
    @Override public void lightingReconstructionScale(int divisor){ready();if(divisor!=1&&divisor!=2&&divisor!=4)throw new IllegalArgumentException("Reconstruction divisor must be 1, 2 or 4");lightingReconstructionDivisor=divisor;}
    @Override public ReconstructionState lightingReconstruction(){ready();var n=handle==0?new long[7]:RtxptNative.nativeLightingReconstructionState(handle);return new ReconstructionState(NativeLightingReconstruction.values()[Math.toIntExact(n[0])],NativeLightingReconstruction.values()[Math.toIntExact(n[1])],Math.toIntExact(n[2]),Math.toIntExact(n[3]),n[4],n[5],n[6]!=0);}
    void captureNativeLighting(Path path,int signal){ready();if(handle==0)throw new IllegalStateException("Submit before capturing");RtxptNative.nativeLightingCapture(handle,path.toAbsolutePath().toString(),signal);}
    @Override public Capacity sparseLightingCapacity(){ready();return new Capacity(262144,32,96);}
    @Override public UpdateStatus sparseLightingStatus(){ready();var n=handle==0?new long[8]:RtxptNative.sparseLightingTelemetry(handle);return new UpdateStatus(scene.sparseSources.size(),n[0]==0?0:n[0]*2-1,n[1],n[2],n[3],n[4],n[5],n[6],n[7]);}
    @Override public void loadNativeScene(Path path){ready();if(options.quality().beautyTransport()!=PathTracingQualityOptions.BeautyTransport.NATIVE)throw new IllegalStateException("Analytic beauty requires API scene/light publications; native files use NATIVE transport");if(nativeLightingPlan!=null)throw new IllegalStateException("Retained lighting and native file scenes are separate inputs");nativeScene=Objects.requireNonNull(path).toAbsolutePath().normalize();if(handle!=0)RtxptNative.loadScene(handle,nativeScene.toString());}
    @Override public long windowHandle(){ready();if(handle==0)throw new IllegalStateException("Submit first");return RtxptNative.window(handle);}
    @Override public void setWindowTitle(String title){ready();Objects.requireNonNull(title);if(Objects.equals(windowTitle,title))return;windowTitle=title;if(handle!=0)RtxptNative.title(handle,title);}
    @Override public void setExposureOffset(float offset){
        ready();
        if(!Float.isFinite(offset)||offset < -12f||offset > 12f)throw new IllegalArgumentException("Exposure offset must be finite and in [-12,12]");
        if(Float.compare(exposureOffset,offset)==0)return;
        exposureOffset=offset;
        if(handle!=0)RtxptNative.exposure(handle,offset);
    }
    @Override public PresentationState presentationState(){
        ready();if(handle==0)throw new IllegalStateException("Submit first");
        var n=RtxptNative.presentationState(handle);
        if(n.length!=10)throw new IllegalStateException("Invalid native presentation state");
        return new PresentationState(Math.toIntExact(n[0]),Math.toIntExact(n[1]),Math.toIntExact(n[2]),Math.toIntExact(n[3]),Math.toIntExact(n[4]),Math.toIntExact(n[5]),Math.toIntExact(n[6]),Math.toIntExact(n[7]),n[8]!=0,n[9]!=0);
    }
    @Override public ExposureState exposureState(){
        ready();if(handle==0)throw new IllegalStateException("Submit first");
        var n=RtxptNative.exposureState(handle);
        if(n.length!=3)throw new IllegalStateException("Invalid native exposure state");
        return new ExposureState(n[0]!=0,n[1],n[2]);
    }
    @Override public WindowState windowState(){
        ready();if(handle==0)throw new IllegalStateException("Submit first");
        var n=RtxptNative.windowState(handle);
        if(n.length!=12)throw new IllegalStateException("Invalid native window state");
        return new WindowState(Math.toIntExact(n[0]),Math.toIntExact(n[1]),Math.toIntExact(n[2]),Math.toIntExact(n[3]),Math.toIntExact(n[4]),Math.toIntExact(n[5]),Math.toIntExact(n[6]),Math.toIntExact(n[7]),Math.toIntExact(n[8]),Math.toIntExact(n[9]),n[10]!=0,n[11]!=0);
    }
    @Override public Denoiser denoiserState(){
        ready();if(handle==0)throw new IllegalStateException("Submit first");
        int n=RtxptNative.denoiserState(handle);
        if(n<0||n>=Denoiser.values().length)throw new IllegalStateException("Invalid native denoiser state");
        return Denoiser.values()[n];
    }
    @Override public ExecutionState executionState(){
        ready();if(handle==0)throw new IllegalStateException("Submit first");
        var n=RtxptNative.executionState(handle);
        if(n.length!=5)throw new IllegalStateException("Invalid native execution counters");
        return new ExecutionState(n[0],n[1],n[2],n[3],n[4]!=0);
    }
    @Override public String frameStatistics(){
        ready();if(handle==0)throw new IllegalStateException("Submit first");
        return RtxptNative.frameStatistics(handle);
    }
    @Override public RenderingState renderingState(){
        ready();if(handle==0)throw new IllegalStateException("Submit first");
        var n=RtxptNative.renderingState(handle);
        if(n.length!=17||n[1]<0||n[1]>=Reconstruction.values().length||n[5]<0||n[5]>=Denoiser.values().length)throw new IllegalStateException("Invalid native rendering state");
        return new RenderingState(n[0]!=0,Reconstruction.values()[Math.toIntExact(n[1])],Math.toIntExact(n[2]),Math.toIntExact(n[3]),
                n[4]!=0,Denoiser.values()[Math.toIntExact(n[5])],Math.toIntExact(n[6]),Math.toIntExact(n[7]),
                n[8]!=0,n[9]!=0,n[10]!=0,n[11]!=0,n[12]!=0,n[13]!=0,Math.toIntExact(n[14]),n[15]!=0,n[16]!=0);
    }
    @Override public void setOverlayText(String text){
        ready();Objects.requireNonNull(text);
        if(overlayText.equals(text))return;
        overlayText=text;if(handle!=0)RtxptNative.overlayText(handle,text);
    }
    @Override public void setOverlayChoices(List<String> choices,int selected){
        ready();var copy=List.copyOf(Objects.requireNonNull(choices));
        if(copy.size()>64||selected< -1||selected>=copy.size()||(!copy.isEmpty()&&selected<0))throw new IllegalArgumentException("Invalid overlay choices or selection");
        overlayChoices=copy;overlaySelected=selected;
        if(handle!=0)RtxptNative.overlayChoices(handle,copy.toArray(String[]::new),selected);
    }
    @Override public int overlaySelection(){ready();return handle==0?overlaySelected:RtxptNative.overlaySelection(handle);}
    @Override public void awaitIdle(){ready();if(handle!=0)RtxptNative.awaitIdle(handle);}
    @Override public void capture(Path png){ready();if(handle==0)throw new IllegalStateException("Submit first");RtxptNative.capture(handle,png.toAbsolutePath().toString());}
    @Override public void close(){
        if(closed)return;ready();
        clearVisibleSurfaceShadowState();
        if(handle!=0&&nativeLightingPlan!=null&&!RtxptNative.nativeLightingConsumersRetired(handle))throw new IllegalStateException("Complete imported lighting consumers before closing");
        if(handle!=0)RtxptNative.close(handle);
        borrowedVisibleSurfaces.clear();
        handle=0;closed=true;recorder.close();scene=new RtxptScene();residentScene=new RtxptScene();previous=List.of();memoryTextures.clear();memoryMaterialVariants.clear();memoryMeshVariants.clear();resourcePackets.close();
        appliedOpticalEmitters=List.of();appliedOpticalEmitterPacket=RtxptOpticalEmitterPacket.pack(List.of());
        lightingInstances.clear();lightingBaselines.clear();pendingLightingInstances.clear();pendingLightingBaselines.clear();pendingLightingColors.clear();pendingGeometryVariants=List.of();
        pendingBaselineLookup=null;lightingBaselineLookup=null;lightingHostResponse=null;applicationData.clear();
    }
}
