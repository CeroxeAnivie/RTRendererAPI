#pragma once

#include <directx/d3d12.h>
#include <nvrhi/nvrhi.h>
#include <chrono>
#include <future>
#include "rtxpt_diagnostics.h"

namespace rtr::upstream {

// Overflow geometry needs independent resource states across async queues. Pack
// those resource objects into disjoint heap ranges. NVRHI retains the heap for
// every live buffer, including references in command lists after a page rolls.
class GeometryOverflowHeap final {
public:
    void Prepare(nvrhi::IDevice* device) {
        auto* native = static_cast<ID3D12Device*>(device->getNativeObject(nvrhi::ObjectTypes::D3D12_Device));
        D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
        m_enabled = native && SUCCEEDED(native->CheckFeatureSupport(
            D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options)))
            && options.ResourceHeapTier >= D3D12_RESOURCE_HEAP_TIER_2;
        if (m_enabled && !m_next.valid()) Prefetch(device);
    }

    nvrhi::BufferHandle Place(nvrhi::IDevice* device, nvrhi::BufferDesc desc) {
        if (!m_enabled || desc.byteSize > PageBytes / 4) return {};
        auto buffer = device->createBuffer(desc.setIsVirtual(true));
        if (!buffer) return {};
        const auto memory = device->getBufferMemoryRequirements(buffer);
        if (!memory.size || !memory.alignment || memory.size > PageBytes / 4 || memory.alignment > PageBytes) return {};
        uint64_t offset = (m_used + memory.alignment - 1) / memory.alignment * memory.alignment;
        if (!m_heap || offset > PageBytes - memory.size) {
            const bool ready = m_next.valid() && m_next.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
            RtrDiagnostics::Scope acquire(RtrDiagnostics::PoolAcquire,
                1, 0, 1, 0, 0, 0, RtrDiagnostics::Topology, PageBytes);
            // On a burst, use the caller's independently backed resource for this
            // allocation. Keep the outstanding page for the next request. Waiting
            // for a background heap here serializes all remaining scene uploads.
            if (!ready) {
                acquire.event[11] |= RtrDiagnostics::CacheMiss;
                if (!m_next.valid()) Prefetch(device);
                return {};
            }
            auto next = m_next.get();
            Prefetch(device);
            acquire.event[11] |= next ? RtrDiagnostics::CacheHit : RtrDiagnostics::CacheMiss;
            if (!next) return {};
            m_heap = std::move(next);
            m_used = offset = 0;
        }
        RtrDiagnostics::Scope bind(RtrDiagnostics::PlacedBind, 1, 0, 1, 0, 0, 0, RtrDiagnostics::Topology, memory.size);
        if (!device->bindBufferMemory(buffer, m_heap, offset)) return {};
        m_used = offset + memory.size;
        return buffer;
    }

private:
    static constexpr uint64_t PageBytes = 4 * 1024 * 1024;
    static nvrhi::HeapHandle Allocate(nvrhi::IDevice* device) {
        return device->createHeap(nvrhi::HeapDesc().setType(nvrhi::HeapType::DeviceLocal)
            .setCapacity(PageBytes).setDebugName("Direct geometry overflow"));
    }
    void Prefetch(nvrhi::IDevice* device) {
        try {
            m_next = std::async(std::launch::async, [owner = nvrhi::DeviceHandle(device)] { return Allocate(owner); });
        } catch (const std::system_error&) {
            // The current request can use committed storage. Retry prefetch on demand.
        }
    }
    nvrhi::HeapHandle m_heap;
    std::future<nvrhi::HeapHandle> m_next;
    uint64_t m_used = 0;
    bool m_enabled = false;
};

} // namespace rtr::upstream
