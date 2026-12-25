#pragma once

#include "sim/sewn_outfit.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace app {

// The sewing machine's "Custom Clothing" (Dialog type 0x4E, UI script 0x0BB40018): a drawing of the
// pattern with its three parts coloured, and a row of six fabrics for each part, three on a page.
class CustomClothingDialog {
public:
    enum class Click { None, Ok, Cancel };

    // For the wearer's age and gender flags. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, std::uint32_t age, std::uint32_t gender);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    Click clicked(ts2::ui::Screen& screen, int window);
    const ts2::sim::SewnClothes& clothes() const { return clothes_; }

private:
    void showPart(ts2::ui::Screen& screen, std::size_t part);

    int root_ = -1, modalBefore_ = -1;
    ts2::sim::SewnClothes clothes_;
    std::array<std::size_t, ts2::sim::kSewnParts> pages_{};
};

} // namespace app
