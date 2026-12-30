// One small compute-only dispatch per layout. No world, swap chain or timers.
#include <windows.h>
#include <wrl/client.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <vector>
#include "../renderer-rtxpt-adapter/src/main/cpp/rtxpt_world_pages.h"
using Microsoft::WRL::ComPtr;
static void check(HRESULT hr){if(FAILED(hr)){std::fprintf(stderr,"HRESULT %08x\n",unsigned(hr));throw std::runtime_error("D3D12 call failed");}}
int main(int argc,char** argv)try{
    if(argc<4||(argc-4)%3)throw std::runtime_error("expected grid, tile16, tile32 and optional page triplets");
    for(auto text:{"16:16:64:128:7","32:16:128:64:0","64:64:256:256:15"}){
        auto page=RtrWorldPages::Parse(text);
        if(uint32_t(float(page.Shape()))!=page.Shape()||!page.Bytes(2560,1494)||page.Bytes(16384,16384))throw std::runtime_error("page layout");
    }
    for(auto text:{"0:16:64:64:7","32:32:32:64:7","64:64:64:64:16","32:64:128:256:1x"}){
        try{RtrWorldPages::Parse(text);throw std::runtime_error("accepted invalid layout");}catch(const std::invalid_argument&){}
    }
    ComPtr<IDXGIFactory6> factory;check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    ComPtr<IDXGIAdapter1> adapter;check(factory->EnumAdapterByGpuPreference(0,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 desc{};check(adapter->GetDesc1(&desc));
    std::printf("D3D12 adapter %04x:%04x\n",desc.VendorId,desc.DeviceId);
    ComPtr<ID3D12Device> dev;check(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&dev)));
    D3D12_COMMAND_QUEUE_DESC qd{};qd.Type=D3D12_COMMAND_LIST_TYPE_COMPUTE;
    ComPtr<ID3D12CommandQueue> queue;check(dev->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue)));
    D3D12_ROOT_PARAMETER param{};param.ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
    D3D12_ROOT_SIGNATURE_DESC rd{};rd.NumParameters=1;rd.pParameters=&param;
    ComPtr<ID3DBlob> root;check(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&root,nullptr));
    ComPtr<ID3D12RootSignature> sig;check(dev->CreateRootSignature(0,root->GetBufferPointer(),root->GetBufferSize(),IID_PPV_ARGS(&sig)));
    constexpr unsigned groups=65,stride=1032,bytes=groups*stride*4;
    auto buffer=[&](D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES initial){
        D3D12_HEAP_PROPERTIES hp{};hp.Type=type;hp.CreationNodeMask=hp.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC d{};d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;d.Width=bytes;d.Height=d.DepthOrArraySize=d.MipLevels=1;
        d.SampleDesc.Count=1;d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if(type==D3D12_HEAP_TYPE_DEFAULT)d.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        ComPtr<ID3D12Resource> res;check(dev->CreateCommittedResource(&hp,D3D12_HEAP_FLAG_NONE,&d,initial,nullptr,IID_PPV_ARGS(&res)));return res;
    };
    auto zero=buffer(D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    void* mapped=nullptr;check(zero->Map(0,nullptr,&mapped));memset(mapped,0,bytes);
    auto init=static_cast<uint32_t*>(mapped);init[17]=init[18]=init[21]=init[22]=1;zero->Unmap(0,nullptr);
    for(int index=1;index<argc;index+=index<4?1:3){
        unsigned cap=index==1?128:index==2?256:1024;
        std::ifstream stream(argv[index],std::ios::binary);if(!stream)throw std::runtime_error("missing DXIL");
        std::vector<char> dxil((std::istreambuf_iterator<char>(stream)),{});
        D3D12_COMPUTE_PIPELINE_STATE_DESC pd{};pd.pRootSignature=sig.Get();pd.CS={dxil.data(),dxil.size()};
        ComPtr<ID3D12PipelineState> pso;check(dev->CreateComputePipelineState(&pd,IID_PPV_ARGS(&pso)));
        ComPtr<ID3D12CommandAllocator> alloc;check(dev->CreateCommandAllocator(qd.Type,IID_PPV_ARGS(&alloc)));
        ComPtr<ID3D12GraphicsCommandList> cmd;check(dev->CreateCommandList(0,qd.Type,alloc.Get(),pso.Get(),IID_PPV_ARGS(&cmd)));
        auto gpu=buffer(D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);
        auto cpu=buffer(D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
        cmd->CopyBufferRegion(gpu.Get(),0,zero.Get(),0,bytes);
        D3D12_RESOURCE_BARRIER b{};b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={gpu.Get(),0,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_UNORDERED_ACCESS};cmd->ResourceBarrier(1,&b);
        cmd->SetComputeRootSignature(sig.Get());cmd->SetComputeRootUnorderedAccessView(0,gpu->GetGPUVirtualAddress());cmd->Dispatch(groups,1,1);
        ComPtr<ID3D12Resource> args;ComPtr<ID3D12CommandSignature> dispatch;
        ComPtr<ID3D12PipelineState> workers[2];
        if(index>=4){
            args=buffer(D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COPY_DEST);
            b.Transition={gpu.Get(),0,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};cmd->ResourceBarrier(1,&b);
            cmd->CopyBufferRegion(args.Get(),0,gpu.Get(),64,32);
            b.Transition={args.Get(),0,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT};cmd->ResourceBarrier(1,&b);
            b.Transition={gpu.Get(),0,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS};cmd->ResourceBarrier(1,&b);
            D3D12_INDIRECT_ARGUMENT_DESC op{};op.Type=D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
            D3D12_COMMAND_SIGNATURE_DESC sd{};sd.ByteStride=12;sd.NumArgumentDescs=1;sd.pArgumentDescs=&op;
            check(dev->CreateCommandSignature(&sd,nullptr,IID_PPV_ARGS(&dispatch)));
            for(int k=0;k<2;k++){
                std::ifstream file(argv[index+1+k],std::ios::binary);std::vector<char> body((std::istreambuf_iterator<char>(file)),{});
                pd.CS={body.data(),body.size()};check(dev->CreateComputePipelineState(&pd,IID_PPV_ARGS(&workers[k])));
                cmd->SetPipelineState(workers[k].Get());cmd->ExecuteIndirect(dispatch.Get(),1,args.Get(),16*k,nullptr,0);
            }
        }
        b.Transition={gpu.Get(),0,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE};cmd->ResourceBarrier(1,&b);
        cmd->CopyBufferRegion(cpu.Get(),0,gpu.Get(),0,bytes);check(cmd->Close());ID3D12CommandList* lists[]={cmd.Get()};queue->ExecuteCommandLists(1,lists);
        ComPtr<ID3D12Fence> fence;check(dev->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));check(queue->Signal(fence.Get(),1));
        HANDLE done=CreateEventW(nullptr,FALSE,FALSE,nullptr);if(!done)throw std::runtime_error("event creation");
        check(fence->SetEventOnCompletion(1,done));auto wait=WaitForSingleObject(done,30000);CloseHandle(done);
        if(wait!=WAIT_OBJECT_0)throw std::runtime_error("GPU readback timeout");check(dev->GetDeviceRemovedReason());
        check(cpu->Map(0,nullptr,&mapped));unsigned total=0;
        if(index>=4){
            auto data=static_cast<const uint32_t*>(mapped);
            if(data[0])throw std::runtime_error("out of viewport ticket");
            for(unsigned y=0;y<53;y++)for(unsigned x=0;x<69;x++){
                unsigned bin=x<32?0:y<16?15:(13*x+y)%16;
                if(data[40000+x+y*69]!=(x<16?0:1+32*unsigned(bin>=14)+2*bin))throw std::runtime_error("page output mismatch");
            }
            cpu->Unmap(0,nullptr);std::printf("PASS %s indirect pages; 3657 pixels\n",argv[index]);continue;
        }
        for(unsigned t=0;t<groups;t++){
            auto r=static_cast<const uint32_t*>(mapped)+t*stride;
            if(r[1026]!=0x57564231||r[0]>cap||r[1025]){std::fprintf(stderr,"group=%u failures=%u\n",t,r[1025]);throw std::runtime_error("missing output or invalid occlusion");}
            std::vector<unsigned> seen(cap);unsigned last=0;
            for(unsigned i=0;i<r[0];i++){
                unsigned j=r[i+1],bin=(j*11+t)%16;
                if(j>=cap||seen[j]++||bin<last)throw std::runtime_error("ticket order/duplication");last=bin;
            }
            for(unsigned j=0;j<cap;j++)if(seen[j]!=unsigned((j*37+t*13)%64<t))throw std::runtime_error("ticket dropped/forged");
            total+=r[0];
        }
        cpu->Unmap(0,nullptr);std::printf("PASS capacity=%u groups=%u tickets=%u; beam and segment guards OK\n",cap,groups,total);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
