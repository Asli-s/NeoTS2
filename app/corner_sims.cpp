#include "corner_sims.hpp"

#include "content/ui_data.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace app {

namespace {

constexpr std::uint32_t kImages = 0x499DB772, kConstants = 0x4DC1DCE2;
constexpr std::uint32_t kUpperLeftSim = 0xE1, kLowerRightSim = 0xE3;

std::vector<std::uint32_t> picturesIn(const std::string& line, std::size_t at) {
    std::vector<std::uint32_t> pictures;
    while (at < line.size()) {
        const auto end = line.find(';', at);
        const std::string id = line.substr(at, end == std::string::npos ? std::string::npos : end - at);
        if (!id.empty()) {
            pictures.push_back(static_cast<std::uint32_t>(std::strtoul(id.c_str(), nullptr, 16)));
        }
        at = end == std::string::npos ? line.size() : end + 1;
    }
    return pictures;
}

// The mean of four random numbers below `count`, so the middle is likelier. 0 when `count` is 0.
std::size_t middling(std::mt19937& random, std::size_t count) {
    std::uint64_t sum = 2;
    for (int i = 0; i < 4; ++i) {
        sum += random();
    }
    return static_cast<std::size_t>((sum / 4 * count) >> 32);
}

} // namespace

void showCornerSims(ts2::ui::Screen& screen, ts2::content::UiData& data, int root) {
    std::vector<std::uint32_t> upperLeft, lowerRight;
    for (const auto& line : screen.childTexts(screen.find(root, kConstants))) {
        const auto eq = line.find('=');
        const std::string name = eq == std::string::npos ? std::string{} : line.substr(0, eq);
        if (name == "kUpperLeft") {
            upperLeft = picturesIn(line, eq + 1);
        } else if (name == "kLowerRight") {
            lowerRight = picturesIn(line, eq + 1);
        }
    }
    if (upperLeft.empty() || lowerRight.empty()) {
        return;
    }
    std::mt19937 random(std::random_device{}());
    const bool last = random() % 5 == 0;
    const auto show = [&](std::uint32_t window, const std::vector<std::uint32_t>& pictures) {
        const std::size_t others = pictures.size() - 1;
        if (auto picture = data.image(kImages, pictures[last ? others : middling(random, others)])) {
            screen.setImage(screen.find(root, window), std::move(*picture));
        }
    };
    show(kUpperLeftSim, upperLeft);
    show(kLowerRightSim, lowerRight);
}

} // namespace app
