#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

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

}
