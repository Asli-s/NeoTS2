#include "sim/custom_use.hpp"

#include "content/recolour_catalog.hpp"
#include "formats/objd.hpp"
#include "sim/code_source.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <cctype>
#include <limits>
#include <set>
#include <string>

namespace ts2::sim {

namespace {

constexpr std::size_t kGlobalSimObject = 0x2A;
constexpr std::int16_t kBeforeFirst = std::numeric_limits<std::int16_t>::min();

// Lowercase, a model's without its "_cres" ending.
std::string bare(std::string name) {
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return name.ends_with("_cres") ? name.substr(0, name.size() - 5) : name;
}

} // namespace

bool typeOnLot(const World& world, CodeSource& code, std::uint32_t guid) {
    const ObjectType* type = code.objectType(guid);
    if (type == nullptr) {
        return false;
    }
    std::set<std::uint32_t> guids;
    const auto add = [&](const ObjectType& t) {
        if (t.definition.field(kGlobalSimObject) == 0) {
            guids.insert(t.definition.guid());
        }
    };
    add(*type);
    const ObjectType* master = type->definition.isMultiTileMaster() ? type : code.multiTileMaster(*type);
    if (master != nullptr) {
        add(*master);
        for (const ObjectType* part : code.multiTileParts(*master)) {
            add(*part);
        }
    }
    return world.nextAfter(kBeforeFirst, [&](const SimObject& o) { return !o.removing && guids.contains(o.definition.guid()); }) != nullptr;
}

bool recolourOnLot(const World& world, const content::RecolourChoice& recolour) {
    const std::string model = bare(recolour.model), subset = bare(recolour.subset), material = bare(recolour.material);
    return world.nextAfter(kBeforeFirst, [&](const SimObject& o) {
        return !o.removing && std::ranges::any_of(o.recolours, [&](const ChosenRecolour& r) {
            return bare(r.model) == model && bare(r.subset) == subset && bare(r.material) == material;
        });
    }) != nullptr;
}

} // namespace ts2::sim
