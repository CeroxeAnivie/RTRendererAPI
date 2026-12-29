#pragma once

#include <array>
#include <cstdint>
#include <vector>

// Exactly one display-frame snapshot; camera-relative geometry projects with
// column-major clipFromRelative, Y up and reversed device Z in [0,1].
struct RtrWorldFrame {
    uint32_t width=0,height=0,lightingWidth=0,lightingHeight=0;
    uint64_t sequence=0,revision=0,resourceGeneration=0;
    std::array<float,16> viewProjection{};
    std::array<float,3> origin{};
    std::array<float,4> fogColor{};
    // Low 56 bits: published instance ID or feature slot. High bits: visible,
    // cull, cutout, blend, feature namespace.
    std::vector<uint64_t> drawIds;
};
