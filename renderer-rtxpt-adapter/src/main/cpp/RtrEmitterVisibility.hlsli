// Integrate on the apparent emitter, not in a fixed neighbourhood of screen pixels.
// Every sample starts at the same receiver; blockers in different planes, holes,
// and neighbouring emitters cannot be mistaken for this source's silhouette.
float3 RtrEmitterTap(RayDesc base,RtrSource source,uint mode,float3 offset){
    float3 delta=source.position.xyz-base.Origin;
    float3 v=delta+offset;
    float distance=length(v);if(distance<=base.TMin)return 1;
    base.Direction=v/distance;
    float end;
    if(mode==1){
        float3 inv=rcp(max(abs(base.Direction),1e-20));
        float3 entry=(delta*sign(base.Direction)-source.extent.xyz)*inv;
        end=max(entry.x,max(entry.y,entry.z));
    }else{
        float guard=(uint(source.identity.w)&16)?source.cone.x:source.extent.x;
        float axial=dot(delta,base.Direction);
        float3 lateral=delta-axial*base.Direction;
        end=axial-sqrt(max(0.,guard*guard-dot(lateral,lateral)))-.004;
    }
    if(end<=base.TMin)return 1;
    base.TMax=asfloat(asuint(end)-min(asuint(end)-asuint(base.TMin),8u));
#ifdef RTR_SHADOW_RECTANGLE
    if(RtrWallBlocks(base))return 0;
#endif
    uint partial;return RtrShadowRaySample(base,distance,false,partial,true);
}

bool RtrBinaryVisibility(float3 v){return all(v==0)||all(v==1);}
// Fraction of a segment on the side containing a. Only binary edges are
// bisected: coloured transmission remains a three-channel integral.
float RtrEmitterCrossing(RayDesc ray,RtrSource source,uint mode,float3 a,float3 b,float side){
    float lo=0,hi=1;
    [loop]for(uint k=0;k<5;k++){
        float t=(lo+hi)*.5;float3 v=RtrEmitterTap(ray,source,mode,lerp(a,b,t));
        if((dot(v,1./3.)>=.5)==(side>.5))lo=t;else hi=t;
    }
    return (lo+hi)*.5;
}

