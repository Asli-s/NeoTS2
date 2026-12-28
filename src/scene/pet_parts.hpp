#pragma once

#include "scene/assets.hpp"
#include "scene/newborn_face.hpp"
#include "scene/pet_shape.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include <deque>
#include <optional>
#include <span>

namespace ts2::scene::pet {

// Who a part is made for, as catalog records list it: one age flag, gender flag and species flag.
struct Wearer {
    std::uint32_t age = 0, gender = 0, species = 0;
};

constexpr std::uint32_t kFacePart = 2, kBodyPart = 8, kEarParts = 0x280, kTailParts = 0x3D40;
constexpr std::uint32_t kPlainTail = 0x40;  // the tail of a pet without a tail option
constexpr std::uint32_t kUpEars = 0x80;     // the ears of a dog without an ear option

// A catalog record made for pets: its key and properties.
struct PetRecord {
    scenegraph::Link key;
    std::map<std::string, std::string> properties;
};
// The outfit catalog's pet records of a type, in load order. Read once and kept with the assets.
std::shared_ptr<const std::vector<PetRecord>> petRecords(Assets& assets, std::uint32_t type);

// Every part a pet with these body options (bodyOptionBits) has. A cat's ears are in its face.
std::uint32_t wornParts(std::uint32_t options, std::uint32_t species);
// The part bits of the ears and tail the pet's body options (petbodyoptionN) pick.
std::uint32_t bodyOptionBits(Assets& assets, const std::map<std::string, std::string>& ageData);

// Which of a part's meshes to build: the full one, or the simpler one drawn from afar ("...LOD15").
enum class Detail { Full, Low };

// A part's groups as the builder uses them: positions, normals, vertex ids (element 0x114113C3),
// seam ids (0x114113CD) and vertex colour alpha.
Part partOf(const scenegraph::Mesh& mesh);
// The joint places in a model's (CRES) bone_adjust lists.
Joints jointsOf(std::span<const std::uint8_t> cres);

struct BaseModel {
    Part mesh;
    Joints joints;
    std::vector<std::string> jointOrder;  // the joints as their model (CRES) lists them
    MeshSource source;
};
// A part's base mesh and joint places: the first model record (property set 0x6C93B566) made for the
// wearer whose part bits meet `parts`. The low mesh has no joints. None when there is none.
std::optional<BaseModel> baseModel(Assets& assets, std::uint32_t parts, const Wearer& wearer, Detail detail = Detail::Full);

// The base shapes, modifiers and region masks the sculpt names that the catalog has for a part, and
// the meshes they use.
struct LoadedShapes {
    PartShapes shapes;
    std::deque<Part> meshes;
    std::deque<Joints> joints;
};
LoadedShapes loadShapes(Assets& assets, const Sculpt& sculpt, std::uint32_t part, const Wearer& wearer, Detail detail = Detail::Full);

// A mesh overlay the pet's age data lists: fur cards, a beard or a poodle's puffs (pbdN), or a collar (paccN).
struct Overlay {
    scenegraph::Link record;
    std::uint32_t parts = 0;
    Part mesh;
    MeshSource source;
    Part mask;
    bool takesNormals = false;  // collars keep their own
};
// The overlays of every listed family, each made for parts the pet has and in the colour of its coat's
// first layer, else its lowest. At low detail only the ones whose shape lists a low mesh.
std::vector<Overlay> loadOverlays(Assets& assets, const std::map<std::string, std::string>& ageData, const Wearer& wearer,
                                  Detail detail = Detail::Full);

} // namespace ts2::scene::pet
