#pragma once

#include "content/resource_index.hpp"
#include "formats/str.hpp"
#include "formats/tga.hpp"
#include "formats/ui_script.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ts2::content {

// A shared UI or text package and the group its resources in group 0xFFFFFFFF are filed under.
struct UiPackage {
    std::filesystem::path path;
    std::optional<std::uint32_t> localGroup;
};

// Every product's shared ui.package and text packages, in the order they load: a later one's
// resource replaces an earlier one's.
std::vector<UiPackage> uiPackages(const std::filesystem::path& install);

// The game's user interface data, all products loaded in release order (a later product's resource
// replaces an earlier one's): the UI scripts and their images (TSData/Res/UI/ui.package) and the
// text packages their captions come from (TSData/Res/Text, each filed under the group named after
// it, e.g. Neighborhood 0x7F3A262A). The images with text in them come in the game's language
// from TSData/Res/Locale/<language>/UI/ui.package, which wins over every product's shared one.
class UiData {
public:
    explicit UiData(const std::filesystem::path& install);

    // Only some scripts have a smaller layout for 800 x 600.
    static constexpr std::uint32_t kScripts = 0xA99D8A11, kSmallScripts = 0x08000600;
    // The game counts a screen narrower than 1024 or lower than 768 as 800 x 600.
    static constexpr int kLargeWidth = 1024, kLargeHeight = 768;
    static constexpr bool isSmall(int width, int height) { return width < kLargeWidth || height < kLargeHeight; }
    // In UI pixels. Counts for scripts loaded from now on.
    void setScreenSize(int width, int height) { smallLayouts_ = isSmall(width, height); }
    [[nodiscard]] bool smallLayouts() const { return smallLayouts_; }

    // Empty when it is missing.
    [[nodiscard]] std::optional<std::vector<ui::Window>> script(std::uint32_t group, std::uint32_t instance);
    // An image a script names as {group, instance}, empty when it is missing or unreadable.
    [[nodiscard]] std::optional<tga::Pixels> image(std::uint32_t group, std::uint32_t instance);
    // Every image of this group in the products' shared ui.package files, by instance.
    [[nodiscard]] std::vector<tga::Pixels> sharedImages(std::uint32_t group);
    // A resource's bytes as stored, such as a loading screen's Reia video (type 0 in the images'
    // group). Empty when it is missing.
    std::vector<std::uint8_t> bytes(std::uint32_t type, std::uint32_t group, std::uint32_t instance);
    // The text a script names as captionres={group, value}: string (value & 0xFFFF), counted from
    // 1, of string table (value >> 16) in the text package with that group, in `language` (1 is US
    // English), or US English's when that language has none or an empty one there. Empty when
    // there is none.
    std::string text(std::uint32_t group, std::uint32_t value, std::uint8_t language = str::textLanguage());
    // Every string of string table `instance` in the text package with that group, in `language`,
    // each one US English's where that language has none or an empty one. Empty when there is no
    // such table.
    std::vector<std::string> texts(std::uint32_t group, std::uint32_t instance, std::uint8_t language = str::textLanguage());

    // The same strings in every language the table has, by language - 1, as the table holds their
    // bytes. A language it lacks has an empty list. Empty when there is no such table.
    std::vector<std::vector<std::string>> languageTexts(std::uint32_t group, std::uint32_t instance);

    std::size_t packageCount() const { return index_.packageCount(); }

private:
    const str::StringTable& table(const ResourceIndex::Resource& resource);

    ResourceIndex index_;
    bool smallLayouts_ = false;
    std::unordered_map<std::uint64_t, str::StringTable> tables_;  // by group << 32 | instance
};

} // namespace ts2::content
