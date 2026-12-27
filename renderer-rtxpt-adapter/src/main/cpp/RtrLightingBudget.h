#pragma once
#include <algorithm>
#include <cstdint>
#include "RtrLightingBudgetPolicy.h"

// A work quota, not a performance measurement. Direct sites include a primary
// query and a full shade (with material/light/correlated-coverage work), so they
// are charged more than one unit. Coverage needed to establish the base answer
// is not capped by this optional allowance.
namespace rtr::lightingBudget {
inline constexpr uint32_t PriorityBins=16;
inline constexpr uint32_t DirectSiteCost=RTR_OPTIONAL_DIRECT_SITE_COST;
inline constexpr uint32_t ControlWords=4;
inline constexpr uint32_t MaxJobs=16384;
inline constexpr uint32_t MaxExtent=16384;

struct DirectPlan {uint32_t capacity=0,optionalJobs=0,sitesPerJob=0,sunExtraProbes=0;};
inline DirectPlan PlanDirect(uint32_t width,uint32_t height,uint32_t viewportWidth,uint32_t viewportHeight){
    if(!width||!height||viewportWidth<width||viewportHeight<height
        ||viewportWidth>MaxExtent||viewportHeight>MaxExtent
        ||viewportWidth>4u*width||viewportHeight>4u*height)return {};
    const uint32_t stride=((viewportWidth+width-1)/width)*((viewportHeight+height-1)/height);
    const uint32_t cells=width*height, atlas=cells-(cells+3)/4;
    const uint32_t display=viewportWidth*viewportHeight;
    if(display<=cells||atlas<stride)return {};
    // The growing fraction is the area represented by sharing rather than by
    // a separate base ray. Optional direct work never exceeds 1/5 of the base
    // lattice in these planning units; it cannot grow with output resolution
    // at fixed lattice dimensions. Reserve the single-edge narrowing share
    // before the indirect job allocator; the two pools cannot double-spend.
    const uint32_t units=uint32_t((uint64_t(cells)*(display-cells))/(uint64_t(RTR_OPTIONAL_LIGHTING_DIVISOR)*display));
    const uint32_t sunUnits=units/RTR_OPTIONAL_SUN_SHARE_DIVISOR;
    const uint32_t sunSlots=(sunUnits/RTR_OPTIONAL_SUN_EXTRA_PER_LINK)*RTR_OPTIONAL_SUN_EXTRA_PER_LINK;
    // A display job re-traces and shades an entire footprint. Neither a
    // silhouette nor an interior profile is a second, uncharged job pool.
    // Keep one realizable coverage job on tiny grids, never a partial job.
    const uint32_t jobs=std::min({atlas/stride,MaxJobs,(units-sunUnits)/(DirectSiteCost*stride)});
    return {std::max(1u,jobs),jobs,stride,sunSlots};
}
}
