#include "mood_popup.hpp"

namespace app {

namespace {

// In the live panel: the mood meter's button and the popup's anchor with the wants closed, each
// followed by the one with the wants open.
constexpr std::uint32_t kMeter = 0x49064809, kAnchor = 0x4906480D;
// The popup's body, and the bonus line with its box under it (the Sims' popup only).
constexpr std::uint32_t kBody = 0xA2, kBonusBox = 0xA3, kBonus = 0xA4;

} // namespace

void MoodPopup::attach(ts2::ui::Screen& screen, int panel, std::uint32_t script) {
    screen_ = &screen;
    // The popup keeps its room under the bonus line, or under the body without one.
    const bool bonus = script == kSimScript;
    popup_.attach(screen, panel, script, bonus ? kBonus : kBody);
    popup_.setPlace(kMeter, kAnchor);
}

bool MoodPopup::isMeter(std::uint32_t button) { return button == kMeter || button == kMeter + 1; }

void MoodPopup::setWantsOpen(bool open) {
    const std::uint32_t step = open ? 1 : 0;
    popup_.setPlace(kMeter + step, kAnchor + step);
}

void MoodPopup::update() {
    popup_.update([&](int popup) { return fill(popup); });
}

// The body takes its text's height. The bonus line stands under it, as high as its text, with its
// box on it, and the popup ends below it.
int MoodPopup::fill(int popup) {
    auto& s = *screen_;
    auto bottom = [&](int w) { return s.y(w) + s.height(w); };
    int last = 0;
    const int body = s.find(popup, kBody);
    if (body >= 0) {
        s.setWrapped(body, true);
        s.fitHeightToText(body);
        last = bottom(body);
    }
    const int bonus = s.find(popup, kBonus);
    if (bonus >= 0) {
        s.setWrapped(bonus, true);
        s.move(bonus, s.x(bonus), last);
        s.fitHeightToText(bonus);
        last = bottom(bonus);
        if (const int box = s.find(popup, kBonusBox); box >= 0) {
            s.move(box, s.x(bonus), s.y(bonus));
            s.resize(box, s.width(bonus), s.height(bonus));
        }
    }
    return last;
}

} // namespace app
