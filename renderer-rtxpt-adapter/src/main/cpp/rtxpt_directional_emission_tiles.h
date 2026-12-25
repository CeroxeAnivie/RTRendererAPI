#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace rtr::optical {

inline constexpr unsigned MaxDirectionalTiles=16;

struct DirectionalEmissionBounds {
    std::array<float,3> lower,upper; // beam-plane X/Y and longitudinal distance

    double Area()const{
        return (double(upper[0])-lower[0])*(double(upper[1])-lower[1]);
    }

    void Include(const DirectionalEmissionBounds& other){
        for(unsigned i=0;i<3;++i){
            lower[i]=std::min(lower[i],other.lower[i]);upper[i]=std::max(upper[i],other.upper[i]);
        }
    }
};

// Split only across an empty interval in beam space. Two media on the same
// light path therefore share a tile, launch once, and keep their depth order.
inline unsigned PartitionDirectionalEmission(std::span<DirectionalEmissionBounds> volumes,
        std::span<DirectionalEmissionBounds> tiles){
    if(volumes.empty()||tiles.empty())return 0;
    auto bounds=volumes.front();
    for(const auto& volume:volumes.subspan(1))bounds.Include(volume);
    unsigned splitAxis=0;
    size_t splitAt=0;
    double greatestGap=0;
    auto sortAxis=[&](unsigned axis){
        std::ranges::sort(volumes,[axis](const auto& a,const auto& b){return a.lower[axis]<b.lower[axis];});
    };
    if(tiles.size()>1&&volumes.size()>1)for(unsigned axis=0;axis<2;++axis){
        sortAxis(axis);
        float right=volumes.front().upper[axis];
        for(size_t i=1;i<volumes.size();++i){
            const double gap=(double(volumes[i].lower[axis])-right)/
                (double(bounds.upper[axis])-bounds.lower[axis]);
            if(gap>greatestGap){greatestGap=gap;splitAxis=axis;splitAt=i;}
            right=std::max(right,volumes[i].upper[axis]);
        }
    }
    if(splitAt==0){tiles.front()=bounds;return 1;}
    if(splitAxis==0)sortAxis(0);
    // Cap recursion and work even if repeatedly peeling off one outlier.
    const size_t leftCapacity=std::clamp(tiles.size()*splitAt/volumes.size(),size_t{1},tiles.size()-1);
    const unsigned left=PartitionDirectionalEmission(volumes.first(splitAt),tiles.first(leftCapacity));
    return left+PartitionDirectionalEmission(volumes.subspan(splitAt),tiles.subspan(left));
}

struct DirectionalEmissionGrid {
    float spacing=0;
    unsigned tileCount=0;
};

// The returned X/Y bounds are integer coordinates in one world-anchored
// lattice. Partition after snapping, so adjacent apertures cannot emit the
// same cell twice. Bounds are exclusive at the upper edge.
inline DirectionalEmissionGrid BuildDirectionalEmissionGrid(std::span<DirectionalEmissionBounds> volumes,
        std::vector<DirectionalEmissionBounds>& snapped, std::span<DirectionalEmissionBounds> tiles,
        uint32_t sampleBudget){
    if(sampleBudget==0)return {};
    unsigned count=PartitionDirectionalEmission(volumes,tiles);
    if(!count)return {};
    double area=0, farthest=0;
    for(const auto& tile:tiles.first(count)){
        area+=tile.Area();
        for(unsigned axis=0;axis<2;++axis)
            farthest=std::max({farthest,std::abs(double(tile.lower[axis])),std::abs(double(tile.upper[axis]))});
    }
    if(!(area>0&&std::isfinite(area)))return {};
    // Leave room for subcell jitter in the shader's FP32 lattice coordinates.
    const double minimum=std::max({std::sqrt(area/sampleBudget),std::ldexp(farthest,-21),
        std::sqrt(double(std::numeric_limits<float>::min()))});
    constexpr unsigned DensityLevelsPerOctave=4;
    int level=int(std::ceil(std::log2(minimum)*DensityLevelsPerOctave));
    snapped.resize(volumes.size());
    for(;;++level){
        const float spacing=float(std::exp2(double(level)/DensityLevelsPerOctave));
        if(!std::isfinite(spacing*spacing))return {};
        for(size_t i=0;i<volumes.size();++i){
            snapped[i]=volumes[i];
            for(unsigned axis=0;axis<2;++axis){
                snapped[i].lower[axis]=float(std::floor(double(volumes[i].lower[axis])/spacing));
                snapped[i].upper[axis]=float(std::ceil(double(volumes[i].upper[axis])/spacing));
            }
        }
        count=PartitionDirectionalEmission(snapped,tiles);
        double sampleCount=0;
        for(const auto& tile:tiles.first(count))sampleCount+=tile.Area();
        if(sampleCount<=sampleBudget)return {spacing,count};
    }
}

}
