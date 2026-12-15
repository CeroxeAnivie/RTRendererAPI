#pragma once
#include "RtrReplayLayout.h"
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

// Diagnostic only. CPU publications and delayed GPU readbacks share a stream,
// never a mutable last-frame pointer. One writer on the render thread.
struct RtrSurfaceTrace {
    using U=uint32_t;
    using Clock=std::chrono::steady_clock;
    using Row=std::array<U,16>;
    static U F(float x){return std::bit_cast<U>(x);}
    static uint64_t Now(){return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();}
    FILE* file=nullptr;
    uint64_t written=0,sequence=0,started=0,meshEnd=0,pageEnd=0;
    U serial=0;
    std::vector<Row> rows;
    std::array<uint64_t,36> counts{},dropped{};
    RtrSurfaceTrace()=default;
    RtrSurfaceTrace(const RtrSurfaceTrace&)=delete;
    RtrSurfaceTrace& operator=(const RtrSurfaceTrace&)=delete;
    ~RtrSurfaceTrace(){if(file)std::fclose(file);}
    void Open(){
        if(file)return;
        const char* mode=std::getenv("RTR_RTXPT_SURFACE_TRACE");
        if(!mode||std::strcmp(mode,"1"))return;
        // The launcher assigns a fresh game working directory for every run.
        file=std::fopen("surface-chain.bin","wbx");
        if(!file)throw std::runtime_error("Cannot create exclusive surface trace in game directory");
        std::setvbuf(file,nullptr,_IOFBF,1u<<20);
    }
    void Packet(U type,uint64_t seq,const void* data,size_t bytes,U count){
        if(!file)return;
        if(bytes>UINT32_MAX||written+bytes+32>(uint64_t(60)<<30))throw std::runtime_error("Surface trace size budget exhausted; incomplete capture");
        const U header[]={0x32544653u,type,U(seq),U(seq>>32),++serial,count,U(bytes),~U(bytes)};
        if(std::fwrite(header,1,sizeof header,file)!=sizeof header||(bytes&&std::fwrite(data,1,bytes,file)!=bytes))
            throw std::runtime_error("Surface trace write failed");
        written+=bytes+sizeof header;
    }
    void FlushRows(){if(!rows.empty()){Packet(1,sequence,rows.data(),rows.size()*sizeof(Row),U(rows.size()));rows.clear();}}
    static U Cap(U type){
        switch(type){case 4:case 12:case 13:case 14:case 29:return 1048576;
            case 6:case 7:case 32:case 33:return 1048576;case 9:return 262144;
            case 5:case 22:return 1048576;case 25:return 4194304;case 10:case 16:case 23:case 30:return 16384;
            default:return ~0u;}
    }
    void Add(Row row){
        const U type=row[0];if(type<counts.size())++counts[type];
        if(type<35&&counts[type]>Cap(type)){++dropped[type];return;}
        rows.push_back(row);if(rows.size()>=8192)FlushRows();
    }
    void Begin(uint64_t seq,U phase,U constantWords,U sources){
        sequence=seq;started=Now();meshEnd=pageEnd=started;
        counts.fill(0);
        Add({1,phase,constantWords,sources});
    }
    void End(U phase,U generation,U active,U upload,U header,U bytes,U moving){
        const auto end=Now();
        Add({2,phase,generation,active,upload,header,bytes,moving,U((meshEnd-started)/1000),U((pageEnd-meshEnd)/1000),U((end-pageEnd)/1000)});
        for(U type:{3u,4u,5u,6u,7u,8u,9u,10u,11u,12u,13u,14u,15u,16u,17u,18u,19u,20u,21u,22u,23u,24u,25u,26u,27u,28u,29u,30u,31u,32u,33u})
            Add({34,type,U(counts[type]),U(counts[type]>>32),U(dropped[type]),U(dropped[type]>>32),Cap(type)});
        uint64_t total=0;for(auto value:dropped)total+=value;
        Add({35,U(total),U(total>>32)});
        FlushRows();
    }
    void Readback(uint64_t seq,const U* words,U pixels){
        Packet(2,seq,words,size_t(pixels)*RTR_SURFACE_CHAIN_STRIDE,pixels);
        if(std::fflush(file))throw std::runtime_error("Surface trace flush failed");
    }
};
