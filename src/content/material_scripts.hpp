#pragma once

#include "content/install.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::content {

// The neighborhood road materials the game's material scripts define (TSData/Res/Materials of
// every product, "create NHoodRoadMaterial(<material> <texture>)"): texture name by material name,
// later products overriding earlier ones.
std::map<std::string, std::string> neighborhoodRoadTextures(const std::vector<Product>& products);

// The same for the roads around a lot in lot view ("create LotSkirtRoadMaterialInstance(<material>
// <texture>)", with materials named "lotSkirtRoad_<terrain type>_<piece, 8 hex digits>").
std::map<std::string, std::string> lotSkirtRoadTextures(const std::vector<Product>& products);

// Counts before a material file of the same name.
struct ScriptMaterial {
    std::string type;
    std::map<std::string, std::string> properties;
};

// By name in lower case.
using ScriptMaterials = std::map<std::string, ScriptMaterial>;

void readScriptMaterials(std::string_view script, ScriptMaterials& out);

ScriptMaterials scriptMaterials(const std::vector<Product>& products);

// The resource type of a material script.
inline constexpr std::uint32_t kMaterialScript = 0xCD7FE87A;

// Whether a material script still draws the coarse blocks over naked Sims. Nothing when it doesn't
// define their material ("define CensorCompositingMaterial()"). Some mods take the blocks away by
// turning the material's texture, the picture the blocks show, into a comment.
std::optional<bool> drawsCensorBlocks(std::string_view script);

} // namespace ts2::content
