#pragma once

#include "overlay_rows.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace app {

// Create a Sim's makeup page (UI script 0xCB980E85). The makeup part has a row each for blush,
// eyeliner, eye shadow and lipstick, and the others share one row. Jewelry is not done yet.
class CreateSimCosmetics {
public:
    // In the order of their buttons' ids.
    enum class Part { Eyebrows, Glasses, Makeup, CostumeMakeup, Stubble, FacialHair, Jewelry };
    static constexpr std::size_t kPartCount = 7;

    void attach(ts2::ui::Screen& screen, int page);
    void detach();
    // `offered` is by Part.
    void setSim(ts2::ui::Screen& screen, OverlayRows::Source source, std::vector<std::string> worn, std::string faceTone,
                const std::array<bool, kPartCount>& offered, bool listsChanged);
    void open(ts2::ui::Screen& screen);
    bool clicked(ts2::ui::Screen& screen, int window);
    // True when a page bar took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
        return page_ >= 0 && screen.visible(page_) && rows_.mouseEvent(screen, e, x, y);
    }
    void tick(ts2::ui::Screen& screen) {
        if (page_ >= 0) {
            rows_.tick(screen);
        }
    }
    const std::vector<std::string>& worn() const { return rows_.worn(); }

private:
    void showPart(ts2::ui::Screen& screen, Part part);

    int page_ = -1;
    Part part_ = Part::Makeup;
    std::array<bool, kPartCount> offered_{};
    OverlayRows rows_;
};

} // namespace app
