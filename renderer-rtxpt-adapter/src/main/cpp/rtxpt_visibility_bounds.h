#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

// CPU-only bounds; local endpoints come from the validated positions used by the BLAS.
struct RtrVisibilityBox {
    std::array<float,3> lo{},hi{};
    bool Valid()const{
        for(unsigned i=0;i<3;++i)if(!std::isfinite(lo[i])||!std::isfinite(hi[i])||lo[i]>hi[i])return false;
        return true;
    }
    std::optional<RtrVisibilityBox> World(const float* pose)const{
        if(!Valid())return {};
        RtrVisibilityBox out;
        for(unsigned i=0;i<3;++i){
            const auto* row=pose+4*i;
            double a=row[3],b=a,magnitude=std::abs(a);
            for(unsigned j=0;j<3;++j){
                if(!std::isfinite(row[j]))return {};
                const double x=double(row[j])*lo[j],y=double(row[j])*hi[j];
                a+=std::min(x,y);b+=std::max(x,y);magnitude+=std::max(std::abs(x),std::abs(y));
            }
            // A float TLAS transform can round differently even with exactly the
            // same 3x4 coefficients (including cancellation and flush-to-zero).
            const double pad=8*(magnitude*std::numeric_limits<float>::epsilon()+std::numeric_limits<float>::min());
            if(!std::isfinite(a)||!std::isfinite(b)||a-pad < -double(std::numeric_limits<float>::max())
                ||b+pad > double(std::numeric_limits<float>::max()))return {};
            out.lo[i]=std::nextafter(float(a-pad),-std::numeric_limits<float>::infinity());
            out.hi[i]=std::nextafter(float(b+pad), std::numeric_limits<float>::infinity());
        }
        return out.Valid()?std::optional{out}:std::nullopt;
    }
    RtrVisibilityBox Union(const RtrVisibilityBox& rhs)const{
        auto result=*this;
        for(unsigned i=0;i<3;++i){result.lo[i]=std::min(lo[i],rhs.lo[i]);result.hi[i]=std::max(hi[i],rhs.hi[i]);}
        return result;
    }
    double SpanCost()const{
        double cost=0;for(unsigned i=0;i<3;++i){const double d=double(hi[i])-lo[i];cost+=d*d;}return cost;
    }
};

struct RtrVisibilityBoxes {
    static constexpr unsigned Capacity=4;
    std::array<RtrVisibilityBox,Capacity> boxes{};
    unsigned count=0;
    void Add(RtrVisibilityBox incoming){
        for(unsigned i=0;i<count;++i){const auto u=boxes[i].Union(incoming);
            if(u.lo==boxes[i].lo&&u.hi==boxes[i].hi)return;}
        if(count<Capacity){boxes[count++]=incoming;return;}
        // Keep every endpoint. Compact the least expensive pair, even when
        // that pair consists of two previously stored boxes.
        std::array<RtrVisibilityBox,Capacity+1> all{boxes[0],boxes[1],boxes[2],boxes[3],incoming};
        unsigned x=0,y=1;double best=std::numeric_limits<double>::infinity();
        for(unsigned i=0;i<Capacity;++i)for(unsigned j=i+1;j<=Capacity;++j){
            const double cost=all[i].Union(all[j]).SpanCost()-std::max(all[i].SpanCost(),all[j].SpanCost());
            if(cost<best){best=cost;x=i;y=j;}
        }
        boxes[x]=all[x].Union(all[y]);if(y<Capacity)boxes[y]=incoming;
    }
};

struct RtrVisibilitySweeps {
    // Keep separate buckets: merging across ages persistently would keep a
    // moving mesh's entire trajectory alive indefinitely. S survives S..S+3.
    std::array<RtrVisibilityBoxes,4> ages{};
    RtrVisibilityBoxes Publish(uint64_t sequence,const RtrVisibilityBoxes& changed){
        ages[sequence%ages.size()]=changed;
        RtrVisibilityBoxes result;
        for(const auto& frame:ages)for(unsigned i=0;i<frame.count;++i)result.Add(frame.boxes[i]);
        return result;
    }
};
