#pragma once

#include <directx/d3d12.h>
#include <nvrhi/nvrhi.h>
#include <cstdint>
#include <unordered_map>
#include <vector>
#include "rtxpt_diagnostics.h"

namespace rtr::upstream {

// Sampled image generations are immutable while GPU commands or descriptors own
// them. Reuse the same image only after those references are gone. Within a heap
// the cursor moves forward, so two different resource objects never alias.
class AuthoredTexturePool final {
public:
    void Prepare(nvrhi::IDevice* device) {
        auto* native = static_cast<ID3D12Device*>(device->getNativeObject(nvrhi::ObjectTypes::D3D12_Device));
        D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
        m_supported = native && SUCCEEDED(native->CheckFeatureSupport(
            D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options)))
            && options.ResourceHeapTier >= D3D12_RESOURCE_HEAP_TIER_2;
        if (m_supported) m_current.heap = CreateHeap(device);
    }

    // Only ordinary sampled 2D RGBA images from the authored upload path enter this pool.
    nvrhi::TextureHandle Acquire(nvrhi::IDevice* device, const nvrhi::TextureDesc& desc) {
        const uint64_t layout = uint64_t(desc.width) | (uint64_t(desc.height) << 16)
            | (uint64_t(desc.mipLevels) << 32) | (uint64_t(desc.format) << 40);
        RtrDiagnostics::Scope acquire(RtrDiagnostics::PoolAcquire, 1, 0, 2, 0, layout, 0, RtrDiagnostics::Texture);
        if (m_supported) {
            auto idle = TakeReady(m_current, layout);
            if (!idle) idle = TakeReady(m_previous, layout);
            if (idle) {
                acquire.event[11] |= RtrDiagnostics::CacheHit;
                return idle;
            }
        }
        acquire.event[11] |= RtrDiagnostics::CacheMiss;
        RtrDiagnostics::Scope allocate(RtrDiagnostics::TextureAllocate, 1, 0, 1, 0, layout, 0, RtrDiagnostics::Texture);
        if (m_supported && uint64_t(desc.width) * desc.height * 4 <= MaxPlacedBytes) {
            if (auto placed = Place(device, desc, layout)) {
                allocate.event[11] |= RtrDiagnostics::CacheHit;
                return placed;
            }
        }
        return device->createTexture(desc);
    }

private:
    // Keep only the current and immediately preceding heap eligible for reuse.
    // Older heaps follow the lifetime of their live NVRHI textures and GPU work.
    static constexpr uint64_t HeapBytes = 8 * 1024 * 1024;
    static constexpr uint64_t MaxPlacedBytes = HeapBytes / 4;
    struct Bucket {
        std::vector<nvrhi::TextureHandle> textures;
        size_t next = 0;
    };
    struct Page {
        nvrhi::HeapHandle heap;
        std::unordered_map<uint64_t, Bucket> byLayout;
        uint64_t used = 0;
    };
    bool m_supported = false;
    Page m_current;
    Page m_previous;

    static nvrhi::TextureHandle TakeReady(Page& page, uint64_t layout) {
        const auto found = page.byLayout.find(layout);
        if (found == page.byLayout.end()) return {};
        auto& bucket = found->second;
        for (size_t probe = 0; probe < bucket.textures.size(); ++probe) {
            const auto i = (bucket.next + probe) % bucket.textures.size();
            if (bucket.textures[i]->GetRefCount() == 1) {
                bucket.next = (i + 1) % bucket.textures.size();
                return bucket.textures[i];
            }
        }
        return {};
    }

    static nvrhi::HeapHandle CreateHeap(nvrhi::IDevice* device) {
        RtrDiagnostics::Scope allocate(RtrDiagnostics::HeapAllocate, 1, 0, 1, 0, 0, 0, RtrDiagnostics::Texture, HeapBytes);
        return device->createHeap(nvrhi::HeapDesc().setType(nvrhi::HeapType::DeviceLocal)
            .setCapacity(HeapBytes).setDebugName("Authored sampled textures"));
    }

    nvrhi::TextureHandle Place(nvrhi::IDevice* device, nvrhi::TextureDesc desc, uint64_t layout) {
        auto texture = device->createTexture(desc.setIsVirtual(true));
        if (!texture) return {};
        nvrhi::MemoryRequirements memory;
        {
            RtrDiagnostics::Scope query(RtrDiagnostics::AllocationInfo, 1, 0, 1, 0, layout, 0, RtrDiagnostics::Texture);
            memory = device->getTextureMemoryRequirements(texture);
        }
        if (!memory.size || !memory.alignment || memory.size > MaxPlacedBytes || memory.alignment > HeapBytes) return {};
        const auto align = [a = memory.alignment](uint64_t offset) { return ((offset + a - 1) / a) * a; };
        uint64_t offset = align(m_current.used);
        if (!m_current.heap || offset > HeapBytes - memory.size) {
            auto heap = CreateHeap(device);
            if (!heap) return {};
            m_previous = std::move(m_current);
            m_current = Page{std::move(heap), {}, 0};
            offset = 0;
        }
        RtrDiagnostics::Scope bind(RtrDiagnostics::PlacedBind, 1, 0, 1, 0, layout, 0, RtrDiagnostics::Texture, memory.size);
        if (!device->bindTextureMemory(texture, m_current.heap, offset)) return {};
        m_current.used = offset + memory.size;
        m_current.byLayout[layout].textures.push_back(texture);
        return texture;
    }
};

} // namespace rtr::upstream
