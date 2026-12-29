// Diagnostic variants only. Elapsed low-word differences are modulo 2^32;
// individual spans are much shorter than one wrap. Totals use 64-bit atomics.
#ifdef RTR_INTERNAL_GPU_TIMING
enum RtrInternalStage { Root=0,
#define RTR_STAGE(name,parent) name,
#include "RtrInternalGpuStages.h"
#undef RTR_STAGE
    RtrStageCount
};
#define NV_SHADER_EXTN_SLOT u127
#include "NVAPI/nvHLSLExtns.h"
static bool rtrTimingTile=false,rtrTimingLane=false;
void RtrTimingSelect(uint2 group,uint lane){
    uint hash=(group.x*73856093u)^(group.y*19349663u);
    rtrTimingTile=(hash&3u)==0;
    rtrTimingLane=rtrTimingTile&&((lane+(hash>>2))&31u)==0;
}
uint RtrTimingClock(){return NvGetSpecial(NV_SPECIALOP_GLOBAL_TIMER_LO);}
void RtrTimingEnd(uint stage,uint begin){
    uint elapsed=RtrTimingClock()-begin;
#ifdef RTR_TIMING_WORLD_GRID
    stage+=RtrStageCount;
#endif
    uint64_t ignored;
    u_Work.InterlockedAdd64(48+16*stage,uint64_t(elapsed),ignored);
    u_Work.InterlockedAdd64(56+16*stage,uint64_t(1),ignored);
}
#define RTR_TIME_BEGIN(tag,select) bool rtrMeasure_##tag=(select);uint rtrStart_##tag=0;[branch]if(rtrMeasure_##tag)rtrStart_##tag=RtrTimingClock();
#define RTR_TIME_END(tag,stage) [branch]if(rtrMeasure_##tag)RtrTimingEnd(stage,rtrStart_##tag);
#else
#define RTR_TIME_BEGIN(tag,select)
#define RTR_TIME_END(tag,stage)
#endif
