#pragma once
#include <nvrhi/d3d12.h>
#include <wrl/client.h>
#include "rtxpt_async_output.h"
#include "rtxpt_diagnostics.h"
#include <array>
#include <cstring>

// Owner-thread diagnostic only. The timestamp is a bottom-of-pipe marker in
// the producer list, NOT the hardware instant at which queue Signal updates
// the shared fence. CPU enqueue and later fence observations are separate rows.
namespace RtrReadyTiming {
constexpr uint32_t Capacity=64;
struct Token { uint32_t slot=Capacity;uint64_t session=0,serial=0; };
struct Identity {
    uint64_t packet=0,adapter=0,slot=0,generation=0,sequence=0,revision=0,value=0;
};
class Recorder {
    enum class Phase { Free, Recorded, Submitted };
    struct Sample {
        nvrhi::EventQueryHandle query;
        Microsoft::WRL::ComPtr<ID3D12Fence> fence;
        Phase phase=Phase::Free;
        Identity id;
        uint64_t serial=0,queue=0,frequency=0;
        uint32_t nativeQueueType=UINT32_MAX;
        nvrhi::CommandQueue queueType=nvrhi::CommandQueue::Graphics;
        HRESULT signal=E_PENDING;
        bool markerReported=false,observationReported=false;
    };
    nvrhi::IDevice* device;
    uint64_t session,nextSerial=1,qpcFrequency=0;
    uint64_t recorded=0,completed=0,dropped=0,calibrationFailures=0;
    std::array<Sample,Capacity> samples{};
    Microsoft::WRL::ComPtr<ID3D12QueryHeap> heap;
    nvrhi::BufferHandle readback;
    ID3D12Resource* resource=nullptr;
    void* mapped=nullptr;
    RtrAsyncOutput output;
    bool available=false;

