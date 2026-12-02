#include "rtxpt_frame_batch.h"
#include <atomic>
#include <vector>
#include <iostream>
#include <mutex>
#include <set>
#include <stdexcept>

static void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(){
    donut::engine::ThreadPool workers(3);
    std::vector<unsigned> visits(96);std::set<std::thread::id> threads;std::mutex mutex;
    rtr::upstream::RunFrameBatch(&workers,visits.size(),[&](size_t i){
        ++visits[i];std::lock_guard lock(mutex);threads.insert(std::this_thread::get_id());
    });
    for(auto value:visits)Require(value==1,"Batch lost or repeated an input");
    Require(threads.size()==1&&*threads.begin()==std::this_thread::get_id(),"Resource batch left the device owner");
    std::fill(visits.begin(),visits.end(),0);
    bool failed=false;
    try{rtr::upstream::RunFrameBatch(&workers,visits.size(),[&](size_t i){
        ++visits[i];if(i==3)throw std::runtime_error("first-input-error");if(i==17)throw std::runtime_error("later-input-error");
    });}catch(const std::runtime_error& error){failed=std::string(error.what())=="first-input-error";}
    Require(failed,"Worker error did not reach its frame owner in input order");
    for(auto value:visits)Require(value==1,"Batch escaped before its jobs joined");
    const auto owner=std::this_thread::get_id();
    rtr::upstream::RunFrameBatch(&workers,3,[&](size_t){Require(std::this_thread::get_id()==owner,"Small batch left its owner");});
    rtr::upstream::RunFrameBatch(nullptr,96,[&](size_t){Require(std::this_thread::get_id()==owner,"Serial backend left its owner");});
    for(size_t count:{size_t(0),size_t(97),size_t(2049),size_t(8427)}){
        std::vector<std::atomic<unsigned>> covered(count);
        rtr::upstream::RunDenseRowRanges(&workers,count,[&](size_t first,size_t end){
            for(size_t i=first;i<end;++i)++covered.at(i);
        });
        for(auto& row:covered)Require(row==1,"Dense CPU row missing or visited twice");
    }
    std::atomic<unsigned> finished=0;
    try{rtr::upstream::RunDenseRowRanges(&workers,8192,[&](size_t first,size_t){
        ++finished;if(first==2048)throw std::runtime_error("bad dense row");
    });throw std::runtime_error("Lost worker failure");}
    catch(const std::runtime_error& e){Require(std::string(e.what())=="bad dense row"&&finished==4,"Failed range escaped join");}
    constexpr size_t meshCount=31;
    std::array<size_t,meshCount+1> offsets{};
    for(size_t i=0;i<meshCount;++i)offsets[i+1]=offsets[i]+(i+1)*63;
    std::vector<uint8_t> serial(offsets.back()),parallel(offsets.back());
    auto pack=[&](auto& output,donut::engine::ThreadPool* pool){
        rtr::upstream::RunCpuRanges(pool,meshCount,4,[&](size_t first,size_t end){
            for(size_t mesh=first;mesh<end;++mesh)
                std::fill(output.begin()+offsets[mesh],output.begin()+offsets[mesh+1],uint8_t(mesh+1));
        });
    };
    pack(serial,nullptr);pack(parallel,&workers);
    Require(serial==parallel,"Parallel packing changed the staged bytes");
    std::cout<<"FRAME_BATCH PASS exactInputs=96 ownerSerialized=true deterministicFailure=true joined=true serialFallback=true\n";
}
