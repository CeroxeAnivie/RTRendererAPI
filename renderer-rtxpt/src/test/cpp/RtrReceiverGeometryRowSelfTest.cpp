#include "rtxpt_receiver_geometry_row.h"

#include <iostream>
#include <stdexcept>

struct Row {
    uint32_t triangles;
    std::array<uint32_t,4> texturePolicies;
    float maskedOpacity;
    uint32_t surfaceSelector;
};

static void Check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}

int main(){
    constexpr std::array<uint32_t,4> policies{1,2,3,4};
    constexpr Row a{2,policies,0.25f,3};
    constexpr Row b{2,policies,0.25f,2};
    Row gpu=a;
    const auto publish=[&](const Row& row){
        if(rtr::ReceiverGeometryRowNeedsUpload(true,4,4,6,&row,policies,0.25f))gpu=row;
    };
    publish(b);
    Check(gpu.surfaceSelector==b.surfaceSelector,"Slot reused by a new owner");
    publish(a);
    Check(gpu.surfaceSelector==a.surfaceSelector,"Returning owner must republish the cached surface selector");
    Check(!rtr::ReceiverGeometryRowNeedsUpload(false,4,4,6,&a,policies,0.25f),"Identical material must not upload");
    Check(rtr::ReceiverGeometryRowNeedsUpload(false,5,4,6,&a,policies,0.25f),"Changed index");
    Check(rtr::ReceiverGeometryRowNeedsUpload(false,4,4,9,&a,policies,0.25f),"Changed corner count");
    Check(rtr::ReceiverGeometryRowNeedsUpload(false,4,4,6,&a,{5,2,3,4},0.25f),"Changed sampler policy");
    Check(rtr::ReceiverGeometryRowNeedsUpload(false,4,4,6,&a,policies,0.5f),"Changed opacity");
    Check(rtr::ReceiverGeometryRowNeedsUpload<Row>(false,4,4,6,nullptr,policies,0.25f),"Absent retained range");
    std::cout<<"RECEIVER_GEOMETRY_ROW PASS reentry, material no-op, index, count, sampler, opacity, new row\n";
}
