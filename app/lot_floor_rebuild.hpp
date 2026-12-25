#pragma once

#include "lot_wall_rebuild.hpp"
#include "scene/scene.hpp"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace app {

// Puts floors drawn again (see ts2::scene::rebuildLotFloors) into the lot's scene. Each part takes over
// the mesh of the one it replaces, and parts no longer drawn draw nothing. With `levels`, only those
// grid levels were drawn again. Returns what the renderer must take.
WallUploads putRebuiltFloors(ts2::scene::Scene& lot, ts2::scene::Scene& rebuilt, const std::vector<std::string>& imageKeys,
                             std::map<std::string, int>& sharedImages, const std::set<std::int32_t>& levels = {});

// Puts pool water drawn again (see ts2::scene::rebuildLotPools) into the lot's scene in place of the
// old. Once the last pool is gone it draws nothing.
WallUploads putRebuiltPools(ts2::scene::Scene& lot, ts2::scene::Scene& rebuilt, const std::vector<std::string>& imageKeys,
                            std::map<std::string, int>& sharedImages);

// Puts ground and pond water drawn again (see ts2::scene::rebuildLotGround) into the lot's scene in place
// of the old ones. Pond water comes in where the lot had none, and draws nothing where its last pond went.
WallUploads putRebuiltGround(ts2::scene::Scene& lot, ts2::scene::Scene& rebuilt, const std::vector<std::string>& imageKeys,
                             std::map<std::string, int>& sharedImages);

} // namespace app
