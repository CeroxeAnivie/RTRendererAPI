#pragma once
#include <memory>
#include <cstdint>
#include <vector>

namespace donut::engine {class MeshInstance;struct MeshInfo;}

// Produced by the adapter's existing native-table reconciliation, independently
// of diagnostics. The original graph remains the sole dense-index authority.
struct RtrSceneRowChanges {
    std::vector<std::shared_ptr<donut::engine::MeshInfo>> meshes;
    std::vector<std::shared_ptr<donut::engine::MeshInstance>> instances;
    // Pose/current mesh inputs for direct TLAS translation, separate from
    // owner/index changes consumed by receiver metadata.
    std::vector<std::shared_ptr<donut::engine::MeshInstance>> tlasInstances;
    // Physical inputs to the world-space medium bounds, by leaf identity:
    // new/rebound leaf, current pose, or in-place edits to local bounds.
    // A dense slot or BLAS address change alone leaves these inputs intact.
    std::vector<std::shared_ptr<donut::engine::MeshInstance>> boundsInstances;
    uint64_t revision=0;
    bool snapshot=false,prepared=false;
    // Native table reallocation triggers a directional-bounds snapshot. It
    // still records changed TLAS descriptors against the retained row journal.
    bool spatialSnapshot=false;
    bool RequiresSpatialSnapshot()const{return snapshot||spatialSnapshot;}
    void Clear(){meshes.clear();instances.clear();tlasInstances.clear();boundsInstances.clear();snapshot=false;prepared=false;spatialSnapshot=false;}
};
