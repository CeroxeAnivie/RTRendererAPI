#pragma once
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <atomic>
#include <functional>
#include <thread>

// One independent stack per calling thread. No output lock is held over a
// measured call. A flushed begin record survives a stalled driver or shutdown.
class RtrPipelineTiming final {
    using Tick = long long;
    static inline std::atomic<unsigned long long> next{0};
    static inline thread_local unsigned long long active=0;
    unsigned long long id=0,parent=0,thread=0;
    const char* stage;
    const char* status="ok";
    Tick start=0;
    int exceptions=0;
    static Tick now() noexcept {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void log(char event,Tick t,Tick bytes,const char* state) const noexcept {
        std::fprintf(stderr,"RTR_PSO %c %llu %llu %llu %lld %lld %s %s\n",event,id,parent,thread,t,bytes,stage,state);
        std::fflush(stderr);
    }
public:
    static bool enabled() noexcept {
        static const bool trace=[](){
#ifdef _MSC_VER
            char v[2]={};size_t n=0;
            return getenv_s(&n,v,sizeof(v),"RTR_PSO_TIMING")==0&&n==2&&v[0]=='1';
#else
            const char* v=std::getenv("RTR_PSO_TIMING");return v&&v[0]=='1'&&!v[1];
#endif
        }();
        return trace;
    }
    explicit RtrPipelineTiming(const char* name,Tick bytes=0) noexcept : stage(name) {
        if(!enabled())return;
        thread=std::hash<std::thread::id>{}(std::this_thread::get_id());
        id=next.fetch_add(1,std::memory_order_relaxed)+1;parent=active;active=id;
        exceptions=std::uncaught_exceptions();log('B',now(),bytes,"begin");start=now();
    }
    void result(const char* value) noexcept {status=value;}
    ~RtrPipelineTiming() noexcept {
        if(!id)return;
        const auto finish=now();active=parent;
        log('E',finish,finish-start,std::uncaught_exceptions()>exceptions?"exception":status);
    }
    RtrPipelineTiming(const RtrPipelineTiming&)=delete;
    RtrPipelineTiming& operator=(const RtrPipelineTiming&)=delete;
};
