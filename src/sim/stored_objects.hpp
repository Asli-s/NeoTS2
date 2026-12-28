#pragma once

#include "content/lot_pictures.hpp"
#include "formats/cobject.hpp"
#include "formats/object_archive.hpp"
#include "sim/world.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ts2::sim {

class CodeSource;

// The materials (the scene record's, then the ones chosen for the object, as the game sets them) and
// the shapes an archive keeps of an object's model.
[[nodiscard]] std::vector<MaterialChange> storedMaterials(const archive::Object& archived);
[[nodiscard]] std::vector<cobject::SavedBlend> storedShapes(const cobject::ObjectPart& scene);

// The script data tables an archive keeps of an object, such as its own name and price.
[[nodiscard]] std::vector<archive::NamedValues> storedTables(const DataTables& tables);
[[nodiscard]] DataTables tablesOf(const std::vector<archive::NamedValues>& stored);

struct StoredPicture {
    content::LotPicture picture;
    bool ofLot = false;
};
[[nodiscard]] std::vector<StoredPicture> storedPictures(const World& world, const archive::Record& record, std::uint32_t archive,
                                                        std::int16_t owner);

// `sim` is attribute 1, the neighbor id of the Sim an urnstone is for.
struct StoredName {
    std::string own;
    std::int16_t sim = 0;
};
[[nodiscard]] StoredName storedName(const World& world, std::uint32_t archive, std::int16_t owner);

[[nodiscard]] std::vector<std::uint32_t> archivedGuids(const World& world, std::uint32_t archive, std::int16_t owner);

// How an object put away in an inventory looks: what its archive keeps of its model.
struct StoredObject {
    std::uint32_t guid = 0;
    std::int16_t id = 0;                // the id it had when it was put away
    std::optional<std::size_t> holder;  // the object of the same archive it is in, at slot `slot`
    std::size_t slot = 0;
    std::string model;  // as the scene draws it, empty for none
    std::vector<MaterialChange> materials;  // by mesh group
    std::vector<cobject::SavedBlend> shapes;
    std::vector<std::int16_t> semiAttributes;
    bool fromLot = false;  // put away since the last save, so `animation` can have changed `shapes`
    std::optional<PlayingAnimation> animation;
    std::vector<StoredPicture> pictures;
};

[[nodiscard]] std::vector<StoredObject> storedObjects(const World& world, CodeSource& code, std::uint32_t archive, std::int16_t owner);

} // namespace ts2::sim
