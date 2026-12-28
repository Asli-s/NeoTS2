#pragma once

#include "content/recolour_catalog.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/texture_writer.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::content {

// Without levels the new material keeps the texture it was made with.
struct RecolourState {
    std::string material;
    std::uint32_t stateFlags = 0;  // materialStateFlags: 0 the usual look, 1 lit, 2 dirty
    int stateIndex = -1;           // the row of the object's material names (string table 0x88), -1 for none
    std::vector<std::uint8_t> txmt;
    std::string textureName;  // of the original, without "_txtr"
    texture::Levels texture;
    // Such as "_dirty". The game finds a look by it, not by the flags.
    std::string ending;
    bool tinted = false;  // the material's tint was put into `texture`, which has to be written even uncoloured
};

[[nodiscard]] bool hasCustomTexture(const RecolourState& look);

struct RecolourSubset {
    std::string model, subset;  // spelled as in the object's own materials, the model with "_cres"
    std::uint32_t guid = 0;
    std::vector<RecolourState> states;
    // It has one look for each of `states`, in the same order.
    struct Linked {
        std::string subset;
        std::vector<RecolourState> states;
    };
    std::vector<Linked> linked;
};

struct WornSubset {
    std::string model;
    std::string subset;
    std::uint32_t guid = 0;
    std::string material;
    std::vector<std::string> rows;  // the material names of the object's type (string table 0x88)
    struct Follower {
        std::string subset, material;
    };
    std::vector<Follower> followers;
};

using ResourceSource = std::function<std::optional<std::vector<std::uint8_t>>(std::uint32_t type, const std::string& name)>;
using RowFinder = std::function<std::optional<std::size_t>(std::span<const std::string> rows, const std::string& model, const std::string& subset,
                                                           const std::string& material)>;

[[nodiscard]] std::optional<RecolourSubset> gatherRecolourSubset(const RecolourCatalog& catalog, const WornSubset& worn, const ResourceSource& source,
                                                                 const RowFinder& rowOf);

[[nodiscard]] std::vector<texture::Levels> otherDesigns(const RecolourCatalog& catalog, const WornSubset& worn, const RecolourState& usual,
                                                        const ResourceSource& source);

// `token` is 8 hex digits and must be new for each package, as all its names and families come from it.
[[nodiscard]] dbpf::PackageImage makeRecolourPackage(std::span<const RecolourSubset> subsets, std::string_view token, std::uint32_t firstInstance,
                                                    bool unsaved = false);
[[nodiscard]] std::uint32_t recolourInstanceNow();

std::filesystem::path writeRecolourPackage(const std::filesystem::path& folder, const std::string& name, const dbpf::PackageImage& package);
std::uint32_t addUnsavedRecolour(const std::filesystem::path& file, const dbpf::PackageImage package);

} // namespace ts2::content
