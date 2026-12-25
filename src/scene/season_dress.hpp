#pragma once

#include "scene/season_look.hpp"

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace ts2::scene {

class SceneBuilder;
struct Instance;
struct Scene;

// The instances around the lot being played that change with its season and snow (see
// Instance::seasonal): the neighborhood's plants and decorations, the trees on other lots and, with Real
// Houses, the plants of the neighbors' houses.

// A model in one season's look, as meshes of the scene it is drawn in. A model that couldn't be built has
// a mesh of -1.
struct SeasonDress {
    std::string model;
    int mesh = -1;
    std::vector<int> details;  // the detailed meshes its instances share out (see plantLooks), empty for none
};
using SeasonDresses = std::map<std::string, SeasonDress>;  // by what the models are without a season

// One instance of each model that isn't in `look` yet and that `known` lacks.
[[nodiscard]] std::vector<Instance> undressedFor(const Scene& scene, const SeasonLook& look, const SeasonDresses& known);

// Builds the models of these instances in the builder's season.
[[nodiscard]] SeasonDresses makeDresses(SceneBuilder& builder, const std::vector<Instance>& wanted);

// Moves the dresses' mesh numbers up by `meshes`, as when their scene is added after so many.
void renumber(SeasonDresses& dresses, std::size_t meshes);

// Changes every seasonal instance to `look`, and gives those changed.
std::vector<std::size_t> dressForSeason(Scene& scene, const SeasonLook& look, const SeasonDresses& dresses);

} // namespace ts2::scene
