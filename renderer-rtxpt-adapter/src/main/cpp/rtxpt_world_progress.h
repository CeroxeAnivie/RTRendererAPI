#pragma once
#include <chrono>
#include <cstdio>
#include <cstdlib>

// Opt-in startup breadcrumbs: flush before entering the driver so a stalled
// creation call is observable even when no GPU timestamp is retired yet.
inline void RtrWorldProgress(const char* phase, unsigned long long sequence=0, unsigned long long revision=0){
    static const bool enabled=std::getenv("RTR_WORLD_STARTUP_TRACE")!=nullptr;
    if(!enabled)return;
    // Do not keep printing/flushing per-frame breadcrumbs into the measured window.
    static const bool shortTrace=std::getenv("RTR_WORLD_CLOCK_PROFILE")!=nullptr;
    if(shortTrace&&sequence>12)return;
    static const auto start=std::chrono::steady_clock::now();
    const auto us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
    std::fprintf(stderr,"WORLD_INIT us=%lld phase=%s seq=%llu rev=%llu\n",static_cast<long long>(us),phase,sequence,revision);
    std::fflush(stderr);
}
