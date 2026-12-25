#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <utility>
#include <donut/engine/ThreadPool.h>

namespace rtr::upstream {
// For disjoint CPU ranges only. GPU command recording and graph mutations stay on the owner.
inline constexpr size_t MaxFramePackingLanes=4;
template<class Work> void RunCpuRanges(donut::engine::ThreadPool* workers,size_t count,size_t requestedLanes,Work&& work){
    const size_t lanes=workers&&count>1?std::clamp(requestedLanes,size_t(1),std::min(count,MaxFramePackingLanes)):1;
    if(lanes==1){work(0,count);return;}
    std::array<std::exception_ptr,MaxFramePackingLanes> errors{};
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
template<class Work> void RunDenseRowRanges(donut::engine::ThreadPool* workers,size_t count,Work&& work){
    RunCpuRanges(workers,count,count/1024,std::forward<Work>(work));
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
