#include "rtxpt_d3d12_upload_maintenance.h"
#include <limits>

namespace nvrhi::d3d12 {

void UploadManager::trimCompletedUploads()
{
    constexpr uint64_t MiB = 1024 * 1024;
    constexpr uint64_t IdleSubmissions = 120;
    constexpr uint64_t ReleaseBytesPerPass = 32 * MiB;
    constexpr unsigned ReleasePagesPerPass = 64;

    if (m_IsScratchBuffer || m_ChunkPool.empty())
        return;
    const uint64_t completed = m_Queue->updateLastCompletedInstance();
    if (completed < IdleSubmissions || completed == std::numeric_limits<uint64_t>::max())
        return;

    const uint64_t idleThrough = completed - IdleSubmissions;
    uint64_t warmBytesLeft = std::max<uint64_t>(16 * MiB, 8 * m_DefaultChunkSize);
    uint64_t releasedBytes = 0;
    unsigned releasedPages = 0;
    for (auto it = m_ChunkPool.begin(); it != m_ChunkPool.end();)
    {
        const auto& chunk = *it;
        if (!VersionGetSubmitted(chunk->version) || VersionGetInstance(chunk->version) > idleThrough)
        {
            ++it;
            continue;
        }
        if (chunk->bufferSize <= warmBytesLeft)
        {
            warmBytesLeft -= chunk->bufferSize;
            ++it;
            continue;
        }

        // Keep upload capacity uncapped during recording. Limit driver releases
        // per pass, allowing one large dedicated allocation to make progress.
        releasedBytes += chunk->bufferSize;
        it = m_ChunkPool.erase(it);
        if (++releasedPages == ReleasePagesPerPass || releasedBytes >= ReleaseBytesPerPass)
            break;
    }
}

void CommandList::trimCompletedUploads()
{
    if (m_RecordingVersion == 0)
        m_UploadManager.trimCompletedUploads();
}

} // namespace nvrhi::d3d12

void rtr::upstream::TrimCompletedUploads(nvrhi::ICommandList* commands)
{
    if (!commands)
        return;
    auto* native = static_cast<nvrhi::d3d12::CommandList*>(
        commands->getNativeObject(nvrhi::ObjectTypes::Nvrhi_D3D12_CommandList));
    if (native)
        native->trimCompletedUploads();
}
