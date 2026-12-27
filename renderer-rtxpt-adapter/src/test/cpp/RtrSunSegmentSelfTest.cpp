#include "../../main/cpp/RtrSunSegment.hlsli"
#include <cstdio>

int main(){
    // The old early-out discarded every isolated lit-lit link, before testing any ray.
    if(!RtrProbeSunLink(true,false,false))return 1;
    if(RtrProbeSunLink(false,false,false)||!RtrProbeSunLink(false,false,true)
        ||!RtrProbeSunLink(false,true,false)||!RtrProbeSunLink(true,true,false))return 2;
    for(unsigned mask=0;mask<512;++mask){
        bool gap=false;
        for(unsigned k=1;k<8;++k)if(!(mask&(1u<<k)))gap=true;
        bool expected=(mask&1)&&(mask&256)&&gap;
        if(RtrInteriorShadow(1.5f,float(mask))!=expected)return 3;
        if(RtrInteriorShadow(-1.5f,float(mask))||RtrInteriorShadow(1.f,float(mask)))return 4;
    }
    if(RtrInteriorShadow(1.5f,-271.f)||RtrInteriorShadow(1.5f,271.5f)||RtrInteriorShadow(1.5f,769.f))return 5;
    const float states[]={-2048,-2,-1.5f,-1,0,1,1.5f,2,8192};
    for(int i=0;i<9;++i)for(int j=0;j<9;++j){
        bool opposite=((i==2||i==3)&&(j==5||j==6))||((j==2||j==3)&&(i==5||i==6));
        if(RtrShadowTransition(states[i],states[j])!=opposite)return 6;
    }
    std::puts("SUN_SEGMENT PASS: 512 masks, 81 endpoint pairs, isolated links, crossing, adjacent and invalid packets");
}
