#pragma once

#include "scene/assets.hpp"
#include "scene/pet_parts.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// A pet's coat: the texture layers its age data lists, for each kind of mesh group they cover.
namespace ts2::scene::pet {

// Which layers a mesh group is drawn with. The second eye is the left eye of a pet with an eye
// colour of its own there (alteyecolor), drawn with that alone.
enum class CoatKind { None, Head, Body, Tail, SecondEye };
CoatKind coatKindOf(std::string_view meshGroup, bool hasSecondEye);
// Whether a group is see-through fur, which takes its shape from its stock material's texture.
bool isSeeThrough(std::string_view meshGroup);

// A material (TXMT) of the catalog: its name without "_txmt", its texture and its resource. Empty
// when there is none.
struct CoatMaterial {
    std::string name, texture;
    std::vector<std::uint8_t> bytes;
};
CoatMaterial coatMaterial(Assets& assets, const std::string& name);

struct CoatLayer {
    CoatMaterial color, mask;
    std::uint32_t amount = 255;  // how strongly the mask shows, of 255
};

// The name the game gives the texture these layers make together.
std::string compositeName(const std::vector<CoatLayer>& layers);

struct Coat {
    std::map<CoatKind, std::vector<CoatLayer>> layers;  // bottom first
    std::vector<std::string> overlays;  // the families of the pet's overlays, its eye colour last
    bool hasSecondEye = false;
};
// The coat of the wearer with this age data. An elder's has a greying layer over the listed ones.
Coat loadCoat(Assets& assets, const std::map<std::string, std::string>& ageData, const Wearer& wearer);

} // namespace ts2::scene::pet
