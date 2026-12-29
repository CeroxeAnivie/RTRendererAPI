package top.ceroxe.rt.renderer.rtxpt;

/** Final display-size premultiplied RGBA16F color and R32F reversed device depth.
 *  The borrowed handles remain valid until the consumer retires the lease. */
public final class RtxptWorldFrameLease implements AutoCloseable {
    public record Frame(int slot,long generation,long sequence,long sceneRevision,long resourceGeneration,
                        long adapterLuid,int width,int height,long fenceHandle,long readyValue,long completionValue,
                        long colorBytes,long colorHandle,long depthBytes,long depthHandle) {}
    private final long handle;
    private final Frame frame;
    private boolean completionEnqueued,closed;

    private RtxptWorldFrameLease(long handle,Frame frame){this.handle=handle;this.frame=frame;}
    static RtxptWorldFrameLease fromNative(long handle,long[] p){
        if(p.length!=16||p[0]!=1||p[1]<0||p[1]>2||p[2]<=0||p[3]<=0||p[4]<0||p[5]<=0||
           p[7]<=0||p[8]<=0||p[7]>16384||p[8]>16384||p[9]==0||p[10]<=0||(p[10]&1)==0||p[11]!=p[10]+1||
           p[12]<=0||p[13]==0||p[14]<=0||p[15]==0)
            throw new IllegalStateException("Invalid final world packet");
        return new RtxptWorldFrameLease(handle,new Frame((int)p[1],p[2],p[3],p[4],p[5],p[6],(int)p[7],(int)p[8],
                p[9],p[10],p[11],p[12],p[13],p[14],p[15]));
    }
    public Frame frame(){return frame;}
    /** Call only after the real external completion signal has been enqueued and flushed. */
    public synchronized void completionSignalEnqueued(){
        if(closed||completionEnqueued)throw new IllegalStateException("World consumer completion already recorded");
        completionEnqueued=true;
    }
    /** Without a completion signal, close is only valid when the consumer did not queue any GPU access. */
    @Override public synchronized void close(){
        if(closed)return;
        RtxptNative.releaseWorldFrame(handle,frame.slot(),frame.generation(),frame.sequence(),completionEnqueued);
        closed=true;
    }
}
