#pragma once

#include "content/resource_index.hpp"
#include "formats/camera_config.hpp"
#include "formats/effects.hpp"

#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

namespace ts2::content {

struct Product;

// Each definition with this name changes what it states, in the order cameras.txt includes the files. Files it
// doesn't include are never read.
void readCamera(const std::filesystem::path& folder, std::string_view name, std::optional<camera::Config>& camera);

// The newest product with the camera gives it, then the save folder's Cameras, where players put camera mods,
// changes what its files state.
[[nodiscard]] std::optional<camera::Config> findCamera(const std::filesystem::path& installRoot, std::string_view name,
                                                       const std::filesystem::path& saveFolder = {});
[[nodiscard]] std::optional<camera::Config> findCamera(const std::vector<Product>& products, std::string_view name,
                                                       const std::filesystem::path& saveFolder = {});

// By file name without the extension, from the newest product that has it.
[[nodiscard]] std::optional<std::filesystem::path> globalLot(const std::filesystem::path& installRoot, std::string_view name);

// Joined by instance from lowest to highest, so a higher one replaces an effect of the same name and level.
[[nodiscard]] std::optional<effects::File> joinEffects(ResourceIndex& index);

// Adds the effects of main.fx, read as in the original from the folder Plugins next to the newest product's program.
void addEffectScript(const std::filesystem::path& installRoot, effects::File& into);

// The effects of the products, of the packages mods added, of the chosen Downloads and of main.fx, read when first needed.
class EffectsFiles {
public:
    explicit EffectsFiles(const std::filesystem::path& installRoot);

    // Null when none could be read.
    [[nodiscard]] const effects::File* all();
    // The joined effects when they have a visual effect named `name`, or null.
    [[nodiscard]] const effects::File* with(std::string_view name);

private:
    std::filesystem::path installRoot_;
    std::vector<std::filesystem::path> paths_;  // in opening order
    std::optional<effects::File> joined_;
    bool read_ = false;
};

} // namespace ts2::content
