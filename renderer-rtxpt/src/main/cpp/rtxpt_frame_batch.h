#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <donut/engine/ThreadPool.h>

namespace rtr::upstream {
// For disjoint CPU table rows only. GPU command recording and graph mutations stay on the owner.
template<class Work> void RunDenseRowRanges(donut::engine::ThreadPool* workers,size_t count,Work&& work){
    constexpr size_t MaxLanes=4,MinRowsPerLane=1024;
    const size_t lanes=workers?std::clamp(count/MinRowsPerLane,size_t(1),MaxLanes):1;
    if(lanes==1){work(0,count);return;}
    std::array<std::exception_ptr,MaxLanes> errors{};
    auto run=[&](size_t lane){
        try{work(count*lane/lanes,count*(lane+1)/lanes);}catch(...){errors[lane]=std::current_exception();}
    };
    try{
        for(size_t lane=1;lane<lanes;++lane)workers->AddTask([&,lane]{run(lane);});
        run(0);
    }catch(...){workers->WaitForTasks();throw;}
    workers->WaitForTasks();
    for(const auto& error:errors)if(error)std::rethrow_exception(error);
}
// Resource allocation/preparation stays on its device owner, as in the 5.0.0
// publication lane. Batch data layout is preserved without worker admission,
// extra fences, or frame-local task allocations. Native GPU commands remain ordered.
template<class Work> void RunFrameBatch(donut::engine::ThreadPool*,size_t count,Work&& work){
    std::exception_ptr firstFailure;
    for(size_t i=0;i<count;++i){
        try{work(i);}catch(...){if(!firstFailure)firstFailure=std::current_exception();}
    }
    if(firstFailure)std::rethrow_exception(firstFailure);
}
}