float3 RtrEmitterVisibility(RayDesc ray,RtrSource source,uint mode,float3 center){
    float3 d=ray.Direction,e=source.extent.xyz*select(d>=0,1.,-1.);
    // These six corners are the outline of a box viewed along d. Edge-on
    // faces naturally get zero weight, including exactly axial views.
    const float3 corners[6]={float3(1,-1,-1),float3(1,1,-1),float3(-1,1,-1),
        float3(-1,1,1),float3(-1,-1,1),float3(1,-1,1)};
    float aperture=((uint(source.identity.w)&16)&&source.cone.y<=-2)?-2-source.cone.y:source.extent.x;
    if(mode==2&&aperture<=0)return center;
    float3 u=normalize(cross(abs(d.y)<.9?float3(0,1,0):float3(1,0,0),d)),v=cross(d,u);
#if RTR_APERTURE_BUILD
    // One workgroup owns one receiver. Six lanes trace the outline; twelve
    // then locate independent crossings, without changing the quadrature.
    uint first=WaveReadLaneFirst(WaveGetLaneIndex()),lane=WaveGetLaneIndex()-first;
    if(WaveActiveCountBits(true)==32){
        uint i=lane%6,j=(i+1)%6;float sn,cs;sincos(i*1.0471975512,sn,cs);
        float3 p=.999*(mode==1?e*corners[i]:aperture*(u*cs+v*sn));
        float3 hit=center;if(lane<6)hit=RtrEmitterTap(ray,source,mode,p);
        if(!WaveActiveAnyTrue(any(hit!=center)))return center;
        float3 a=WaveReadLaneAt(hit,first+i),b=WaveReadLaneAt(hit,first+j),q=WaveReadLaneAt(p,first+j);
        bool spoke=lane<6,needs=spoke ? RtrBinaryVisibility(center)&&RtrBinaryVisibility(a)&&a.x!=center.x :
            lane<12&&RtrBinaryVisibility(center)&&RtrBinaryVisibility(a)&&RtrBinaryVisibility(b)&&a.x!=b.x;
        // At most nine of the twelve hexagon edges can cross at once. Pack
        // three probes per active edge and evaluate both children of each
        // binary decision concurrently. Select the child the scalar search
        // would have visited, including when multiple blockers overlap.
        uint4 crossings=WaveActiveBallot(needs);uint bits=crossings[first/32]>>(first%32),rank=WavePrefixCountBits(needs);
        uint nth=lane/3,remaining=bits;
        [loop]for(uint k=0;k<nth&&remaining;k++)remaining&=remaining-1;
        uint owner=remaining?firstbitlow(remaining):0;
        float3 start=WaveReadLaneAt(spoke?float3(0,0,0):p,first+owner),end=WaveReadLaneAt(spoke?p:q,first+owner);
        float side=WaveReadLaneAt(spoke?center.x:a.x,first+owner);bool worker=remaining!=0;
        float lo=0,width=1;
        // At three binary levels the inferred fraction of this *sector* is
        // within 1/16 of a monotone crossing. Small projected sectors don't
        // warrant another seven visibility probes. Retain five levels for
        // large screen-space emitters at contact.
        uint rounds=length(e)/max(length(source.position.xyz-ray.Origin),.001)>.12?2:1;
        [loop]for(uint round=0;round<rounds;++round){
            float t=lo+width*.25*(1+lane%3);bool same=false;
            if(worker)same=(dot(RtrEmitterTap(ray,source,mode,lerp(start,end,t)),1./3.)>=.5)==(side>.5);
            uint4 votes=WaveActiveBallot(same);uint answers=votes[first/32]>>(first%32);uint tri=(answers>>(nth*3))&7u;
            uint quarter=(tri&2)?((tri&4)?3:2):((tri&1)?1:0);width*=.25;lo+=width*quarter;
        }
        float cut=.5;if(worker&&lane%3==0){float t=lo+width*.5;
            bool same=(dot(RtrEmitterTap(ray,source,mode,lerp(start,end,t)),1./3.)>=.5)==(side>.5);
            cut=lo+width*(same?.75:.25);}
        float boundary=WaveReadLaneAt(cut,first+min(rank*3,30u));cut=needs?boundary:.5;
        float si=WaveReadLaneAt(cut,first+i),sj=WaveReadLaneAt(cut,first+j),across=WaveReadLaneAt(cut,first+6+i);
        float area=abs(dot(d,cross(p,q)));if(lane>=6||area<=1e-12)area=0;
        float3 coverage=(center+a+b)/3.;
        if(RtrBinaryVisibility(center)&&RtrBinaryVisibility(a)&&RtrBinaryVisibility(b))
            coverage=all(a==b)?lerp(a,center,si*sj):all(a!=center)?lerp(center,a,(1-si)*across):lerp(center,b,(1-sj)*(1-across));
        float total=WaveActiveSum(area);float3 sum=WaveActiveSum(area*coverage);return total>0?sum/total:center;
    }
#endif
#ifdef RTR_ADAPTIVE_VISIBILITY
    // Project the apparent outline, not the physical endpoint guard. Relative
    // triangle areas around the three opposite corner pairs sum to one.
    const float radius=.999*.70;
    float3 faces=abs(d*e.yzx*e.zxy);
    float totalArea=dot(faces,1.);
    if(mode==1&&totalArea<=1e-12)return center;
    float3 weight=mode==1?(totalArea+faces.xzy)/(8*totalArea):1./6.;
    float3 mean=0;uint changed=0;bool binary=RtrBinaryVisibility(center);
    float3 chord=0;float lo=0,hi=1;
    // Each lane runs the same traversal for outline and crossing samples.
    // A contiguous arc has one separating chord. Its central spoke locates
    // the edge; a disk segment then integrates the fractional lit area.
    [loop]for(uint j=0;j<10;j++){
        if(j==6){
            if(!binary)return (center+2*mean)/3.;
            if(!changed)return center;
            uint starts=changed&~(((changed<<1)|(changed>>5))&63u);
            uint count=countbits(changed);
            if(count>3||countbits(starts)!=1)return (center+2*mean)/3.;
            uint first=firstbitlow(starts),middle=(first+count/2)%6;
            float sn,cs;sincos(middle*1.0471975512,sn,cs);
            chord=mode==1?e*corners[middle]:aperture*(u*cs+v*sn);
            if(count==2){
                sincos(first*1.0471975512,sn,cs);
                chord=.5*(chord+(mode==1?e*corners[first]:aperture*(u*cs+v*sn)));
            }
        }
        float t=(lo+hi)*.5;
        float3 offset=chord*t;
        if(j<6){float sn,cs;sincos(j*1.0471975512,sn,cs);
            offset=mode==1?e*corners[j]:aperture*(u*cs+v*sn);}
        float3 value=RtrEmitterTap(ray,source,mode,radius*offset);
        if(j<6){
            mean+=value*weight[j%3];binary=binary&&RtrBinaryVisibility(value);
            if(any(value!=center))changed|=1u<<j;
        }else{
            if(!RtrBinaryVisibility(value))return (center+2*mean)/3.;
            if(value.x==center.x)lo=t;else hi=t;
        }
    }
    float x=.5*(lo+hi);
    float segment=(acos(x)-x*sqrt(saturate(1-x*x)))*.3183098862;
    return lerp(center,1-center,segment);
#else
    float3 pos[6],vis[6];float spoke[6];bool mixed=false;
    [loop]for(uint j=0;j<6;j++){
        float sn,cs;sincos(j*1.0471975512,sn,cs);
        pos[j]=.999*(mode==1?e*corners[j]:aperture*(u*cs+v*sn));
        vis[j]=RtrEmitterTap(ray,source,mode,pos[j]);mixed|=any(vis[j]!=center);
    }
    if(!mixed)return center;
    [loop]for(uint k=0;k<6;k++){
        spoke[k]=.5;
        if(RtrBinaryVisibility(center)&&RtrBinaryVisibility(vis[k])&&vis[k].x!=center.x)
            spoke[k]=RtrEmitterCrossing(ray,source,mode,0,pos[k],center.x);
    }
    float3 integrated=0;float integratedArea=0;
    [loop]for(uint i=0;i<6;i++){
        uint j=(i+1)%6;float area=abs(dot(d,cross(pos[i],pos[j])));
        if(area<=1e-12)continue;
        float3 a=vis[i],b=vis[j],coverage=(center+a+b)/3.;
        if(RtrBinaryVisibility(center)&&RtrBinaryVisibility(a)&&RtrBinaryVisibility(b)){
            if(all(a==b))coverage=lerp(a,center,spoke[i]*spoke[j]);
            else{
                float across=RtrEmitterCrossing(ray,source,mode,pos[i],pos[j],a.x);
                coverage=all(a!=center)?lerp(center,a,(1-spoke[i])*across):lerp(center,b,(1-spoke[j])*(1-across));
            }
        }
        integrated+=area*coverage;integratedArea+=area;
    }
    return integratedArea>0?integrated/integratedArea:center;
#endif
}
