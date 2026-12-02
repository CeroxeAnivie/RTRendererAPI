#include "rtxpt_geometry_block_layout.h"

#include <iostream>
#include <memory>
#include <random>
#include <unordered_set>

namespace {
struct Group { int globalGeometryIndex; };
struct Mesh { std::vector<std::shared_ptr<Group>> geometries; int published=-1; };
using Owner=std::shared_ptr<Mesh>;
struct Entry { Owner mesh; };
void check(bool value){if(!value)throw std::runtime_error("Geometry row placement mismatch");}
Owner make(size_t size){
    auto owner=std::make_shared<Mesh>();
    while(size--)owner->geometries.push_back(std::make_shared<Group>());
    return owner;
}
void exercise(bool single){
    rtr::upstream::scene_upload::GeometryBlockLayout layout;
    std::vector<Entry> entries;
    std::vector<const Owner*> pending;
    std::mt19937 rng(48573);
    for(int frame=0;frame<1000;++frame){
        if(frame%29==0)entries.clear();
        if(frame%4!=0){
            std::shuffle(entries.begin(),entries.end(),rng);
            if(!entries.empty())entries.resize(entries.size()-rng()%(entries.size()+1));
            for(unsigned i=0,n=rng()%60;i<n;++i)entries.push_back({make(single?1:rng()%6)});
        }
        std::vector<unsigned> nativeWidths;
        for(const auto& entry:entries){
            const auto& groups=entry.mesh->geometries;const auto base=nativeWidths.size();
            nativeWidths.resize(base+groups.size());
            for(size_t i=0;i<groups.size();++i)groups[i]->globalGeometryIndex=int(base+i);
            if(!groups.empty())nativeWidths[base]=static_cast<unsigned>(groups.size());
        }
        std::shuffle(entries.begin(),entries.end(),rng); // Registry iteration is independent of native numbering.
        const size_t moved=layout.Restore(entries,static_cast<uint32_t>(nativeWidths.size()),single,
            [](const Entry& e){return static_cast<size_t>(e.mesh->published);},pending);
        if(frame==0)check(!moved);
        std::vector<bool> used(nativeWidths.size());
        std::unordered_set<const Mesh*> mustUpload;
        for(const auto& entry:entries){
            const auto& mesh=*entry.mesh;if(mesh.geometries.empty())continue;
            const auto width=mesh.geometries.size(),base=static_cast<size_t>(mesh.geometries[0]->globalGeometryIndex);
            check(nativeWidths.at(base)==width);
            if(size_t(mesh.published)<nativeWidths.size()&&nativeWidths[mesh.published]==width)check(base==size_t(mesh.published));
            else mustUpload.insert(&mesh);
            for(size_t i=0;i<width;++i){check(!used.at(base+i)&&mesh.geometries[i]->globalGeometryIndex==int(base+i));used[base+i]=true;}
            entry.mesh->published=static_cast<int>(base);
        }
        for(auto* owner:pending)check(mustUpload.erase(owner->get())==1);
        check(mustUpload.empty()&&std::all_of(used.begin(),used.end(),[](bool v){return v;}));
    }
}
}
int main(){exercise(true);exercise(false);std::cout<<"GEOMETRY_BLOCK_LAYOUT PASS 2000 publications, stable homes, full row coverage, exact pending owners\n";}
