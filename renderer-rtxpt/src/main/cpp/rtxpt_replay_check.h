#pragma once
#include "RtrReplayLayout.h"
#include "rtxpt_surface_trace.h"
#include <nvrhi/nvrhi.h>
#include <array>
#include <bit>
#include <cstdio>
#include <stdexcept>

// Copy only the validation totals. Never map a buffer before its copy completes.
class RtrReplayCheck {
    static constexpr uint32_t Bytes=RTR_REPLAY_PREFIX-RTR_REPLAY_TOTALS;
    static_assert(Bytes==208*sizeof(uint32_t));
    static_assert(RTR_SURFACE_EDGE-RTR_REPLAY_TOTALS==192*sizeof(uint32_t));
    struct Slot {
        nvrhi::BufferHandle staging;
        nvrhi::TimerQueryHandle done;
        uint64_t sequence=0;
        uint32_t pixels=0,phase=0;
        uint32_t capacity=0,chainBytes=0;
        bool reference=false,timed=false,pending=false;
    };
    std::array<Slot,8> slots{};
    nvrhi::IDevice* owner=nullptr;
public:
    RtrSurfaceTrace trace;
    enum class Result { Incomplete, Different, Equal };
    static constexpr Result Evaluate(const uint32_t* v,uint32_t pixels,bool reference,uint32_t phase=0){
        // A surface pixel can use old and freshly baked lights AND trace another
        // live source. Sky pixels need no local lighting. Count the overlap.
        const bool invalid=phase?(reference||v[2]>pixels||(phase==1&&v[3]!=0)||v[15]>v[3]||v[15]>v[13]):
            (v[15]!=0||v[2]!=v[3]||(reference?v[2]!=0:v[2]==0));
        if(!pixels||v[0]!=pixels||v[1]!=pixels||v[6]!=pixels||invalid||
           v[3]>pixels||uint64_t(v[13])+v[3]>uint64_t(pixels)+v[15]||v[4]||v[5])
            return Result::Incomplete;
        return (v[7]|v[8]|v[9]|v[10]|v[11]|v[12]|v[14])?Result::Different:Result::Equal;
    }
    void Poll(nvrhi::IDevice* device){
        for(auto& slot:slots){
            if(!slot.pending||!device->pollTimerQuery(slot.done))continue;
            const auto* v=static_cast<const uint32_t*>(device->mapBuffer(slot.staging,nvrhi::CpuAccessMode::Read));
            if(!v)throw std::runtime_error("Cannot map replay verification counters");
            auto result=Evaluate(v,slot.pixels,slot.reference,slot.phase);
            if(slot.phase){
                const auto seq=static_cast<unsigned long long>(slot.sequence);
                const auto* w=v+160;
                std::fprintf(stderr,"RTXPT edge cause: sequence=%llu none=%u secondCandidate=%u prunedBranch=%u prunedLeaf=%u caster=%u backFacing=%u afterLitWinner=%u\n",
                    seq,w[26],w[27],w[28],w[29],w[30],v[200],w[31]);
                if(v[37])std::fprintf(stderr,"RTXPT edge witness: sequence=%llu pixel=%u,%u cause=%u previousKey=%u incomingKey=%u previousSide=%u position=%.9g,%.9g,%.9g faceKey=%u finalKey=%u finalSide=%u hint=%u score=%08x predicted=%08x,%08x,%08x code=%08x\n",
                    seq,v[38],v[39],v[88],v[89],v[90],v[91],std::bit_cast<float>(v[92]),std::bit_cast<float>(v[93]),std::bit_cast<float>(v[94]),v[95],v[192],v[193],v[194],v[195],v[196],v[197],v[198],v[199]);
                std::fprintf(stderr,"RTXPT surface probe: sequence=%llu transmission=%u alphaNear=%u alphaPartial=%u alphaZero=%u alphaWatched=%u scrolling=%u watchDark=%u watchSingle=%u watchMulti=%u watchPartial=%u watchMovedLit=%u predictedLocalEqual=%u predictedLocalDiff=%u hintEqual=%u hintDiff=%u keyExact=%u keyAmbiguous=%u keyOther=%u sideZero=%u sideLit=%u sideOther=%u singleExact=%u singleDiff=%u multiZeroExact=%u multiZeroDiff=%u partial=%u\n",
                    seq,w[0],w[1],w[2],w[3],w[4],w[5],w[6],w[7],w[8],w[9],w[10],w[11],w[12],w[13],w[14],w[15],w[16],w[17],w[18],w[19],w[20],w[21],w[22],w[23],w[24],w[25]);
                uint64_t total=0,miss=0;
                for(unsigned i=16;i<32;++i)total+=v[i];
                for(unsigned i=144;i<=156;++i)miss+=v[i];
                if(total!=slot.pixels||miss!=v[26]||v[23]||v[27]||v[29]!=v[2]||v[30]+v[31]!=v[3]||v[15]||
                   uint64_t(v[16])+v[2]+v[3]+v[13]!=total||v[32]>v[31]||v[33]>v[30])result=Result::Incomplete;
                else if(v[34]||v[35]||v[36])result=Result::Different;
                if(v[201]>v[31]||v[202]>v[30])result=Result::Incomplete;
                if(v[204]>v[203]||v[203]>v[30])result=Result::Incomplete;
                if(v[206]>v[30]||v[205]>v[19])result=Result::Incomplete;
                std::fprintf(stderr,"RTXPT surface recovered: sequence=%llu dominantLit=%u formerlyUnknown=%u orderBlocked=%u rimFallback=%u interiorLit=%u\n",seq,v[203],v[204],v[156],v[205],v[206]);
                std::fprintf(stderr,"RTXPT surface queries: sequence=%llu bypass=%u grass=%u moving=%u coverage=%u material=%u normal=%u plane=%u headerError=%u empty=%u outside=%u absent=%u badCoeff=%u watch=%u fresh=%u lit=%u dark=%u movedDark=%u movedLit=%u localDiff=%u supportDiff=%u dynamicDiff=%u noLightSubset=%u rearFirstSubset=%u\n",
                    seq,v[16],v[17],v[18],v[19],v[20],v[21],v[22],v[23],v[24],v[25],v[26],v[27],v[28],v[29],v[30],v[31],v[32],v[33],v[34],v[35],v[36],v[201],v[202]);
                std::fprintf(stderr,"RTXPT surface misses: sequence=%llu unbaked=%u boundary=%u powerless=%u noPage=%u contact=%u unknown=%u noSupport=%u ambiguous=%u slotLimit=%u rival=%u dynamic=%u moving=%u orderBlocked=%u\n",
                    seq,v[144],v[145],v[146],v[147],v[148],v[149],v[150],v[151],v[152],v[153],v[154],v[155],v[156]);
                for(unsigned index:{40u,96u})if(v[index]){
                    const auto* p=v+index;
                    std::fprintf(stderr,"RTXPT surface witness: sequence=%llu pixel=%u,%u diff=%u reason=%u key=%u code=%08x traits=%u position=%.9g,%.9g,%.9g instance=%u primitive=%u localSupport=%08x,%08x,%08x,%u/%08x,%08x,%08x,%u dynamic=%08x,%08x,%08x/%08x,%08x,%08x edge=%u,%u,%u,%08x/%u,%u,%u,%08x direct=%08x,%08x,%08x,%08x/%08x,%08x,%08x,%08x\n",
                        seq,p[1],p[2],p[3],p[4],p[5],p[6],p[7],std::bit_cast<float>(p[8]),std::bit_cast<float>(p[9]),std::bit_cast<float>(p[10]),p[11],p[15],p[16],p[17],p[18],p[19],p[20],p[21],p[22],p[23],p[24],p[25],p[26],p[28],p[29],p[30],p[32],p[33],p[34],p[35],p[36],p[37],p[38],p[39],p[40],p[41],p[42],p[43],p[44],p[45],p[46],p[47]);
                }
            }
            std::fprintf(stderr,"RTXPT replay check: sequence=%llu reference=%u timed=%u pixels=%u phase=%u capture=%u read=%u stored=%u hits=%u missing=%u surface=%u compared=%u rgb=%u alpha=%u specular=%u sun=%u edge=%u nonfinite=%u realtime=%u invalidGain=%u mixed=%u result=%s\n",
                static_cast<unsigned long long>(slot.sequence),unsigned(slot.reference),unsigned(slot.timed),slot.pixels,slot.phase,
                v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8],v[9],v[10],v[11],v[12],v[13],v[14],v[15],
                result==Result::Incomplete?"incomplete":result==Result::Equal?"equal":"different");
            if(slot.chainBytes){
                try{trace.Readback(slot.sequence,v+Bytes/4,slot.pixels);}
                catch(...){device->unmapBuffer(slot.staging);throw;}
            }
            device->unmapBuffer(slot.staging);device->resetTimerQuery(slot.done);slot.pending=false;
        }
    }
    void Drain(){
        if(!owner)return;
        owner->waitForIdle();Poll(owner);
        for(auto& slot:slots)if(slot.pending)throw std::runtime_error("Missing final lighting comparison");
    }
    void Record(nvrhi::IDevice* device,nvrhi::ICommandList* command,nvrhi::IBuffer* work,
                 uint64_t sequence,uint32_t pixels,bool reference,bool timed,uint32_t phase,uint32_t chainOffset=0){
        owner=device;
        for(auto& slot:slots){
            if(slot.pending)continue;
            slot.chainBytes=chainOffset?pixels*RTR_SURFACE_CHAIN_STRIDE:0;
            if(!slot.staging||!slot.done||slot.capacity<Bytes+slot.chainBytes){
                nvrhi::BufferDesc desc;desc.byteSize=Bytes+slot.chainBytes;desc.cpuAccess=nvrhi::CpuAccessMode::Read;
                slot.capacity=Bytes+slot.chainBytes;
                desc.initialState=nvrhi::ResourceStates::CopyDest;desc.debugName="Replay comparison totals";
                slot.staging=device->createBuffer(desc);slot.done=device->createTimerQuery();
                if(!slot.staging||!slot.done)throw std::runtime_error("Cannot allocate replay verification readback");
            }
            slot.sequence=sequence;slot.pixels=pixels;slot.reference=reference;slot.timed=timed;slot.phase=phase;
            command->beginTimerQuery(slot.done);
            command->copyBuffer(slot.staging,0,work,RTR_REPLAY_TOTALS,Bytes);
            if(slot.chainBytes)command->copyBuffer(slot.staging,Bytes,work,chainOffset,slot.chainBytes);
            command->endTimerQuery(slot.done);slot.pending=true;return;
        }
        std::fprintf(stderr,"RTXPT replay check: sequence=%llu result=skipped\n",static_cast<unsigned long long>(sequence));
    }
};
