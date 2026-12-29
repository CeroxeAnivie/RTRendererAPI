#pragma once
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <thread>

// Diagnostic breadcrumbs only. CPU timestamps are not GPU execution times.
namespace RtrWorldFault {
inline int Level() {
    static const int level=[] {
        const char* v=std::getenv("RTR_WORLD_FAULT_TRACE");
        return !v ? 0 : !std::strcmp(v,"2") ? 2 : !std::strcmp(v,"1") ? 1 : 0;
    }();
    return level;
}
using U64=unsigned long long;
inline U64 Now() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct Identity { U64 seq=0, rev=0; };
inline thread_local Identity frame;
struct Frame {
    Identity saved;
    Frame(U64 seq,U64 rev):saved(frame){frame={seq,rev};}
    ~Frame(){frame=saved;}
};
template<class... T> inline void Log(const char* phase,const char* format,T... args) noexcept {
    char data[1536]{};
    const int size=std::snprintf(data,sizeof(data),format,args...);
    std::fprintf(stderr,"WORLD_FAULT ns=%llu thread=%zu seq=%llu rev=%llu phase=%s %s truncated=%d\n",
        Now(),std::hash<std::thread::id>{}(std::this_thread::get_id()),frame.seq,frame.rev,phase,data,
        int(size<0||size>=int(sizeof(data))));
    std::fflush(stderr);
}
struct Scope {
    const char* name;
    U64 start=0;
    int exceptions=0;
    explicit Scope(const char* label):name(label){
        if(Level()){exceptions=std::uncaught_exceptions();Log(name,"edge=enter");start=Now();}
    }
    ~Scope(){if(start)Log(name,"edge=exit cpu_ns=%llu unwinding=%d",Now()-start,int(std::uncaught_exceptions()>exceptions));}
};
}
#define RTR_WORLD_LOG(...) do { if(RtrWorldFault::Level()) RtrWorldFault::Log(__VA_ARGS__); } while(false)
