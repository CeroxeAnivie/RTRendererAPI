#pragma once

#include <array>
#include <cstdint>

namespace rtr {

// A material-only visit can skip an identical row. A native row publication
// must overwrite its destination even if the retained owner last used that slot.
template<class Attributes>
bool ReceiverGeometryRowNeedsUpload(bool nativeRowPublished,uint32_t index,uint32_t previousIndex,
    uint32_t corners,const Attributes* previous,const std::array<uint32_t,4>& policies,float opacity){
    return nativeRowPublished||!previous||index!=previousIndex||previous->triangles*3!=corners
        ||previous->texturePolicies!=policies||previous->maskedOpacity!=opacity;
}

} // namespace rtr
