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

void ClickPopup::show(const std::function<void(int popup)>& fill) {
    if (screen_ == nullptr) {
        return;
    }
    auto& s = *screen_;
    if (popup_ < 0) {
        // A window of its own over the whole screen, so the panel's area doesn't cut it off.
        popup_ = s.load(kScripts, script_, 0, 0);
        if (popup_ < 0) {
            return;
        }
        fade_.attach(s, popup_);
    }
    fill(popup_);
    place();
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

void ClickPopup::mouseButton(int x, int y, bool down) {
    if (screen_ == nullptr || popup_ < 0 || !down || !fade_.shown()) {
        return;
    }
    const auto at = screenPlace(*screen_, popup_);
    if (x < at[0] || y < at[1] || x >= at[0] + screen_->width(popup_) || y >= at[1] + screen_->height(popup_)) {
        hide();
    }
}

} // namespace app
