#include "settings/screen_choice.hpp"

#include "settings/props_file.hpp"

#include <algorithm>
#include <charconv>
#include <string>

namespace ts2::settings {

namespace {

constexpr const char* kSizeKey = "activeDeviceDisplayMode";
constexpr const char* kWindowSizeKey = "windowSize";
constexpr const char* kNoWindowSize = "none";
constexpr int kMaxWindowSide = 16384;

std::string sizeText(int width, int height) {
    return std::to_string(width) + "x" + std::to_string(height);
}

bool readSize(const UserProps& props, const char* key, ScreenChoice& out) {
    const auto saved = props.values.find(key);
    if (saved == props.values.end()) {
        return false;
    }
    const char* text = saved->second.c_str();
    const char* end = text + saved->second.size();
    int width = 0, height = 0;
    const auto w = std::from_chars(text, end, width);
    if (w.ptr == end || *w.ptr != 'x' || std::from_chars(w.ptr + 1, end, height).ec != std::errc() || width < kMinScreenWidth ||
        height < kMinScreenHeight || width > kMaxWindowSide || height > kMaxWindowSide) {
        return false;
    }
    out.width = width;
    out.height = height;
    return true;
}

} // namespace

ScreenChoice readScreenChoice(const std::filesystem::path& userFolder) {
    ScreenChoice out;
    const auto own = readNeoProps(userFolder);
    if (!readSize(own, kWindowSizeKey, out)) {
        (void)readSize(readUserProps(userFolder), kSizeKey, out);
    }
    out.fullscreen = own.flag(kFullscreenKey).value_or(false);
    return out;
}

bool saveScreenSize(const std::filesystem::path& userFolder, int width, int height) {
    if (readNeoProps(userFolder).values.contains(kWindowSizeKey) && !saveNeoString(userFolder, kWindowSizeKey, kNoWindowSize)) {
        return false;
    }
    return saveUserString(userFolder, kSizeKey, sizeText(width, height) + "x32x0");
}

bool saveWindowSize(const std::filesystem::path& userFolder, int width, int height) {
    return saveNeoString(userFolder, kWindowSizeKey, sizeText(width, height));
}

bool saveFullscreen(const std::filesystem::path& userFolder, bool on) {
    return saveNeoProps(userFolder, {{kFullscreenKey, {on ? "true" : "false", true}}});
}

bool offersScreenSize(int width, int height) {
    return width >= kMinScreenWidth && height >= kMinScreenHeight && width > height;
}

std::vector<std::array<int, 2>> screenSizeRows(std::vector<std::array<int, 2>> sizes, const WindowRoom& room, std::array<int, 2> own) {
    std::erase_if(sizes, [&](const auto& size) { return !offersScreenSize(size[0], size[1]) || !room.fits(size[0], size[1]); });
    if (own[0] >= kMinScreenWidth && own[1] >= kMinScreenHeight && room.fits(own[0], own[1])) {
        sizes.push_back(own);
    }
    std::sort(sizes.begin(), sizes.end());
    sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
    if (room.screenWidth > 0 && !room.fits(room.screenWidth, room.screenHeight)) {
        sizes.push_back({room.screenWidth, room.screenHeight});
    }
    return sizes;
}

} // namespace ts2::settings
