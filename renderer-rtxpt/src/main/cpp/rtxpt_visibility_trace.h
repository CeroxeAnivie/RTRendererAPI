#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <sstream>

struct RtrVisibilityTrace {
    enum Reason : uint32_t {
        Abandoned=1u,NoWrite=1u<<1,WrongCommit=1u<<2,NotRendered=1u<<3,Failed=1u<<4,Reset=1u<<5,
        Unload=1u<<6,ClearScene=1u<<7,Extent=1u<<8,OptOut=1u<<9,Fallback=1u<<10,Topology=1u<<11,
        Transform=1u<<12,Geometry=1u<<13,Texture=1u<<14,Material=1u<<15,Coverage=1u<<16,Mapping=1u<<17,
        Identity=1u<<18,Vertex=1u<<19,Instance=1u<<20,ClearAttributes=1u<<21,Sequence=1u<<22,
        RayKey=1u<<23,QueryFlags=1u<<24,Cut=1u<<25,Matrix=1u<<26,BoundsUnknown=1u<<27
    };
    static constexpr const char* labels[]={"beginAbandoned","completeNoWrite","completeMismatch","notRendered","frameFailed",
        "resetHistory","sceneUnload","sceneClear","resize","optOut","fallback","topology","transforms","geometry","texture",
        "material","coverage","surfaceMapping","rowIdentity","vertexCoverage","instanceVisibility","clearAttributes",
        "sequenceGap","rayKey","queryFlags","cameraCut","invalidMatrix","unknownCasterBounds"};
    static constexpr const char* rayLabels[]={"sun.x","sun.y","sun.z","moon.x","moon.y","moon.z","bias","skyReach","policy","nearNdc","farNdc"};
    using Rays=std::array<float,11>;
    static bool Requested(){const char* v=std::getenv("RTR_RTXPT_VISIBILITY_TRACE");return v&&std::strcmp(v,"1")==0;}
    bool enabled=false;
    struct Events {
        uint32_t mask=0,begins=0,records=0,rawRayChanges=0,rejectedRayChanges=0;
        uint32_t flags=0,dirtyCount=0;int available=-1;int64_t recordSequence=-1;
        std::array<uint32_t,std::size(labels)> counts{};
        Rays rays{};
    } frame;
    int64_t committed=-1;
    Rays committedRays{};uint32_t committedFlags=0;
    void Note(uint32_t mask){
        if(!enabled)return;
        frame.mask|=mask;
        for(size_t i=0;i<frame.counts.size();++i)if(mask&(1u<<i))++frame.counts[i];
    }
    void Finish(const char* outcome,uint64_t ownerSequence,uint64_t renderSequence,int64_t pending,
            bool promote,uint64_t generation,unsigned readIndex){
        if(!enabled)return;
        std::ostringstream reasons,rays;
        for(size_t i=0;i<frame.counts.size();++i)if(frame.counts[i])reasons<<labels[i]<<':'<<frame.counts[i]<<',';
        rays.precision(9);
        for(size_t i=0;i<committedRays.size();++i)if(frame.rawRayChanges&(1u<<i))
            rays<<rayLabels[i]<<':'<<committedRays[i]<<'>'<<frame.rays[i]<<',';
        std::fprintf(stderr,"RTR_VISIBILITY_FRAME sequence=%llu renderSequence=%llu recordSequence=%lld lastCommitted=%lld pending=%lld committed=%lld historyAvailable=%d begin=%u record=%u complete=%d outcome=%s readIndex=%u generation=%llu reasonMask=0x%x reasons=%s rayChanges=%s rejectedRayMask=0x%x flags=0x%x>0x%x dirtyCount=%u\n",
            (unsigned long long)ownerSequence,(unsigned long long)renderSequence,(long long)frame.recordSequence,(long long)committed,(long long)pending,
            (long long)(promote?pending:committed),frame.available,frame.begins,frame.records,int(std::strcmp(outcome,"complete")==0),
            outcome,readIndex,(unsigned long long)generation,frame.mask,reasons.str().c_str(),rays.str().c_str(),frame.rejectedRayChanges,committedFlags,frame.flags,frame.dirtyCount);
        if(promote){committed=pending;committedRays=frame.rays;committedFlags=frame.flags;}
        frame={};
    }
};
