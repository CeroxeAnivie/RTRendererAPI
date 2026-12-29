#include "../../main/cpp/RtrLightingBudget.h"

#include <cstdlib>
#include <iostream>

using namespace rtr::lightingBudget;

static void Require(bool pass,const char* reason){
    if(!pass){std::cerr<<reason<<'\n';std::exit(EXIT_FAILURE);}
}

int main(){
    Require(EmissionBudget(2560,1494,2560,1494,65536,16)==65536,"Aligned grid changed emission");
    Require(EmissionBudget(0,1,8,1,65536,16)==65536,"Unknown grid depleted emission");
    Require(EmissionBudget(854,498,2560,1494,65536,16)==21854,"Use real odd display extent");
    Require(EmissionBudget(640,374,2560,1494,65536,16)>16384,"Do not assume integer quality levels");
    for(unsigned i=640;i<=2560;i++)Require(EmissionBudget(i,747,2560,1494,65536,16)<=EmissionBudget(i+1,747,2560,1494,65536,16),"Nonmonotonic lattice density");
    Require(PlanDirect(0,30,100,100).capacity==0,"Zero grid axis must never dispatch");
    Require(PlanDirect(32,30,31,100).capacity==0,"RT grid cannot exceed the viewport");
    Require(PlanDirect(2560,1494,2560,1494).capacity==0,"One-to-one needs no refinement atlas jobs");
    Require(PlanDirect(4,8,20,8).capacity==0,"Per-axis overscale must not pass just because total sites fit");
    Require(PlanDirect(8,4,8,20).capacity==0,"Vertical overscale must reject independently");
    Require(PlanDirect(4,4,16,16).capacity==0,"Do not admit a partial job in the payload area");
    const auto tiny=PlanDirect(6,4,24,16);
    Require(tiny.capacity==1&&tiny.optionalJobs==0&&tiny.sitesPerJob==16&&tiny.sunExtraProbes==0,
            "A tiny atlas can repair necessary coverage without granting optional work");

    for(const uint32_t divisor:{2u,3u,4u}){
        constexpr uint32_t w=2560,h=1494;
        const uint32_t x=(w+divisor-1)/divisor,y=(h+divisor-1)/divisor;
        const auto plan=PlanDirect(x,y,w,h);
        const uint32_t cells=x*y;
        Require(plan.sitesPerJob==divisor*divisor,"Odd display edge uses one padded rectangular stride");
        Require(plan.optionalJobs>0&&plan.optionalJobs<=plan.capacity,"Never allocate outside the hard atlas cap");
        Require(plan.capacity<=MaxJobs,"Dispatch must respect the hard job cap");
        Require(uint64_t(plan.capacity)*plan.sitesPerJob+(cells+3)/4<=cells,"Header and payload must not overlap");
        const uint64_t display=uint64_t(w)*h;
        const uint64_t units=uint64_t(cells)*(display-cells)/(RTR_OPTIONAL_LIGHTING_DIVISOR*display);
        const uint64_t direct=uint64_t(plan.optionalJobs)*plan.sitesPerJob*DirectSiteCost;
        Require(plan.capacity==plan.optionalJobs,"High-priority repairs cannot bypass the direct site budget");
        Require(direct+plan.sunExtraProbes<=units,"Direct and sun extras must not double-spend optional work");
        Require(plan.sunExtraProbes<=units/RTR_OPTIONAL_SUN_SHARE_DIVISOR
                &&plan.sunExtraProbes%RTR_OPTIONAL_SUN_EXTRA_PER_LINK==0,"Reserve only complete optional narrowing links");
    }

    // Odd / anisotropic output sizes: even if every cell reports a gap,
    // charge the full padded rectangle before issuing any jobs.
    for(uint32_t w=17;w<=2560;w+=37)for(uint32_t h=11;h<=1494;h+=29){
        const uint32_t x=(w+2)/3,y=(h+1)/2;
        const auto plan=PlanDirect(x,y,w,h);
        const uint64_t cells=x*y,display=w*h;
        const uint64_t units=cells*(display-cells)/(RTR_OPTIONAL_LIGHTING_DIVISOR*display);
        const uint64_t cost=uint64_t(plan.capacity)*plan.sitesPerJob*DirectSiteCost;
        Require(plan.sitesPerJob==6&&plan.capacity>=1,"Expected a complete non-square job");
        Require(cost+plan.sunExtraProbes<=units||(plan.capacity==1&&plan.optionalJobs==0),
                "Only the one-job tiny grid exception may exceed the quota");
    }

    const auto maximum=PlanDirect(4096,4096,16384,16384);
    Require(maximum.capacity==MaxJobs&&maximum.optionalJobs==MaxJobs&&maximum.sitesPerJob==16,
            "Largest legal viewport cannot overflow the planner or atlas arithmetic");
    Require(PlanDirect(4097,4096,16385,16384).capacity==0,"Reject a viewport larger than the packet can carry");
    return EXIT_SUCCESS;
}
