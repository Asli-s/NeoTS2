#pragma once

#include "scene/pet_parts.hpp"

#include <map>
#include <string>
#include <vector>

// A pet's parts built from its age data, as Create a Pet makes them.
namespace ts2::scene::pet {

// At low detail a part with no low mesh in the catalog, such as a cat's bobbed tail, is empty.
struct BuiltPart {
    std::uint32_t bits = 0;
    BaseModel base;
    Part mesh;
    Joints joints;  // none at low detail
};

struct BuiltOverlay {
    std::uint32_t bits = 0;  // of the part it is worn on
    Overlay catalog;
    Part mesh;
};

struct BuiltPet {
    BuiltPart face, body, tail;
    std::optional<BuiltPart> ears;       // a cat's ears are in its face
    std::vector<BuiltOverlay> overlays;  // at low detail the ones with a low mesh of their own
};

// The pet with this age data at the wearer's life stage. Throws std::runtime_error when the catalog
// lacks a base part.
BuiltPet buildPet(Assets& assets, const std::map<std::string, std::string>& ageData, const Wearer& wearer, Detail detail);

} // namespace ts2::scene::pet
