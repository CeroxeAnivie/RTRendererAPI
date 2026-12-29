#pragma once
#include "rtxpt_world_fault_trace.h"

// Regional rows have one writer per published batch. Send the exact 64-byte
// records to a compute pass when sorting and copying gaps would amplify traffic.
class RtrSparseRegionScatter {
    static constexpr size_t BatchSize = 8192;
    static constexpr size_t MinScatteredRows = 512;
    struct Update { uint32_t row; std::array<uint32_t,16> value; };
    static_assert(sizeof(Update) == 68 && sizeof(rtr::LightTreeNode) == 64);
    nvrhi::BindingLayoutHandle layout;
    nvrhi::ComputePipelineHandle pipeline;
    nvrhi::BufferHandle packets;
    nvrhi::BindingSetHandle bindings;
    nvrhi::IBuffer* boundTarget = nullptr;
    std::vector<Update> staging;

public:
    void Prepare(nvrhi::IDevice* device, donut::engine::ShaderFactory& factory) {
        RTR_WORLD_LOG("scatter.prepare","device=%p layout=%d pipeline=%d",static_cast<void*>(device),int(bool(layout)),int(bool(pipeline)));
        if (pipeline && layout) return;
        RtrWorldFault::Scope creation("scatter.create");
        nvrhi::BindingLayoutDesc desc;
        desc.visibility = nvrhi::ShaderType::Compute;
        desc.bindings = {nvrhi::BindingLayoutItem::PushConstants(0,4),
            nvrhi::BindingLayoutItem::StructuredBuffer_SRV(0), nvrhi::BindingLayoutItem::StructuredBuffer_UAV(0)};
        layout = device->createBindingLayout(desc);
        RTR_WORLD_LOG("scatter.layout","valid=%d shader=RtrSparseRegionScatter",int(bool(layout)));
        nvrhi::ComputePipelineDesc pso;
        pso.CS = factory.CreateShader("app/ProcessingPasses/RtrSparseRegionScatter.hlsl", "main", nullptr, nvrhi::ShaderType::Compute);
        RTR_WORLD_LOG("scatter.shader","valid=%d",int(bool(pso.CS)));
        if (!layout || !pso.CS) throw std::runtime_error("Sparse light scatter shader or layout unavailable");
        pso.bindingLayouts = {layout};
        pipeline = device->createComputePipeline(pso);
        RTR_WORLD_LOG("scatter.pipeline","valid=%d",int(bool(pipeline)));
        if (!pipeline) throw std::runtime_error("Could not create sparse light scatter pipeline");
    }

    bool Record(nvrhi::IDevice* device, nvrhi::ICommandList* command, nvrhi::IBuffer* target,
            uint32_t base, const RtrSparseRegions& regions, donut::engine::ShaderFactory& factory) {
        const auto& rows = regions.dirtyNodes;
        RTR_WORLD_LOG("scatter.select","rows=%zu threshold=%zu base=%u target=%p prior=%p packets=%d bindings=%d",rows.size(),MinScatteredRows,base,
            static_cast<void*>(target),static_cast<void*>(boundTarget),int(bool(packets)),int(bool(bindings)));
        if (rows.size() < MinScatteredRows) return false;
        const auto [first, last] = std::minmax_element(rows.begin(), rows.end());
        RTR_WORLD_LOG("scatter.span","first=%u last=%u span=%zu denseLimit=%zu",unsigned(*first),unsigned(*last),size_t(*last)-*first+1,rows.size()*2);
        if (size_t(*last) - *first + 1 <= rows.size() * 2) return false;
        // World frames can reach the first scattered update without any channel prewarm.
        Prepare(device, factory);
        if (!packets) {
            nvrhi::BufferDesc desc;
            desc.byteSize = BatchSize * sizeof(Update);
            desc.structStride = sizeof(Update);
            desc.initialState = nvrhi::ResourceStates::ShaderResource;
            desc.keepInitialState = true;
            desc.debugName = "Sparse light region changes";
            packets = device->createBuffer(desc);
            RTR_WORLD_LOG("scatter.packets","bytes=%zu stride=%zu valid=%d",size_t(desc.byteSize),size_t(desc.structStride),int(bool(packets)));
            if (!packets) throw std::runtime_error("Could not allocate sparse light change buffer");
        }
        if (boundTarget != target) {
            nvrhi::BindingSetDesc desc;
            desc.bindings = {nvrhi::BindingSetItem::PushConstants(0,4),
                nvrhi::BindingSetItem::StructuredBuffer_SRV(0,packets), nvrhi::BindingSetItem::StructuredBuffer_UAV(0,target)};
            RTR_WORLD_LOG("scatter.bind","edge=begin target=%p layout=%d pipeline=%d packets=%d",static_cast<void*>(target),int(bool(layout)),int(bool(pipeline)),int(bool(packets)));
            bindings = device->createBindingSet(desc,layout);
            RTR_WORLD_LOG("scatter.bind","edge=end valid=%d",int(bool(bindings)));
            if (!bindings) throw std::runtime_error("Could not bind sparse light change buffer");
            boundTarget = target;
        }
        for (size_t start = 0; start < rows.size(); start += BatchSize) {
            const auto count = uint32_t(std::min(BatchSize, rows.size()-start));
            RTR_WORLD_LOG("scatter.batch","start=%zu count=%u bytes=%zu groups=%u",start,count,count*sizeof(Update),(count+63)/64);
            staging.resize(count);
            for (uint32_t i = 0; i < count; ++i) {
                const uint32_t row = rows[start+i];
                if(RtrWorldFault::Level()==2)RtrWorldFault::Log("scatter.row","index=%zu row=%u dst=%llu packed=%zu",start+i,row,RtrWorldFault::U64(base)+row,regions.packed.size());
                staging[i].row = base + row;
                std::memcpy(staging[i].value.data(), &regions.packed[row], sizeof(staging[i].value));
            }
            command->writeBuffer(packets,staging.data(),count*sizeof(Update));
            nvrhi::ComputeState state;
            state.pipeline = pipeline;
            state.bindings = {bindings};
            command->setComputeState(state);
            command->setPushConstants(&count,sizeof(count));
            command->dispatch((count+63)/64,1,1);
            RTR_WORLD_LOG("scatter.recorded","start=%zu count=%u",start,count);
        }
        return true;
    }
};
