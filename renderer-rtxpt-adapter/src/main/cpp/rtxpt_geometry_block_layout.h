#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace rtr::upstream::scene_upload {

// Restore published contiguous primitive groups after Donut renumbers the table.
// Only a native slot of the same width may be claimed; therefore the leftover
// owners and vacant slots always have identical width multisets. No mesh has
// to be moved temporarily to make room for another one.
class GeometryBlockLayout {
    static constexpr uint32_t End=std::numeric_limits<uint32_t>::max();
    std::vector<uint32_t> freeWidths,firstFree;

    template<class Mesh> static bool SetBase(const Mesh& mesh,uint32_t base){
        if(mesh.geometries.front()->globalGeometryIndex==static_cast<int>(base))return false;
        for(size_t g=0;g<mesh.geometries.size();++g)
            mesh.geometries[g]->globalGeometryIndex=static_cast<int>(base+g);
        return true;
    }
public:
    // pending borrows entries until the caller reconciles the changed GPU rows.
    template<class Entries,class Published,class Pending>
    size_t Restore(const Entries& entries,uint32_t rows,bool singleRowOnly,Published published,Pending& pending){
        pending.clear();
        freeWidths.assign(rows,singleRowOnly?1u:0u);
        if(!singleRowOnly)for(const auto& entry:entries){
            const auto& groups=entry.mesh->geometries;
            if(!groups.empty())freeWidths.at(groups.front()->globalGeometryIndex)=static_cast<uint32_t>(groups.size());
        }
        size_t moved=0;
        uint32_t largestMissing=0;
        for(const auto& entry:entries){
            const auto& groups=entry.mesh->geometries;
            if(groups.empty())continue;
            const auto width=static_cast<uint32_t>(groups.size());
            const size_t home=published(entry);
            if(home<rows&&freeWidths[home]==width){
                freeWidths[home]=0;
                moved+=SetBase(*entry.mesh,static_cast<uint32_t>(home));
            }else{
                pending.push_back(&entry.mesh);
                largestMissing=std::max(largestMissing,width);
            }
        }
        if(pending.empty())return moved;
        firstFree.assign(size_t(largestMissing)+1,End);
        for(uint32_t i=rows;i!=0;){
            const auto slot=--i,width=freeWidths[slot];
            if(width){auto& head=firstFree.at(width);freeWidths[slot]=head;head=slot;}
        }
        for(const auto* mesh:pending){
            auto& head=firstFree[(*mesh)->geometries.size()];
            if(head==End)throw std::logic_error("No native geometry block of the requested width");
            const auto slot=head;head=freeWidths[slot];moved+=SetBase(**mesh,slot);
        }
        return moved;
    }
};
} // namespace rtr::upstream::scene_upload
