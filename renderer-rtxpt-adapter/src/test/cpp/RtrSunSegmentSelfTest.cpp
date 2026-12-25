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
    std::puts("SUN_SEGMENT PASS: 512 masks, isolated links, crossing, adjacent and invalid packets");
}
