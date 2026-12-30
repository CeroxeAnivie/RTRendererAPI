#pragma once
#include "rtxpt_world_frame.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

// This is an access view, not a duplicate scene. Mesh assets, transforms, corner
// attributes, material indirections and descriptor indices are all read from the
// same published Donut rows used by DXR. In particular, parked and off-camera
// objects never become visible simply because they are in the acceleration structure.
struct RtrWorldSceneView {
    struct Draw {
        uint32_t instance, geometry, flags, firstTriangle;
        uint32_t vertices;
        bool partial;
    };
    std::vector<Draw> draws;
    std::vector<uint32_t> membership;
    uint64_t publication=0;

    template<class Scene,class Lighting>
    void Resolve(const Scene& scene,const RtrWorldFrame& frame,const Lighting& lighting) {
        if(!scene||!scene->GetSceneGraph()||!scene->GetInstanceBuffer()||!scene->GetGeometryBuffer()
                ||!scene->GetMaterialBuffer()||!scene->GetDescriptorTable()||frame.sequence!=lighting.sequence
                ||frame.revision!=lighting.sceneRevision||frame.lightingWidth!=lighting.width||frame.lightingHeight!=lighting.height)
            throw std::logic_error("World scene and lighting do not have a common publication");
        const auto& graph=scene->GetSceneGraph();
        const auto& live=graph->GetMeshInstances();
        if(live.size()>UINT32_MAX||frame.drawIds.size()>live.size())throw std::length_error("World draw list exceeds live scene");
        membership.assign(std::max<size_t>(live.size(),1),0);
        draws.clear();draws.reserve(frame.drawIds.size());
        for(uint64_t encoded:frame.drawIds){
            const uint32_t flags=uint32_t(encoded>>56);
            const auto id=encoded&0x00ffffffffffffffull;
            const bool primitive=(flags&16u)!=0;
            if((flags&~63u)||!(flags&1u)||(!primitive&&!id)||(flags&12u)==12u||((flags&32u)&&(flags&24u)!=8u))
                throw std::invalid_argument("World instance namespace or flags invalid");
            // Never cache a dense slot. Removing a node can swap the last live
            // row into its place even when its mesh itself was not updated.
            const auto name=(primitive?"p":"i")+std::to_string(id);
            const auto found=lighting.instanceSlots.find(name);
            if(found==lighting.instanceSlots.end()||found->second>=live.size())
                throw std::logic_error("World draw references an unpublished instance: "+name);
            const auto slot=found->second;
            const auto& instance=live[slot];
            if(!instance||!instance->GetNode()||instance->GetNode()->GetName()!=name||instance->GetInstanceIndex()!=slot
                    ||membership[slot]||!lighting.DirectInstanceMask(name))
                throw std::logic_error("Ambiguous or retired world owner: "+name);
            const auto& mesh=instance->GetMesh();
            if(!mesh||mesh->geometries.empty())throw std::logic_error("World owner has no geometry");
            membership[slot]=flags;
            const auto attr=lighting.instanceAttributes.find(name);
            const bool complete=attr!=lighting.instanceAttributes.end()&&attr->second.surfaceVisibility.w==1.f
                &&attr->second.surfaceVisibility.x==1.f&&attr->second.rolesVisibility.w==0.f
                &&attr->second.rolesVisibility.y==1.f&&attr->second.rolesVisibility.x!=256.f;
            for(size_t i=0;i<mesh->geometries.size();++i){
                const auto& geometry=mesh->geometries[i];
                if(!geometry||!geometry->numIndices||geometry->numIndices%3||i>UINT32_MAX)
                    throw std::logic_error("Non-triangular world geometry");
                draws.push_back({slot,uint32_t(i),flags,0,uint32_t(geometry->numIndices),!complete||(flags&12u)!=0});
            }
        }
        publication=frame.sequence;
    }
};
