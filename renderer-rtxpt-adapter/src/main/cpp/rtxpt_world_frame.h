#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

// Exactly one display-frame snapshot; camera-relative geometry projects with
// column-major clipFromRelative, Y up and reversed device Z in [0,1].
struct RtrWorldFrame {
    uint32_t width=0,height=0,lightingWidth=0,lightingHeight=0;
    uint64_t sequence=0,revision=0,resourceGeneration=0;
    std::array<float,16> viewProjection{};
    std::array<float,3> origin{};
    std::array<float,4> fogColor{};
    struct Irradiance {
        static constexpr uint32_t Side=68;
        uint64_t version;
        std::array<float,4> origin;
        std::array<int32_t,Side*Side*Side> cells;
    };
    std::shared_ptr<const Irradiance> field;
    struct BounceBrick {uint64_t version;std::array<int32_t,4100> words;};
    using BounceWindow=std::array<std::shared_ptr<const BounceBrick>,75>;
    BounceWindow nearby{};
    // Five float4s followed, during rainfall, by 25 height tiles of 33 uint4s.
    using SurfaceFrame=std::array<uint32_t,20+25*132>;
    SurfaceFrame surface{};
    // Low 56 bits: published instance ID or feature slot. High bits: visible,
    // cull, cutout, blend, feature namespace, inset liquid surface.
    std::vector<uint64_t> drawIds;
};
