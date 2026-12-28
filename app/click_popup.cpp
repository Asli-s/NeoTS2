#include "click_popup.hpp"

#include <algorithm>
#include <charconv>
#include <string>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11;
constexpr std::uint32_t kMarker = 0xAAAA;

std::array<int, 2> screenPlace(const ts2::ui::Screen& s, int window) {
    std::array<int, 2> at{0, 0};
    for (int w = window; w >= 0; w = s.parent(w)) {
        at[0] += s.x(w);
        at[1] += s.y(w);
    }
    return at;
}

} // namespace

void ClickPopup::attach(ts2::ui::Screen& screen, int page, std::uint32_t script) {
    screen_ = &screen;
    page_ = page;
    script_ = script;
}

void ClickPopup::show(int button, const std::function<void(int popup)>& fill) {
    if (screen_ == nullptr) {
        return;
    }
    auto& s = *screen_;
    button_ = button;
    if (popup_ < 0) {
        // A window of its own over the whole screen, so the panel's area doesn't cut it off.
        popup_ = s.load(kScripts, script_, 0, 0);
        if (popup_ < 0) {
            return;
        }
        fade_.attachPopup(s, popup_);
    }
    fill(popup_);
    place();
    // The popup stays while the mouse is in the rectangle around it and its button.
    const auto at = screenPlace(s, popup_);
    hoverArea_ = {at[0], at[1], at[0] + s.width(popup_), at[1] + s.height(popup_)};
    if (button_ >= 0) {
        const auto b = screenPlace(s, button_);
        hoverArea_ = {std::min(hoverArea_[0], b[0]), std::min(hoverArea_[1], b[1]), std::max(hoverArea_[2], b[0] + s.width(button_)),
                      std::max(hoverArea_[3], b[1] + s.height(button_))};
    }
    fade_.show(true);
    s.raise(popup_);
}

// The marker's text starts with the anchor's id in hex ("8bdeffbc:bl"). The popup moves so the
// marker lands on the anchor, then back inside the screen.
void ClickPopup::place() {
    auto& s = *screen_;
    const int marker = s.find(popup_, kMarker);
    if (marker >= 0) {
        const std::string text = s.text(marker);
        std::uint32_t id = 0;
        const char* end = text.data() + std::min(text.find(':'), text.size());
        if (std::from_chars(text.data(), end, id, 16).ec == std::errc{}) {
            if (const int anchor = s.find(page_, id); anchor >= 0) {
                const auto to = screenPlace(s, anchor), from = screenPlace(s, marker), at = screenPlace(s, popup_);
                s.move(popup_, to[0] - (from[0] - at[0]), to[1] - (from[1] - at[1]));
            }
        }
    }
    const auto [width, height] = s.size();
    if (width > 0 && height > 0) {
        const int x = std::clamp(s.x(popup_), 0, std::max(0, width - s.width(popup_)));
        const int y = std::clamp(s.y(popup_), 0, std::max(0, height - s.height(popup_)));
        s.move(popup_, x, y);
    }
}

void ClickPopup::tick() {
    if (screen_ != nullptr && popup_ >= 0 && fade_.shown()) {
        auto& s = *screen_;
        bool showing = true;
        for (int w = button_ >= 0 ? button_ : page_; w >= 0 && showing; w = s.parent(w)) {
            showing = s.visible(w);
        }
        const bool over = mouseX_ >= hoverArea_[0] && mouseY_ >= hoverArea_[1] && mouseX_ < hoverArea_[2] && mouseY_ < hoverArea_[3];
        if (!showing || !over) {
            hide();
        }
    }
    fade_.tick();
}

} // namespace app
