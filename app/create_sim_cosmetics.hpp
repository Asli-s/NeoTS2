#pragma once

#include "jewelry_page.hpp"
#include "overlay_rows.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// Create a Sim's makeup page (UI script 0xCB980E85). The makeup part has a row each for blush,
// eyeliner, eye shadow and lipstick, jewelry a page of its own, and the others share one row.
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
    void setJewelry(ts2::ui::Screen& screen, JewelryPage::Source source, ts2::scene::JewelryLists worn, bool listsChanged);
    void open(ts2::ui::Screen& screen);
    // Puts the jewelry part back on everyday.
    void leave() { jewelry_.openEveryday(); }
    // What a released button changed: the face's overlays, the jewelry, or only the outfit shown.
    enum class Change { None, Face, Jewelry, Outfit };
    Change clicked(ts2::ui::Screen& screen, int window);
    // The view a click asked for, once: 0 the face, else the place of the jewelry opened, from 1.
    std::optional<std::int16_t> takeView() { return std::exchange(view_, std::nullopt); }
    // True when a page bar took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
        return page_ >= 0 && screen.visible(page_) && (part_ == Part::Jewelry ? jewelry_.mouseEvent(screen, e, x, y) : rows_.mouseEvent(screen, e, x, y));
    }
    void tick(ts2::ui::Screen& screen) {
        if (page_ >= 0) {
            rows_.tick(screen);
            jewelry_.tick(screen);
        }
    }
    const std::vector<std::string>& worn() const { return rows_.worn(); }
    // The worn overlay family a delete button of the page is for, when `window` is one.
    std::optional<std::string> toDelete(const ts2::ui::Screen& screen, int window) {
        return page_ >= 0 && screen.visible(page_) && part_ != Part::Jewelry ? rows_.toDelete(screen, window) : std::nullopt;
    }
    void relist() { rows_.relist(); }
    // The outfit category the jewelry part is on.
    std::uint32_t outfit() const { return jewelry_.outfit(); }

private:
    void showPart(ts2::ui::Screen& screen, Part part);

    int page_ = -1;
    Part part_ = Part::Makeup;
    std::array<bool, kPartCount> offered_{};
    OverlayRows rows_;
    JewelryPage jewelry_;
    std::optional<std::int16_t> view_;
};

} // namespace app
