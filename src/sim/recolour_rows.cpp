#include "sim/recolour_rows.hpp"

#include <algorithm>
#include <array>
#include <cctype>

namespace ts2::sim {

namespace {

constexpr std::uint16_t kMaterialNames = 0x88;
// A broken table can't make the object's names grow without end.
constexpr std::size_t kMaxRows = 1024;

bool endsWithIgnoringCase(const std::string& s, const std::string& end) {
    if (s.size() < end.size()) {
        return false;
    }
    for (std::size_t i = 0; i < end.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[s.size() - end.size() + i])) != std::tolower(static_cast<unsigned char>(end[i]))) {
            return false;
        }
    }
    return true;
}

} // namespace

std::optional<std::size_t> recolourRow(std::span<const std::string> rows, const std::string& model, const std::string& subset,
                                       const std::string& material) {
    static constexpr std::array<const char*, 4> kStates{"_dirty", "_clean", "_lit", "_unlit"};
    std::string state;
    for (const char* s : kStates) {
        if (material.find(s) != std::string::npos) {
            state = s;
            break;
        }
    }
    const std::string bare = endsWithIgnoringCase(model, "_cres") ? model.substr(0, model.size() - 5) : model;
    const std::string part = "_" + subset + "_";
    std::optional<std::size_t> row;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const std::string& r = rows[i];
        if (r == model) {
            return i;
        }
        if (r.find(bare) != std::string::npos && r.find(part) != std::string::npos && (state.empty() || r.find(state) != std::string::npos)) {
            row = i;
        }
    }
    return row;
}

// `material` with its group part swapped for `group`. The name is read as up to four parts split at
// "_" (model, group, colour, state). What follows a fourth "_" is dropped and an empty part takes the
// rest. A two-part name has no group part. Empty when the name has no first or third part.
std::string linkedMaterial(const std::string& material, const std::string& group) {
    std::array<std::string, 4> parts;
    std::string rest = material;
    for (std::size_t i = 0; i < parts.size() && !rest.empty(); ++i) {
        const std::size_t at = rest.find('_');
        std::string token;
        if (at != std::string::npos) {
            token = rest.substr(0, at);
            rest.erase(0, at + 1);
        }
        if (token.empty()) {
            token = std::move(rest);
            rest.clear();
        }
        parts[i] = std::move(token);
    }
    if (!parts[0].empty() && !parts[1].empty() && parts[2].empty()) {
        parts[2] = std::move(parts[1]);
        parts[1].clear();
    }
    if (parts[0].empty() || parts[2].empty()) {
        return {};
    }
    parts[1] = group;
    std::string out = parts[0];
    for (std::size_t i = 1; i < parts.size(); ++i) {
        if (!parts[i].empty()) {
            out += "_" + parts[i];
        }
    }
    return out;
}

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

void replaceMaterial(SimObject& object, MaterialChange change) {
    auto& changes = object.materialChanges;
    if (change.group.empty()) {
        changes.clear();
    } else {
        std::erase_if(changes, [&](const MaterialChange& c) { return c.group == change.group; });
    }
    changes.push_back(std::move(change));
}

} // namespace

void putMaterial(World& world, SimObject& object, MaterialChange change, bool always) {
    const std::vector<MaterialChange> before = object.materialChanges;
    std::vector<MaterialChange> linked;
    if (!change.group.empty() && world.linkedGroups()) {
        for (const auto& l : world.linkedGroups()(object, change.group)) {
            const auto shown = std::find_if(object.materialChanges.begin(), object.materialChanges.end(),
                                            [&](const MaterialChange& c) { return lower(c.group) == l.group; });
            const std::string& now = shown != object.materialChanges.end() ? shown->material : l.material;
            if (!always && now.find("NULL") != std::string::npos) {
                continue;
            }
            if (auto name = linkedMaterial(change.material, l.group); !name.empty()) {
                linked.push_back({shown != object.materialChanges.end() ? shown->group : l.group, std::move(name)});
            }
        }
    }
    replaceMaterial(object, std::move(change));
    for (auto& l : linked) {
        replaceMaterial(object, std::move(l));
    }
    // Scripts set the same materials again every few ticks, which must not make the object's
    // materials over each time.
    if (object.materialChanges != before) {
        ++object.materialVersion;
    }
}

void cutHole(SimObject& object, MaterialChange hole) {
    std::erase_if(object.holes, [&](const MaterialChange& h) { return lower(h.group) == lower(hole.group); });
    object.holes.push_back(std::move(hole));
    ++object.materialVersion;
}

void applyChosenRecolours(const content::Lot& lot, CodeSource& code, World& world, const content::RecolourCatalog& catalog) {
    for (const auto& saved : lot.objects) {
        const auto& tail = saved.state.tail;
        if (!tail || tail->materials.empty() || saved.id == 0 || saved.id > 0x7FFF) {
            continue;
        }
        SimObject* object = world.find(static_cast<std::int16_t>(saved.id));
        if (object == nullptr) {
            continue;
        }
        for (const auto& chosen : tail->materials) {
            applyRecolour(code, *object, catalog, chosen.resource, chosen.subset, chosen.material);
            object->recolours.push_back({chosen.resource, chosen.subset, chosen.material});
        }
    }
}

namespace {

std::vector<std::string> materialRows(CodeSource& code, const SimObject& object) {
    std::vector<std::string> rows;
    for (std::size_t i = 0; i < kMaxRows; ++i) {
        auto row = code.dataName(object.group, kMaterialNames, i);
        if (!row) {
            break;
        }
        rows.push_back(std::move(*row));
    }
    return rows;
}

} // namespace

bool applyRecolour(CodeSource& code, SimObject& object, const content::RecolourCatalog& catalog, const std::string& model,
                   const std::string& subset, const std::string& material) {
    const content::RecolourMaterial* picked = catalog.find(model, subset, material);
    if (picked == nullptr) {
        return false;
    }
    const auto rows = materialRows(code, object);
    for (const content::RecolourMaterial* m : catalog.family(picked->model, picked->family)) {
        const auto row = recolourRow(rows, m->model, m->subset, m->name);
        if (!row) {
            continue;
        }
        if (!object.savedMaterialNames) {
            object.savedMaterialNames = object.materialNames;
        }
        // Change Material reads row r of the names at r + 1.
        if (object.materialNames.size() < *row + 2) {
            object.materialNames.resize(*row + 2);
        }
        object.materialNames[*row + 1] = m->name;
    }
    return true;
}

void clearRecolour(CodeSource& code, SimObject& object, const std::string& model, const std::string& subset) {
    const auto rows = materialRows(code, object);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (!recolourRow(std::span(rows).subspan(i, 1), model, subset, {})) {
            continue;
        }
        if (i + 1 < object.materialNames.size()) {
            object.materialNames[i + 1].clear();
        }
        if (object.savedMaterialNames && i + 1 < object.savedMaterialNames->size()) {
            (*object.savedMaterialNames)[i + 1].clear();
        }
    }
}

} // namespace ts2::sim
