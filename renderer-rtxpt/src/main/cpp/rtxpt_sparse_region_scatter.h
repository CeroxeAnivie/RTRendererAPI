#pragma once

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
        if (pipeline) return;
        nvrhi::BindingLayoutDesc desc;
        desc.visibility = nvrhi::ShaderType::Compute;
        desc.bindings = {nvrhi::BindingLayoutItem::PushConstants(0,4),
            nvrhi::BindingLayoutItem::StructuredBuffer_SRV(0), nvrhi::BindingLayoutItem::StructuredBuffer_UAV(0)};
        layout = device->createBindingLayout(desc);
        nvrhi::ComputePipelineDesc pso;
        pso.CS = factory.CreateShader("app/ProcessingPasses/RtrSparseRegionScatter.hlsl", "main", nullptr, nvrhi::ShaderType::Compute);
        if (!layout || !pso.CS) throw std::runtime_error("Sparse light scatter shader or layout unavailable");
        pso.bindingLayouts = {layout};
        pipeline = device->createComputePipeline(pso);
        if (!pipeline) throw std::runtime_error("Could not create sparse light scatter pipeline");
    }

    bool Record(nvrhi::IDevice* device, nvrhi::ICommandList* command, nvrhi::IBuffer* target,
            uint32_t base, const RtrSparseRegions& regions) {
        const auto& rows = regions.dirtyNodes;
        if (rows.size() < MinScatteredRows) return false;
        const auto [first, last] = std::minmax_element(rows.begin(), rows.end());
        if (size_t(*last) - *first + 1 <= rows.size() * 2) return false;
        if (!packets) {
            nvrhi::BufferDesc desc;
            desc.byteSize = BatchSize * sizeof(Update);
            desc.structStride = sizeof(Update);
            desc.initialState = nvrhi::ResourceStates::ShaderResource;
            desc.keepInitialState = true;
            desc.debugName = "Sparse light region changes";
            packets = device->createBuffer(desc);
            if (!packets) throw std::runtime_error("Could not allocate sparse light change buffer");
        }
        if (boundTarget != target) {
            nvrhi::BindingSetDesc desc;
            desc.bindings = {nvrhi::BindingSetItem::PushConstants(0,4),
                nvrhi::BindingSetItem::StructuredBuffer_SRV(0,packets), nvrhi::BindingSetItem::StructuredBuffer_UAV(0,target)};
            bindings = device->createBindingSet(desc,layout);
            if (!bindings) throw std::runtime_error("Could not bind sparse light change buffer");
            boundTarget = target;
        }
        for (size_t start = 0; start < rows.size(); start += BatchSize) {
            const auto count = uint32_t(std::min(BatchSize, rows.size()-start));
            staging.resize(count);
            for (uint32_t i = 0; i < count; ++i) {
                const uint32_t row = rows[start+i];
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
        }
        return true;
    }
};
