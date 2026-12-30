#pragma once

#include <donut/core/math/math.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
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

// Bucket by centroid only for locality. Each occupied box contains ALL three
// corners, even for a triangle spanning the entire mesh. Never discard an
// interface on the basis of its normal, its material or on-screen visibility.
// Invalid/missing geometry returns an empty refinement, i.e. the outer bound.
template<class Inputs>
inline std::vector<donut::math::box3> DirectionalTriangleBoxes(const Inputs& input,
        const donut::math::box3& local,const float (&pose)[12],float epsilon){
    namespace dm=donut::math;
    const auto& idx=input.canonicalIndices;
    const auto& pos=input.positions;
    if(!idx.data||!idx.count||idx.count%3||pos.size()%3||!ValidDirectionalMediumBounds(local))return {};
    std::array<dm::box3,64> bins;bins.fill(dm::box3::empty());
    const auto extent=local.diagonal();
    for(size_t i=0;i<idx.count;i+=3){
        uint32_t t[3];std::memcpy(t,idx.data+i*4,sizeof(t));
        auto tri=dm::box3::empty();
        for(uint32_t v:t){
            if(v>=pos.size()/3)return {};
            size_t off=size_t(v)*3;dm::float3 p(pos[off],pos[off+1],pos[off+2]);
            if(!dm::all(dm::isfinite(p))||dm::any(p<local.m_mins)||dm::any(p>local.m_maxs))return {};
            tri|=p;
        }
        const auto mid=tri.center();unsigned k=0;
        for(unsigned a=0;a<3;++a){
            const auto x=extent[a]>0?(mid[a]-local.m_mins[a])/extent[a]:0.f;
            if(!std::isfinite(x))return {};
            k=k*4+unsigned(std::clamp(x*4.f,0.f,3.f));
        }
        bins[k]|=tri;
    }
    std::vector<dm::box3> result;
    for(const auto& box:bins)if(!box.isempty()){
        auto world=TransformDirectionalMediumBounds(box,pose,epsilon);
        if(!ValidDirectionalMediumBounds(world))return {};
        result.push_back(world);
    }
    return result;
}

// Rows are owned by authored identity. Their compact iteration order is
// independent of native scene slot migration and has no holes on retirement.
class DirectionalMediumBounds {
public:
    struct Row {
        donut::math::box3 bounds;
        const std::string* name; // points into the index, stable on rehash
        std::vector<donut::math::box3> parts;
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

    void Set(const std::string& name,const donut::math::box3& bounds,std::vector<donut::math::box3> parts={}){
        if(!ValidDirectionalMediumBounds(bounds)){Erase(name);return;}
        auto [slot,inserted]=slots.try_emplace(name,rows.size());
        if(inserted){
            try{rows.push_back({bounds,&slot->first,std::move(parts)});}
            catch(...){slots.erase(slot);throw;}
        }else{
            auto& previous=rows[slot->second];
            const auto equal=[](const auto& a,const auto& b){return SamePoint(a.m_mins,b.m_mins)&&SamePoint(a.m_maxs,b.m_maxs);};
            if(equal(previous.bounds,bounds)&&std::ranges::equal(previous.parts,parts,equal))return;
            previous.bounds=bounds;previous.parts=std::move(parts);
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
