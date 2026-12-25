#pragma once

namespace nvrhi { class ICommandList; }

namespace rtr::upstream {

// Poll a closed D3D12 list on its owner thread and release idle upload pages.
void TrimCompletedUploads(nvrhi::ICommandList* commands);

} // namespace rtr::upstream
