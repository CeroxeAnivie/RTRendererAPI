package top.ceroxe.rt.renderer.rtxpt;

import java.util.Arrays;
import top.ceroxe.rt.renderer.api.MeshAsset;
import top.ceroxe.rt.renderer.api.NativeLightingPublication;
import top.ceroxe.rt.renderer.api.PrimitiveInstance;

/** Owner-thread scratch. JNI copies the occupied prefix before this storage is reused. */
final class RtxptLightingAttributeRows {
    private static final int STRIDE=24;
    private static final int MAX_RETAINED_ROWS=4096;
    private String[] retainedNames=new String[0],names=retainedNames;
    private float[] retainedValues=new float[0],values=retainedValues;
    private int size;

    private void grow(){
        int capacity=Math.max(16,Math.addExact(size,size));
        names=Arrays.copyOf(names,capacity);
        values=Arrays.copyOf(values,Math.multiplyExact(capacity,STRIDE));
        if(capacity<=MAX_RETAINED_ROWS){
            retainedNames=names;
            retainedValues=values;
        }
    }

    void add(String name,NativeLightingPublication.Instance overrides,int packedLight,float visibility,
            MeshAsset mesh,boolean explicitBaseline,int mask,boolean shadow,PrimitiveInstance history){
        if(size==names.length)grow();
        int offset=size*STRIDE;
        names[size++]=name;
        Arrays.fill(values,offset,offset+STRIDE,0);
        if(overrides==null){
            RtxptLightingRoles.packDefaults(values,offset,packedLight,visibility,mesh,explicitBaseline,mask,shadow);
        }else RtxptLightingRoles.pack(values,offset,overrides,mask,shadow);
        if(history!=null)RtxptLightingRoles.packHistory(values,offset,history);
        values[offset+20]=visibility;
    }

    void publish(long handle,long generation,float[] lookup,byte[] application){
        RtxptNative.nativeLightingAttributeRows(handle,generation,names,values,size,STRIDE,lookup,application);
    }

    void clear(){
        Arrays.fill(retainedNames,0,Math.min(size,retainedNames.length),null);
        names=retainedNames;
        values=retainedValues;
        size=0;
    }
}