    void Write(const char* kind,const Sample& s,const char* status,uint64_t gpu=0,uint64_t qpc=0,
        uint64_t before=0,uint64_t after=0,uint64_t observed=0,HRESULT error=S_OK){
        std::array<char,512> line{};
        const auto& id=s.id;
        const int size=std::snprintf(line.data(),line.size(),
            "%s,%llu,%llu,%llu,%llu,%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%u,%s\n",
            kind,session,s.serial,id.packet,s.queue,s.nativeQueueType,id.adapter,id.slot,id.generation,
            id.sequence,id.revision,uint64_t(reinterpret_cast<uintptr_t>(s.fence.Get())),id.value,
            gpu,s.frequency,qpc,qpcFrequency,before,after,observed,unsigned(error),status);
        if(size<0||size>=int(line.size())){++dropped;return;}
        output.Write(line.data());
    }
    bool Initialize(){
        auto* native=static_cast<ID3D12Device*>(device->getNativeObject(nvrhi::ObjectTypes::D3D12_Device).pointer);
        LARGE_INTEGER frequency{};
        if(!native||!QueryPerformanceFrequency(&frequency)||frequency.QuadPart<=0)return false;
        qpcFrequency=uint64_t(frequency.QuadPart);
        D3D12_QUERY_HEAP_DESC desc{};desc.Type=D3D12_QUERY_HEAP_TYPE_TIMESTAMP;desc.Count=Capacity;
        HRESULT hr=native->CreateQueryHeap(&desc,IID_PPV_ARGS(&heap));
        if(FAILED(hr)){Write("setup",{},"query_heap_failed",0,0,0,0,0,hr);return false;}
        nvrhi::BufferDesc buffer;buffer.byteSize=Capacity*sizeof(uint64_t);buffer.cpuAccess=nvrhi::CpuAccessMode::Read;
        buffer.initialState=nvrhi::ResourceStates::CopyDest;buffer.keepInitialState=true;buffer.debugName="Ready queue timestamps";
        readback=device->createBuffer(buffer);
        if(!readback)return false;
        resource=static_cast<ID3D12Resource*>(readback->getNativeObject(nvrhi::ObjectTypes::D3D12_Resource).pointer);
        if(!resource)return false;
        // setBufferState below retains the readback in NVRHI's submitted list.
        // Pin the native query heap to that resource too: Shutdown can release
        // our handles without freeing either GPU object while work is pending.
        static constexpr GUID HeapLifetime={0x4ea2ecf4,0xd646,0x4788,{0xb7,0xa4,0x51,0xcf,0xe2,0xdf,0x80,0x53}};
        hr=resource->SetPrivateDataInterface(HeapLifetime,heap.Get());
        if(FAILED(hr)){Write("setup",{},"heap_lifetime_failed",0,0,0,0,0,hr);return false;}
        D3D12_RANGE range{0,Capacity*sizeof(uint64_t)};
        hr=resource->Map(0,&range,&mapped);
        if(FAILED(hr)){Write("setup",{},"map_failed",0,0,0,0,0,hr);return false;}
        for(auto& s:samples){s.query=device->createEventQuery();if(!s.query)return false;}
        return true;
    }
    Sample* Find(Token token){
        if(token.slot>=Capacity||token.session!=session)return nullptr;
        auto& s=samples[token.slot];
        return s.serial==token.serial&&s.phase==Phase::Recorded?&s:nullptr;
    }
public:
    Recorder(nvrhi::IDevice* device,uint64_t session,const char* path):device(device),session(session),output(path,true){
        output.Write("kind,session,event,packet,queue,queue_type,adapter,slot,generation,sequence,revision,fence,value,gpu_tick,gpu_frequency,qpc_tick,qpc_frequency,native_before_ns,native_after_ns,observed_value,hresult,status\n");
        output.Write("# packet=1:lighting,2:surface; queue_type=D3D12_COMMAND_LIST_TYPE; queue/fence=process_local_identity; ticks=raw; native_ns=RtrDiagnostics::Now\n");
        output.Write("# queue_marker=producer_list_tail_before_shared_Signal; signal_enqueue=CPU_call_only; fence_observation=CPU_poll_only; no_hardware_fence_transition_timestamp\n");
        output.Write("# calibration=(gpu_tick,qpc_tick); clock_anchor=QPC_between_native_before/after; use_signed_tick_deltas; calibration_error_is_not_an_exact_bound\n");
        try{available=Initialize();}catch(...){available=false;}
        Write("setup",{},available?"ready":"unavailable");
    }
    ~Recorder(){if(mapped){D3D12_RANGE written{0,0};resource->Unmap(0,&written);}}
    Token Record(nvrhi::ICommandList* commands,Identity id,ID3D12Fence* fence){
        if(!available)return {};
        const auto type=commands->getDesc().queueType;
        if(type!=nvrhi::CommandQueue::Graphics&&type!=nvrhi::CommandQueue::Compute){++dropped;return {};}
        auto* list=static_cast<ID3D12GraphicsCommandList*>(commands->getNativeObject(nvrhi::ObjectTypes::D3D12_GraphicsCommandList).pointer);
        if(!list){++dropped;return {};}
        for(uint32_t i=0;i<Capacity;++i){
            auto& s=samples[i];if(s.phase!=Phase::Free)continue;
            commands->setBufferState(readback,nvrhi::ResourceStates::CopyDest);
            commands->commitBarriers();
            s.id=id;s.serial=nextSerial++;s.fence=fence;s.queueType=type;s.queue=0;s.frequency=0;
            s.markerReported=s.observationReported=false;s.signal=E_PENDING;s.phase=Phase::Recorded;
            list->EndQuery(heap.Get(),D3D12_QUERY_TYPE_TIMESTAMP,i);
            list->ResolveQueryData(heap.Get(),D3D12_QUERY_TYPE_TIMESTAMP,i,1,resource,i*sizeof(uint64_t));
            ++recorded;return {i,session,s.serial};
        }
        ++dropped;return {};
    }
    bool BeforeSignal(Token token,ID3D12CommandQueue* queue,ID3D12Fence* fence,uint64_t value){
        auto* found=Find(token);if(!found)return false;auto& s=*found;
        s.queue=uint64_t(reinterpret_cast<uintptr_t>(queue));
        s.nativeQueueType=uint32_t(queue->GetDesc().Type);
        const auto expected=s.queueType==nvrhi::CommandQueue::Graphics?D3D12_COMMAND_LIST_TYPE_DIRECT:D3D12_COMMAND_LIST_TYPE_COMPUTE;
        if(s.fence.Get()!=fence||s.id.value!=value||s.nativeQueueType!=uint32_t(expected)){
            Write("signal_identity",s,"mismatch");return false;
        }
        // The caller has submitted the producer list. This query gates CPU
        // access to its resolved timestamp, independently of Signal success.
        device->setEventQuery(s.query,s.queueType);
        UINT64 gpu=0,qpc=0;
        HRESULT hr=queue->GetTimestampFrequency(&s.frequency);
        if(FAILED(hr)||!s.frequency){++calibrationFailures;Write("calibration",s,"frequency_failed",0,0,0,0,0,hr);return true;}
        const auto before=RtrDiagnostics::Now();
        hr=queue->GetClockCalibration(&gpu,&qpc);
        const auto after=RtrDiagnostics::Now();
        if(FAILED(hr))++calibrationFailures;
        Write("calibration",s,SUCCEEDED(hr)?"complete":"failed",gpu,qpc,before,after,0,hr);
        LARGE_INTEGER anchor{};
        const auto anchorBefore=RtrDiagnostics::Now();const bool anchored=QueryPerformanceCounter(&anchor)!=0;
        const auto anchorAfter=RtrDiagnostics::Now();
        Write("clock_anchor",s,anchored?"complete":"failed",0,uint64_t(anchor.QuadPart),anchorBefore,anchorAfter);
        return true;
    }
    void AfterSignal(Token token,uint64_t before,uint64_t after,HRESULT hr){
        auto* s=Find(token);if(!s)return;
        s->signal=hr;s->phase=Phase::Submitted;
        Write("signal_enqueue",*s,SUCCEEDED(hr)?"enqueued":"failed",0,0,before,after,0,hr);
    }
    void Collect(){
        for(uint32_t i=0;i<Capacity;++i){
            auto& s=samples[i];if(s.phase!=Phase::Submitted||!device->pollEventQuery(s.query))continue;
            if(!s.markerReported){
                uint64_t tick=0;std::memcpy(&tick,static_cast<const char*>(mapped)+i*sizeof(tick),sizeof(tick));
                Write("queue_marker",s,tick?"complete":"invalid_timestamp",tick);s.markerReported=true;
            }
            if(SUCCEEDED(s.signal)){
                const auto before=RtrDiagnostics::Now();const auto value=s.fence->GetCompletedValue();const auto after=RtrDiagnostics::Now();
                const bool removed=value==UINT64_MAX,ready=!removed&&value>=s.id.value;
                if(!s.observationReported||ready||removed)
                    Write("fence_observation",s,removed?"device_removed":ready?"ready_observed":"pending",0,0,before,after,value);
                s.observationReported=true;
                if(!ready&&!removed)continue;
            }
            device->resetEventQuery(s.query);s.fence.Reset();s.phase=Phase::Free;++completed;
        }
    }
    void Shutdown(){
        Collect();uint64_t pending=0;
        for(const auto& s:samples)if(s.phase!=Phase::Free){++pending;Write("pending",s,s.phase==Phase::Recorded?"unsubmitted_or_signal_unreached":"shutdown_pending");}
        std::array<char,320> line{};
        std::snprintf(line.data(),line.size(),"# ready_shutdown,recorded=%llu,completed=%llu,pending=%llu,dropped=%llu,calibration_failures=%llu,output_dropped=%llu\n",
            recorded,completed,pending,dropped,calibrationFailures,output.dropped.load(std::memory_order_relaxed));
        output.Write(line.data());
    }
};
}
