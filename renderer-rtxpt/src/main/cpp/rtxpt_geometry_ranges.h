#pragma once

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

namespace rtr::upstream {
class GeometryRanges final {
public:
    static constexpr uint32_t Granularity = 4 * 1024;

    struct Range {
        uint32_t first = 0;
        uint32_t count = 0;

        uint64_t ByteOffset() const { return uint64_t(first) * Granularity; }
    };

    explicit GeometryRanges(uint32_t pageBytes) {
        assert(pageBytes && pageBytes % Granularity == 0);
        const auto blocks = pageBytes / Granularity;
        // Free runs are disjoint and separated by at least one allocated block.
        // Retirement must be able to return a range without allocating memory.
        m_free.reserve((blocks + 1) / 2);
        m_free.push_back({0, blocks});
        m_largestCandidate = blocks;
    }

    std::optional<Range> Acquire(uint32_t bytes) {
        assert(bytes);
        const uint32_t blocks = 1 + (bytes - 1) / Granularity;
        const std::lock_guard lock(m_mutex);
        if (blocks > m_largestCandidate) return {};
        uint32_t largest = 0;
        for (auto it = m_free.begin(); it != m_free.end(); ++it) {
            if (it->count < blocks) {
                largest = std::max(largest, it->count);
                continue;
            }
            const Range result{it->first, blocks};
            it->first += blocks;
            it->count -= blocks;
            if (!it->count) m_free.erase(it);
            return result;
        }
        m_largestCandidate = largest;
        return {};
    }

    void Release(Range range) noexcept {
        const std::lock_guard lock(m_mutex);
        auto next = std::lower_bound(m_free.begin(), m_free.end(), range.first,
            [](Range free, uint32_t first) { return free.first < first; });
        if (next != m_free.end() && range.first + range.count == next->first) {
            range.count += next->count;
            next = m_free.erase(next);
        }
        if (next != m_free.begin()) {
            auto& previous = *(next - 1);
            if (previous.first + previous.count == range.first) {
                previous.count += range.count;
                m_largestCandidate = std::max(m_largestCandidate, previous.count);
                return;
            }
        }
        m_free.insert(next, range);
        m_largestCandidate = std::max(m_largestCandidate, range.count);
    }

private:
    std::mutex m_mutex;
    std::vector<Range> m_free;
    uint32_t m_largestCandidate = 0;
};
}
