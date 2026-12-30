#pragma once
#include <array>
#include <charconv>
#include <cstdint>
#include <string_view>
#include <stdexcept>

// Page geometry and worker width are independent. Nothing here is keyed by
// a game object, distance, display resolution, or requested shadow setting.
struct RtrWorldPages {
    uint32_t x=32,y=32,classify=128,workers=64,options=7;
    static constexpr uint32_t Header=256;
    static constexpr uint32_t Index(uint32_t n){return n==64?0:n==128?1:2;}
    static RtrWorldPages Parse(std::string_view s){
        if(s.empty())return {};
        std::array<uint32_t,5> v{};
        for(unsigned i=0;i<5;i++){
            if(s.empty())throw std::invalid_argument("Incomplete world page layout");
            auto last=s.data()+s.size();auto r=std::from_chars(s.data(),last,v[i]);
            if(r.ec!=std::errc{}||(i==4?r.ptr!=last:r.ptr==last||*r.ptr!=':'))
                throw std::invalid_argument("Expected page width:height:classification:workers:options");
            if(i<4)s.remove_prefix(size_t(r.ptr-s.data())+1);
        }
        auto threads=[](uint32_t n){return n==64||n==128||n==256;};
        auto side=[](uint32_t n){return n==16||n==32||n==64;};
        if(!side(v[0])||!side(v[1])||!threads(v[2])||!threads(v[3])||v[4]>15)
            throw std::invalid_argument("Invalid world page geometry or option mask");
        return {v[0],v[1],v[2],v[3],v[4]};
    }
    uint32_t Flags()const{return 16u|((options&1)?32u:0u)|((options&2)?4096u:0u)|((options&4)?8192u:0u)|((options&8)?512u:0u);}
    uint32_t Shape()const{return x|(y<<8)|(workers<<16);}
    uint64_t Bytes(uint32_t width,uint32_t height)const{
        if(!width||!height||width>16384||height>16384)return 0;
        uint64_t capacity=uint64_t((width+x-1)/x)*((height+y-1)/y)*x*y;
        // Each of the two lists can separately hold every tile's maximum
        // number of chunks. Tickets are shared by the disjoint ranges.
        uint64_t bytes=Header+capacity*4+(capacity/workers)*16;
        return bytes<=256ull*1024*1024?bytes:0;
    }
};
