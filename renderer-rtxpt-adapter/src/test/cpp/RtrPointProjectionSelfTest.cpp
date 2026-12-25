#include "../../main/cpp/RtrPointProjectionMath.hlsli"
#include "../../main/cpp/RtrPointReceiverCoverage.hlsli"
#include "../../main/cpp/RtrPointJoinMath.hlsli"
#include <cmath>
#include <stdexcept>

int main(){
    auto require=[](bool ok){if(!ok)throw std::runtime_error("Point contour geometry contract failed");};
    require(RtrPointJoinEnd(0,-1,1,3)==0&&RtrPointJoinEnd(-1,0,1,3)==1);
    const float overlap=2.f/2048;
    require(RtrPointJoinEnd(overlap,-1,1,1)==0&&RtrPointJoinEnd(-1,overlap,1,2)==1);
    require(RtrPointJoinEnd(-overlap,-1,1,3)<0&&RtrPointJoinEnd(-0x1p-24f,-1,1,3)<0); // Real gap.
    require(RtrPointJoinEnd(overlap,-1,1,2)<0&&RtrPointJoinEnd(-1,0,1,1)<0); // Clipped near endpoint.
    require(RtrPointJoinEnd(.4f,.5f,1,3)<0&&RtrPointJoinEnd(0,0,1,3)<0&&RtrPointJoinEnd(0,-1,0,3)<0);
    require(RtrPointOnJoinLine(0,-1,0,0,2,0)&&RtrPointOnJoinLine(1,2,-3,-3,-6,9));
    require(!RtrPointOnJoinLine(0,-1,0,.00001f,1,0)); // Parallel but displaced, or skewed.
    require(RtrPointLitWitnessT(0,0)<0&&RtrPointLitWitnessT(-.1f,1)<0&&RtrPointLitWitnessT(1,1)<0);
    require(RtrPointLitWitnessT(.2f,1)>.2f&&RtrPointLitWitnessT(.2f,1)<=.325f);
    require(RtrPointLitWitnessT(.95f,1)>.95f&&RtrPointLitWitnessT(.95f,1)<1);
    const float belowOne=std::nextafter(1.f,0.f);
    const unsigned int corners=0xffcc0088u&0xff115599u&0xff7788aau;
    require(RtrPointOpaqueReceiver(true,1,false,false,corners,1)); // Mixed instance, proven triangle.
    require(RtrPointOpaqueReceiver(true,1,false,true,corners,belowOne)); // Published opaque atlas.
    require(!RtrPointOpaqueReceiver(true,1,false,false,corners,belowOne)); // No promise: keep texture alpha.
    for(bool promised:{false,true}){
        require(!RtrPointOpaqueReceiver(true,1,false,promised,corners&0xfeffffffu,1));
        require(!RtrPointOpaqueReceiver(true,belowOne,false,promised,corners,1));
        require(!RtrPointOpaqueReceiver(true,1,true,promised,corners,1));
        require(!RtrPointOpaqueReceiver(false,1,false,promised,corners,1)); // Mask, blend, transmission, fade or motion.
    }
    // Ground y=211, emitter y=214.5. Two vertices on the same vertical edge
    // have different projection scales: it must not be a parallel extrusion.
    for(float bias:{0.f,.003f})for(float h:{.5f,1.f,2.f}){
        float scale=1/RtrPointProjectionW(h-bias,3.5f-bias);
        float x=148.5f+(150.f-148.5f)*scale,z=25.5f+(27.f-25.5f)*scale;
        float u=(h-bias)/(3.5f-bias); // receiver back toward light intersects the given vertex
        require(std::abs(x+(148.5f-x)*u-150.f)<2e-5f&&std::abs(z+(25.5f-z)*u-27.f)<2e-5f);
    }
    require(RtrPointClipStart(-.2f,-.1f,3.5f)<0&&RtrPointClipStart(6,5,3.5f)<0);
    require(RtrPointClipStart(2,0,3.5f)==0&&RtrPointClipStart(0,0,3.5f)==0);
    for(float below:{-.003f,-.5f})for(float above:{.05f,1.997f,4.f,8.f}){
        float upper=3.497f*(1-1e-6f),from=RtrPointClipStart(below,above,upper),back=RtrPointClipStart(above,below,upper);
        require(from>=0&&back>=0&&from+back<1);
        require(std::abs(below+(above-below)*from)<1e-6f);
        require(std::abs(above+(below-above)*back-(above<upper?above:upper))<1e-6f);
    }
    require(RtrPointAnchorFits(1,5,1.4f)&&!RtrPointAnchorFits(.6f,5,1.4f)&&!RtrPointAnchorFits(4.4f,5,1.4f));
    for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x)for(int s=0;s<4;++s){
        int p=-RtrPointPairTag(x,y,s)-8;
        require(p%3-1==x&&p/3%3-1==y&&p/9==s);
    }
}
