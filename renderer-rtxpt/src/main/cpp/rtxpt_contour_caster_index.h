#pragma once
#include "rtxpt_directional_medium_bounds.h"
#include <limits>
#include <stdexcept>

namespace rtr::optical {
// A receiver footprint is a bundle of parallel shadow rays. A missed expanded
// node excludes every enclosed material caster, not just the centre ray.
// Stackless preorder: on a miss skip the subtree; on a hit descend or report a leaf.
struct ContourCasterNode {donut::math::float3 lower;uint32_t end;donut::math::float3 upper;uint32_t leaf;};
static_assert(sizeof(ContourCasterNode)==32);

class ContourCasterIndex {
    using Box=donut::math::box3;
    std::vector<Box> boxes;
    std::vector<ContourCasterNode> nodes;
    void Split(std::span<Box> range){
        Box bounds=range.front();for(auto& box:range.subspan(1))bounds|=box;
        size_t slot=nodes.size();nodes.push_back({bounds.m_mins,0,bounds.m_maxs,uint32_t(range.size()==1)});
        if(range.size()>1){
            const auto d=bounds.diagonal();unsigned axis=d.y>d.x?1:0;if(d.z>d[axis])axis=2;
            size_t half=range.size()/2;
            std::nth_element(range.begin(),range.begin()+half,range.end(),[axis](const Box& a,const Box& b){
                return a.center()[axis]<b.center()[axis];});
            Split(range.first(half));Split(range.subspan(half));
        }
        nodes[slot].end=uint32_t(nodes.size());
    }
public:
    std::span<const ContourCasterNode> Build(std::span<const DirectionalMediumBounds::Row> rows){
        if(rows.size()>std::numeric_limits<uint32_t>::max()/2)throw std::length_error("Too many contour casters");
        nodes.clear();boxes.clear();
        boxes.reserve(rows.size());for(auto& row:rows)boxes.push_back(row.bounds);
        if(boxes.empty()){nodes.push_back({});return nodes;}
        nodes.reserve(2*boxes.size()-1);Split(boxes);return nodes;
    }
};
}
