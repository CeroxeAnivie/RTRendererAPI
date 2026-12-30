#include "RtrWorldParameters.hlsli"

// These lobes replace a share of diffuse light. The traced specular signal
// stays separate, and neither finish nor emission participates in visibility.
float3 RtrFrozen(uint layer,float3 n,float3 eye,float sky){
    float cosine=dot(n,world.daylight.xyz),sun=saturate(cosine);
    if(layer<=252){
        float wrap=saturate((cosine+.55)/1.55)-sun;
        return 1+sky*(wrap*(layer==252?.35:.24)*float3(.69,.87,1)-max(0,n.y)*float3(.12,.15,.17)-(1-sun)*float3(.035,.022,.008));
    }
    float grazing=pow(1-saturate(dot(n,eye)),3);
    float3 loss=layer==254?float3(.20,.18,.046):float3(.22,.21,.101);
    float3 body=1-(1-.30*grazing)*(.83-.69*sky*sun)*loss;body.b*=1-.11*sky;
    float3 side=(1-abs(n.y))*lerp(float3(.20,.17,.035),float3(.30,.265,.075),sky);
    return body+side-sky*max(0,n.y)*float3(.09,.11,.13)+sky*grazing*max(0,reflect(-eye,n).y)*float3(.065,.083,.094);
}
float3 RtrConductor(uint layer,float3 n,float3 eye,float day){
    float metal=layer==247?.94:layer==248?.88:layer==249?.58:.12,patina=1-metal;
    float3 reflected=reflect(-eye,n);
    float upper=smoothstep(-.19-patina*.40,.22+patina*.46,reflected.y);
    float lobe=pow(saturate(dot(reflected,world.daylight.xyz)),8);
    float glint=lerp(lobe*lobe*lobe*lobe,lobe,patina);
    float horizon=1-smoothstep(.04,.57+patina*.23,abs(reflected.y));
    float3 zenith=lerp(float3(.58,.59,.61),world.zenith.xyz,.31);
    float3 sky=lerp(float3(.62,.59,.55),.94*zenith,upper)+horizon*float3(.29,.28,.26);
    return lerp(1.,lerp(.39,sky,day)+float3(.98,.91,.79)*glint*day*saturate(dot(n,world.daylight.xyz)),metal);
}
float RtrSubstrate(uint layer,float3 n,float3 eye,float sky,float relief,float cavity,out float coat){
    float cosine=dot(n,world.daylight.xyz),sun=saturate(cosine),side=1-abs(n.y),edge=1-saturate(dot(eye,n));
    float tooth=layer==231||layer==233?.30:layer==234?.16:layer==235?.24:.09;
    float body=1+tooth*cavity+(.64*relief+(layer==241?0:.095)*side)*sky;coat=0;
    if(layer==234)body+=sky*(.11*edge*edge-.025)*(1-.45*sun);
    else if(layer==233||layer==231)body-=sky*(1-sun)*(layer==233?.057:.037);
    else if(layer==240)body+=sky*.15*max(-cosine,0);
    else{
        float finish=layer==237?.82:layer==241||layer==243?.72:layer==242?.58:layer==238?.48:layer==232?.34:layer==235?.17:layer==236?.1:layer==239?.07:.045;
        float3 dir=reflect(-eye,n);float c=pow(saturate(dot(dir,world.daylight.xyz)),8);
        coat=sky*finish*(lerp(c,c*c*c*c,finish)*sun*.46+(.015+.16*edge*edge*edge*edge)*smoothstep(-.22,.35,dir.y));
        if(layer==241){coat+=sky*.095*side;body*=1-sky*.13*max(n.y,0);}
        body*=1-finish*(.026+.025*edge*edge);
    }
    return body;
}
void RtrSurfaceDetail(inout RtrReceiver r,int tex,float3 a,float3 b,float2 da,float2 db,float3 eye){
    if(world.zenith.w==0&&world.minerals.x==0)return;
    float det=da.x*db.y-da.y*db.x;if(abs(det)<1e-14)return;
    float3 n=r.geometricNormal,tx=(a*db.y-b*da.y)/det,ty=(b*da.x-a*db.x)/det;
    uint w,h;t_Textures[NonUniformResourceIndex(tex)].GetDimensions(w,h);
    float2 size=float2(w,h);
    float footprint=RtrSurfaceFootprint(tx,ty,n,-eye,r.distance,size);
    tx=RtrNormalize(tx);ty=RtrNormalize(ty);
    float4 m=RtrSampleTexture(tex,r.uv,7u);
    uint layer=uint(round(m.b*255));
    if(layer==64){r.phosphor=m.a*world.zenith.w;r.mineral=world.minerals.y*(1-.72*r.phosphor);return;}
    if(layer==0||layer==255)return;
    float vein=(1-smoothstep(.70,1.55,footprint))*world.minerals.x;
    float2 eyeSlope=float2(dot(eye,tx),dot(eye,ty))/max(.25,dot(n,eye));
    float flatSun=saturate(dot(n,world.daylight.xyz)),day=world.daylight.w*r.skyLevel;
    if(layer>=230){
        if(layer==243)r.mineral=vein;
        if(world.zenith.w==0)return;
        float resolved=1-smoothstep(.4,1.3,footprint);
        bool carved=layer==231||layer==235||layer==243;
        uint height=uint(round(m.a*255));
        if(carved&&height>=16&&r.distance<14&&resolved>0){
            float2 drift=-eyeSlope*resolved*(.45-.026*(height&15))*(1-smoothstep(10.,14.,r.distance));
            r.uv+=drift*min(1.,float(height>>4)/max(.001,length(drift)))/size;
            m=RtrSampleTexture(tex,r.uv,7u);layer=uint(round(m.b*255));height=uint(round(m.a*255));
            r.mineral=layer==243?vein:0;
        }
        float2 slope=(m.rg*255-128)/127;
        n=RtrNormalize(n+resolved*(tx*slope.x-ty*slope.y));
        float cavity=(carved?(float(height&15)-8)/8:(m.a*255-128)/127)*resolved;
        if(layer<247)r.finish=RtrSubstrate(layer,n,eye,day*r.skyLevel,saturate(dot(n,world.daylight.xyz))-flatSun,cavity,r.coat);
        else if(layer<=250)r.finish=RtrConductor(layer,n,eye,day)*(1+.18*cavity);
        else r.finish=RtrFrozen(layer,n,eye,day*r.skyLevel);
        return;
    }
    float detail=(1-smoothstep(.75,1.75,footprint))*(1-smoothstep(14.,30.,r.distance))*world.zenith.w;
    if(layer<128&&(layer&64)!=0)r.mineral=vein;
    if(detail<=0)return;
    float margin=float(layer&63)-1;float2 flutter=0;
    if(layer<128&&margin>0&&m.a<.996&&r.distance<14.){
        float2 offset=eyeSlope*(2.25*detail);
        float2 stride=-offset*min(1.,margin/max(.001,length(offset)))/(5*size);float prev=1-m.a;
        [loop]for(uint i=1;i<=5;i++){
            float2 p=r.uv+i*stride;float diff=1-RtrSampleTexture(tex,p,7u).a-i*.2;
            if(diff<=0){r.uv=p-stride*(1-prev/max(.00001,prev-diff));break;}
            prev=diff;
        }
        m=RtrSampleTexture(tex,r.uv,7u);uint tag=uint(round(m.b*255));r.mineral=tag<128&&(tag&64)!=0?vein:0;
    }else if(layer>=128){
        float2 p=fmod(r.position.xz,512.);
        float2 wave=sin(float2(dot(p,float2(.19634954,.09817477)),dot(p,float2(-.29452431,.39269908)))+world.weather.xy);
        flutter=float2(.18*wave.x+.07*wave.y,.065*wave.x-.09*wave.y);
    }
    float2 xy=(m.rg*255-128)/127;
    float3 perturbed=RtrNormalize(n*sqrt(max(.015,1-dot(xy,xy)))+tx*(xy.x+flutter.x)-ty*(xy.y+flutter.y));
    r.finish+=day*detail*.38*(saturate(dot(perturbed,world.daylight.xyz))-flatSun);
    if(layer>=128)r.finish+=day*detail*.17*max(0,-dot(n,world.daylight.xyz))*max(0,dot(-eye,world.daylight.xyz));
}
