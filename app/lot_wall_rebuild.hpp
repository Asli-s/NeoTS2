#pragma once

#include "scene/lot_parts.hpp"
#include "scene/scene.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// What a wall change left for the renderer: meshes drawn again in place, instances changed or added,
// and images changed. New materials, images and meshes are at the scene's end.
struct WallUploads {
    std::vector<std::size_t> meshes;
    std::vector<std::size_t> instances;
    std::vector<int> images;
    // Meshes that only have points changed: which, as each run's first point and count.
    std::map<std::size_t, std::vector<std::pair<std::uint32_t, std::uint32_t>>> points;
};

// True while an instance's object stands, false while it is put aside, none once it is gone for good.
using InstanceStands = std::function<std::optional<bool>(std::size_t instance)>;
// Reuses the lot's materials by name and adds the others, sharing images by key through `sharedImages`.
// Returns each rebuilt material's index in the lot's scene. A material added has its environment cube
// taken along only with `envCubes`.
std::vector<int> takeMaterials(ts2::scene::Scene& lot, const ts2::scene::Scene& rebuilt, const std::vector<std::string>& imageKeys,
                               std::map<std::string, int>& sharedImages, bool envCubes = false);
// Puts the rebuilt instances into the scene in place of the old parts at `slots`, and returns where they
// are. Parts can share a mesh, which is never drawn over while another instance uses it.
std::vector<std::size_t> putParts(ts2::scene::Scene& lot, ts2::scene::Scene& rebuilt, const ts2::scene::Transform& place, const std::vector<int>& materialAt,
                                  const std::vector<std::size_t>& slots, WallUploads& up);
// Puts walls drawn again into the lot's scene in place of the old ones, moving `rebuilt`'s meshes and
// instances out. Doors and windows stay tied to the wall standing where theirs stood. A wall taken out
// with objects tied to it is remembered (LotWalls::gone) until one stands there again.
WallUploads putRebuiltWalls(ts2::scene::Scene& lot, ts2::scene::Scene& rebuilt, const std::vector<std::string>& imageKeys,
                            std::map<std::string, int>& sharedImages, const InstanceStands& stands);
// The name of deep snow on the roofs, which is laid anew rather than drawn again with them.
constexpr const char* kRoofSnow = "roof snow";
// Puts roofs drawn again (see ts2::scene::rebuildLotRoofs) in place of the lot's old ones, or with
// `preview` the roof the Roof tool is drawing in place of its last one.
WallUploads putRebuiltRoofs(ts2::scene::Scene& lot, ts2::scene::Scene& rebuilt, const std::vector<std::string>& imageKeys,
                            std::map<std::string, int>& sharedImages, bool preview);
// The walls remembered as gone with a tied object standing, the only ones a redraw gives cuts back to.
std::vector<ts2::scene::LotWalls::Gone> goneWithObjectsStanding(const ts2::scene::LotWalls& walls, const InstanceStands& stands);
// A wall whose door or window no longer stands loses its cut. While the object is only put aside, the
// wall is remembered with its cut to get it back later.
void forgetCutsOfObjectsAway(ts2::scene::Scene& lot, const InstanceStands& stands);

} // namespace app
