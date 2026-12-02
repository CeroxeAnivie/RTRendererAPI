#pragma once

#include <donut/core/math/math.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace rtr::optical {

inline bool ValidDirectionalMediumBounds(const donut::math::box3& bounds){
    namespace dm=donut::math;
    return !bounds.isempty()&&dm::all(dm::isfinite(bounds.m_mins))&&dm::all(dm::isfinite(bounds.m_maxs));
}

inline donut::math::box3 TransformDirectionalMediumBounds(const donut::math::box3& local,
        const float (&pose)[12],float epsilon){
    namespace dm=donut::math;
    const auto localCenter=local.center(),localHalf=local.diagonal()*.5f;
    const dm::float3 center(
        localCenter.x*pose[0]+localCenter.y*pose[1]+localCenter.z*pose[2]+pose[3],
        localCenter.x*pose[4]+localCenter.y*pose[5]+localCenter.z*pose[6]+pose[7],
        localCenter.x*pose[8]+localCenter.y*pose[9]+localCenter.z*pose[10]+pose[11]);
    const dm::float3 extent(
        std::abs(pose[0])*localHalf.x+std::abs(pose[1])*localHalf.y+std::abs(pose[2])*localHalf.z,
        std::abs(pose[4])*localHalf.x+std::abs(pose[5])*localHalf.y+std::abs(pose[6])*localHalf.z,
        std::abs(pose[8])*localHalf.x+std::abs(pose[9])*localHalf.y+std::abs(pose[10])*localHalf.z);
    const float padding=std::max(4*epsilon,dm::length(center)*1.9073486e-6f);
    const auto conservativeExtent=extent+dm::float3(padding);
    auto bounds=dm::box3::empty();
    bounds|=center-conservativeExtent;
    bounds|=center+conservativeExtent;
    return bounds;
}

// Rows are owned by authored identity. Their compact iteration order is
// independent of native scene slot migration and has no holes on retirement.
class DirectionalMediumBounds {
public:
    struct Row {
        donut::math::box3 bounds;
        const std::string* name; // points into the index, stable on rehash
    };

    DirectionalMediumBounds()=default;
    DirectionalMediumBounds(const DirectionalMediumBounds&)=delete;
    DirectionalMediumBounds& operator=(const DirectionalMediumBounds&)=delete;

    std::span<const Row> Rows()const{return rows;}
    uint64_t Revision()const{return revision;}

    void Clear(){
        if(rows.empty())return;
        rows.clear();slots.clear();++revision;
    }

    void Reserve(size_t count){rows.reserve(count);slots.reserve(count);}

    void Erase(const std::string& name){
        const auto found=slots.find(name);
        if(found==slots.end())return;
        const size_t index=found->second;
        if(index!=rows.size()-1){
            rows[index]=rows.back();
            slots.at(*rows[index].name)=index;
        }
        rows.pop_back();slots.erase(found);++revision;
    }

    void Set(const std::string& name,const donut::math::box3& bounds){
        if(!ValidDirectionalMediumBounds(bounds)){Erase(name);return;}
        auto [slot,inserted]=slots.try_emplace(name,rows.size());
        if(inserted){
            try{rows.push_back({bounds,&slot->first});}
            catch(...){slots.erase(slot);throw;}
        }else{
            auto& previous=rows[slot->second].bounds;
            if(SamePoint(previous.m_mins,bounds.m_mins)&&SamePoint(previous.m_maxs,bounds.m_maxs))return;
            previous=bounds;
        }
        ++revision;
    }

private:
    static bool SamePoint(const donut::math::float3& left,const donut::math::float3& right){
        for(unsigned i=0;i<3;++i)
            if(std::bit_cast<uint32_t>(left[i])!=std::bit_cast<uint32_t>(right[i]))return false;
        return true;
    }

    std::unordered_map<std::string,size_t> slots;
    std::vector<Row> rows;
    uint64_t revision=0;
};

}
