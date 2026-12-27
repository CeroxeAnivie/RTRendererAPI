package top.ceroxe.rt.renderer.rtxpt;

import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.HashMap;
import java.util.Map;

/** Run in separate JVM hosts for dense and regional; compare the real GPU readbacks. */
public final class RtxptRegionalDirectNativeSelfTest {
    private static final int W=161,H=113;
    private static final long[] NONE={};
    private static float[] source(float x,float radius){
        float[] r=new float[24];r[0]=x;r[1]=-.18f;r[2]=-2.88f;r[6]=-1;r[7]=radius;
        r[8]=1;r[9]=.3f;r[10]=.1f;r[11]=4;r[15]=1;r[16]=1;r[17]=-1;r[19]=2;r[20]=1;r[23]=3;
        return r;
    }
    private static float[] analytic(float x,boolean spot){
        return new float[]{x,-.24f,-2.73f,spot?2:1, 0,0,-1,.31f, 1,.48f,.15f,3, .95f,.8f,1,0};
    }
    private static final float[] SUN={0,0,0,0,0,0,-1,0,1,1,1,1,0,0,1,0};
    private static void edit(long h,long id,float x,float radius){
        RtxptNative.sparseLighting(h,new long[]{id},source(x,radius),NONE,false);
    }
    private static float[] hints(int mode){
        float[] pixels=new float[4*W*H];
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            double u=((x+.5)*2/W-1)*.57735026,v=(1-(y+.5)*2/H)*.57735026;
            int a=4*(y*W+x);
            pixels[a]=(float)(Math.sqrt(1+u*u+v*v)*switch(mode){case 1->1;case 2->5;case 3->0;default->3;});
            if(mode==4)pixels[a+1]=1;else if(mode!=5)pixels[a+3]=1;
        }
        return pixels;
    }
    private static void text(ByteBuffer packet,String value){
        byte[] bytes=value.getBytes(StandardCharsets.UTF_8);packet.putInt(bytes.length).put(bytes);
    }
    private static void floats(ByteBuffer packet,float... values){
        packet.putInt(values.length);for(float value:values)packet.putFloat(value);
    }
    private static void triangle(ByteBuffer packet,String mesh,float x,float tilt,boolean reshaped){
        text(packet,mesh);packet.putInt(0);
        floats(packet,x-.16f,-.15f,-2.65f,x+.16f,-.15f,-2.65f,x,.17f,-2.65f);
        floats(packet,tilt,0,1,tilt,0,1,tilt,0,1);
        floats(packet,1,0,0,1,1,0,0,1,1,0,0,1);floats(packet,0,0,1,0,.5f,1);
        packet.putInt(3).putInt(reshaped?1:0).putInt(reshaped?2:1).putInt(reshaped?0:2).putInt(1);
        text(packet,"proof-material");packet.putInt(1).putInt(0);
    }
    private static void node(ByteBuffer packet,String instance,String mesh,float x,float y){
        text(packet,instance);text(packet,mesh);floats(packet,1,0,0,x,0,1,0,y,0,0,1,0);
    }
    private static ByteBuffer geometryPacket(int step){
        boolean create=step==21,mixed=step==24,pose=step==23;
        ByteBuffer packet=ByteBuffer.allocateDirect(4096).order(ByteOrder.LITTLE_ENDIAN);
        packet.putInt(0x52445259).putInt(0).putInt(0).putInt(pose?0:create||mixed?2:1);
        // Geometry PFM exports RGB (normal), not the distance in alpha.
        if(!pose)triangle(packet,"regional-shared",step==22?.28f:step==25?-.32f:0,.38f,step==25);
        if(create||mixed)triangle(packet,"regional-other",0,mixed?.3f:-.24f,false);
        packet.putInt(0).putInt(create?3:pose?1:0);
        if(create||pose)node(packet,"regional-left","regional-shared",-.72f,pose?.26f:0);
        if(create){node(packet,"regional-right","regional-shared",.72f,0);node(packet,"regional-other","regional-other",0,-.63f);}
        packet.putInt(0).putInt(0).putInt(0);
        return packet.flip().slice().order(ByteOrder.LITTLE_ENDIAN);
    }
    private static Path capture(long h,Path out,String ref,int frame,int signal)throws Exception{
        var path=out.resolve(frame+"-"+signal+".pfm");RtxptNative.nativeLightingCapture(h,path.toString(),signal);
        if(ref!=null&&Files.mismatch(path,Path.of(ref).resolve(path.getFileName()))!=-1)
            throw new AssertionError("Dense output mismatch: "+path);
        return path;
    }
    private static int changedHalf(byte[] a,byte[] b,int startX,int endX){
        int start=0;for(int line=0;line<3;line++)while(a[start++]!='\n'){}
        int changes=0;
        for(int y=0;y<H;y++)for(int x=startX;x<endX;x++){
            int at=start+(y*W+x)*12;
            if(!Arrays.equals(a,at,at+12,b,at,at+12))changes++;
        }
        return changes;
    }
    private static void geometry(long h,Path out,String ref)throws Exception{
        var p=RtxptProductionProof.parameters(W,H);
        p[42]=7; // raw direct, raw/flux indirect, and receiver normal-distance
        RtxptNative.nativeLighting(h,p);
        long revision=1;
        byte[] previous=null;
        for(int frame=21;frame<=39;frame++){
            if(frame==38)continue; // no producer publication may bridge this gap
            if(frame<=25)RtxptNative.resourcesMemory(h,++revision,geometryPacket(frame));
            if(frame==26){ // nonzero GI must never become a regional direct candidate
                p[43]=1;p[57]=1;RtxptNative.nativeLighting(h,p);
            }
            if(frame==28){
                RtxptNative.resetHistory(h);
                p[43]=0;RtxptNative.nativeLighting(h,p);
            }
            if(frame==30||frame==31)RtxptNative.lightingPatch(h,new long[]{71},analytic(frame==30?-.68f:.62f,false),NONE,SUN,new float[0]);
            if(frame==32||frame==33)RtxptNative.lightingPatch(h,new long[]{72},analytic(frame==32?-.25f:.24f,true),NONE,SUN,new float[0]);
            if(frame==34)RtxptNative.lightingPatch(h,NONE,new float[0],new long[]{71},SUN,new float[0]); // spot changes dense slot
            if(frame==35)RtxptNative.lightingPatch(h,NONE,new float[0],new long[]{72},SUN,new float[0]);
            if(!RtxptNative.nativeLightingCanPublish(h))throw new AssertionError("No geometry output capacity at "+frame);
            RtxptNative.frameContext(h,frame,revision);
            RtxptNative.nativeLightingClock(h,frame*16_666_667L,16_666_667L);
            if(RtxptNative.frame(h)!=1)throw new AssertionError("Geometry frame did not complete: "+frame);
            long[] lease=RtxptNative.nativeLightingFrame(h);
            if(lease.length<22||lease[3]!=frame||lease[4]!=revision||lease[8]!=7)
                throw new AssertionError("Stale geometry publication: "+Arrays.toString(lease));
            try{
                capture(h,out,ref,frame,0);capture(h,out,ref,frame,1);
                byte[] current=Files.readAllBytes(capture(h,out,ref,frame,2));
                if(previous!=null){
                    int left=changedHalf(previous,current,0,W/2),right=changedHalf(previous,current,W/2,W);
                    if(frame==22&&(left==0||right==0))throw new AssertionError("Shared position edit missed one instance");
                    if(frame==23&&(left==0||right!=0))throw new AssertionError("Pose edit affected wrong receivers");
                    if(frame>=26&&(left!=0||right!=0))throw new AssertionError("GI/reset altered receiver geometry");
                }
                previous=current;
            }finally{RtxptNative.nativeLightingRelease(h,(int)lease[1],lease[2],lease[3],false);}
        }
    }
    // A native process writes stderr independently of Java System.err. Validate
    // the captured log in a separate invocation, e.g. --trace <stderr> true.
    private static void checkTrace(Path log,boolean enabled)throws Exception{
        Map<Integer,Map<String,String>> frames=new HashMap<>();
        for(String line:Files.readAllLines(log)){
            int at=line.indexOf("RTR_DIRECT_RECORD ");if(at<0)continue;
            var fields=new HashMap<String,String>();
            for(String part:line.substring(at+"RTR_DIRECT_RECORD ".length()).split(" ")){
                int eq=part.indexOf('=');if(eq>0)fields.put(part.substring(0,eq),part.substring(eq+1));
            }
            if((W+"x"+H).equals(fields.get("grid")))frames.put(Integer.parseInt(fields.get("frame")),fields);
        }
        for(int frame:new int[]{2,3,7,8,22,23,24,25,26,27,29,39}){
            var fields=frames.get(frame);
            if(fields==null)throw new AssertionError("Missing native route at frame "+frame);
            int groups=Integer.parseInt(fields.get("groups")),total=Integer.parseInt(fields.get("total"));
            int count=Integer.parseInt(fields.get("dispatches"));
            if(total!=((W+7)/8)*((H+7)/8)||!"1".equals(fields.get("groups_known")))
                throw new AssertionError("Missing dispatch accounting: "+fields);
            // The first sequence requests reconstruction coverage (p[71]=2).
            // A full-grid current-only pass is mandatory even with no dirty
            // rectangles. Its shader excludes the already updated regions.
            boolean refresh=enabled&&(frame==2||frame==3||frame==7);
            boolean partial=enabled&&(frame==3||frame==22||frame==23);
            String route=fields.get("route");
            if(refresh||partial){
                String prefix="1".equals(fields.get("surface"))?"surface":"ray";
                String rectangles=fields.get("rects");
                int area=0,regions=0;
                if(!"-".equals(rectangles))for(String rect:rectangles.split(";")){
                    int[] r=Arrays.stream(rect.split(",")).mapToInt(Integer::parseInt).toArray();
                    if(r.length!=4||r[0]<0||r[1]<0||r[0]>=r[2]||r[1]>=r[3]||r[2]>(W+7)/8||r[3]>(H+7)/8)
                        throw new AssertionError("Invalid work rectangle: "+fields);
                    area+=(r[2]-r[0])*(r[3]-r[1]);regions++;
                }
                if(!(prefix+"-regions"+(refresh?"+current":"")).equals(route)
                        ||(partial?(area<1||area>=total):area!=0)||groups!=area+(refresh?total:0)
                        ||count!=regions+(refresh?1:0)||!(refresh?"1":"7").equals(fields.get("writes"))
                        ||!fields.get("surface").equals(fields.get("bound")))
                    throw new AssertionError("Incorrect regional work: "+fields);
            }else if(enabled&&frame==29){
                // geometry() resets coverage and GI. Both derivative keys can
                // retain private planes, but a fresh lease is still mandatory.
                boolean disabled="1".equals(System.getenv("RTR_RTXPT_DISABLE_SIGNAL_REUSE"));
                if(groups!=0||count!=0||!"0".equals(fields.get("writes"))||!"unchanged".equals(fields.get("reason"))
                        ||!(disabled?"retained-regional":"retained-signals").equals(route))
                    throw new AssertionError("Incorrect independent signal retention: "+fields);
            }else if(groups!=total||count!=1||!route.endsWith("-full"))
                throw new AssertionError("Incorrect full dispatch at frame "+frame+": "+fields);
        }
        System.out.println("REGIONAL_TRACE_PASS regional="+enabled);
    }
    public static void main(String[] args)throws Exception{
        if(args.length==3&&args[0].equals("--trace")){checkTrace(Path.of(args[1]),Boolean.parseBoolean(args[2]));return;}
        var out=Files.createDirectories(Path.of(args[0]));
        boolean surface=Boolean.parseBoolean(args[1]);
        var runtime=Path.of(System.getProperty("top.ceroxe.rt.rtxpt.runtime"));RtxptNative.load(runtime);
        String cache=Files.createDirectories(out.toAbsolutePath().resolveSibling("pso-cache")).toString();
        long h=RtxptNative.createSession(runtime.toString(),cache,null,W,H,true,false,new String[]{"--nonInteractive=true","--stopAnimations=true",
            "--overrideToRealtimeMode=true","--realtimeAA=0","--standaloneDenoiser=0","--useReSTIRDI=0","--useReSTIRGI=0","--overrideRadianceCacheMode=0"});
        try{
            float[] p=RtxptProductionProof.parameters(W,H);p[47]=.35f;p[71]=2;
            RtxptNative.nativeLighting(h,p);RtxptNative.resourcesMemory(h,1,RtxptProductionProof.packet(true,false));
            RtxptProductionProof.attributes(h,1);
            RtxptNative.sparseLighting(h,new long[]{41},source(-.65f,.36f),NONE,true);
            byte[] previous=null;
            for(int i=1;i<=20;i++){
                switch(i){
                    case 3->edit(h,41,.65f,.36f);
                    case 4->edit(h,42,-.58f,.32f);
                    case 5->RtxptNative.sparseLighting(h,NONE,new float[0],new long[]{41},false);
                    case 6->edit(h,42,50,.32f);
                    case 7->edit(h,42,60,.32f);
                    case 8->edit(h,42,0,12);
                    case 9->edit(h,42,.1f,.38f);
                    case 10->{p[37]=.03125f;RtxptNative.nativeLighting(h,p);}
                    case 11->{p[37]=0;RtxptNative.nativeLighting(h,p);}
                    case 12,13,14,15,16,17->RtxptNative.resetHistory(h);
                    case 18->RtxptNative.sparseLighting(h,NONE,new float[0],new long[]{42},false);
                    // This unoccluded receiver has unit sun visibility, so a
                    // sun-weight edit alone cannot change the correction term.
                    case 19->{p[47]=.85f;p[60]=.25f;RtxptNative.nativeLighting(h,p);}
                }
                if(surface)RtxptNative.uploadVisibleSurface(h,i,1,W,H,hints(i>=12&&i<=17?i-12:0));
                RtxptProductionProof.render(h,1,W,H,1);
                for(int signal:new int[]{0,2}){
                    var path=capture(h,out,args.length>2?args[2]:null,i,signal);
                    if(signal==0){
                        byte[] image=Files.readAllBytes(path);
                        boolean changed=!Arrays.equals(previous,image);
                        boolean expected=i!=2&&i!=7&&(i<12||i>17)&&i!=20;
                        if(changed!=expected)throw new AssertionError("Unexpected direct change at frame "+i+": "+changed);
                        previous=image;
                    }
                }
            }
            geometry(h,out,args.length>2?args[2]:null);
            System.out.println("REGIONAL_GPU_PASS frames=38 grid=161x113 captures=94 surface="+surface+" reference="+(args.length>2));
        }finally{RtxptNative.close(h);}
    }
}
