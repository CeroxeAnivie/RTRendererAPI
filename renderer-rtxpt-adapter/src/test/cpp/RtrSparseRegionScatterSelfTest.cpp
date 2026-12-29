// CPU-only regression: exercise the production recorder without a GPU or prewarm.
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace rtr { using LightTreeNode = std::array<uint32_t, 16>; }
struct RtrSparseRegions {
    std::vector<uint32_t> dirtyNodes;
    std::vector<rtr::LightTreeNode> packed;
};
namespace nvrhi {
    struct IBuffer {};
    using BufferHandle = IBuffer*;
    using BindingLayoutHandle = int;
    using ComputePipelineHandle = int;
    using BindingSetHandle = int;
    enum class ShaderType { Compute };
    enum class ResourceStates { ShaderResource };
    struct BindingLayoutItem {
        static int PushConstants(int,int) { return 1; }
        static int StructuredBuffer_SRV(int,IBuffer* = nullptr) { return 2; }
        static int StructuredBuffer_UAV(int,IBuffer* = nullptr) { return 3; }
    };
    using BindingSetItem = BindingLayoutItem;
    struct BindingSetDesc { std::vector<int> bindings; };
    struct BindingLayoutDesc : BindingSetDesc { ShaderType visibility; };
    struct ComputePipelineDesc { int CS; std::vector<int> bindingLayouts; };
    struct BufferDesc { size_t byteSize, structStride; ResourceStates initialState; bool keepInitialState; const char* debugName; };
    struct ComputeState : BindingSetDesc { int pipeline; };
    struct IDevice {
        IBuffer packets;
        int layouts = 0, pipelines = 0, sets = 0;
        bool failPipeline = false;
        int createBindingLayout(const BindingLayoutDesc&) { return ++layouts; }
        int createComputePipeline(const ComputePipelineDesc& desc) {
            assert(desc.CS && desc.bindingLayouts.at(0) == layouts);
            return failPipeline ? 0 : ++pipelines;
        }
        IBuffer* createBuffer(const BufferDesc&) { return &packets; }
        int createBindingSet(const BindingSetDesc&, int layout) {
            if (!layout || layout != layouts || !pipelines) throw std::logic_error("binding before scatter preparation");
            return ++sets;
        }
    };
    struct ICommandList {
        unsigned dispatches = 0;
        void writeBuffer(IBuffer*, const void*, size_t) {}
        void setComputeState(const ComputeState& state) { assert(state.pipeline && state.bindings.at(0)); }
        void setPushConstants(const void*, size_t) {}
        void dispatch(unsigned x, unsigned y, unsigned z) { assert(x == 8 && y == 1 && z == 1); ++dispatches; }
    };
}
namespace donut::engine {
    struct ShaderFactory { int CreateShader(const char*,const char*,void*,nvrhi::ShaderType) { return 1; } };
}
#include "../../main/cpp/rtxpt_sparse_region_scatter.h"

int main() {
    nvrhi::IDevice device;
    nvrhi::ICommandList command;
    nvrhi::IBuffer target, replacement;
    donut::engine::ShaderFactory factory;
    RtrSparseRegionScatter scatter{};
    RtrSparseRegions regions;
    regions.packed.resize(1536);
    auto record = [&](nvrhi::IBuffer* dst) { return scatter.Record(&device, &command, dst, 128, regions, factory); };
    for (unsigned i = 0; i < 511; ++i) regions.dirtyNodes.push_back(i * 3);
    assert(!record(&target));
    regions.dirtyNodes.push_back(1533);
    for (unsigned i = 0; i < 512; ++i) regions.dirtyNodes[i] = i;
    assert(!record(&target) && device.layouts == 0);
    for (unsigned i = 0; i < 512; ++i) regions.dirtyNodes[i] = i * 3;
    assert(record(&target));
    assert(record(&target) && record(&replacement));
    assert(device.layouts == 1 && device.pipelines == 1 && device.sets == 2 && command.dispatches == 3);
    nvrhi::IDevice failing;
    failing.failPipeline = true;
    RtrSparseRegionScatter retry{};
    try {
        retry.Record(&failing, &command, &target, 128, regions, factory);
        return 1;
    } catch (const std::runtime_error&) {
        assert(failing.sets == 0 && command.dispatches == 3);
    }
    failing.failPipeline = false;
    assert(retry.Record(&failing, &command, &target, 128, regions, factory));
    assert(failing.sets == 1 && command.dispatches == 4);
}
