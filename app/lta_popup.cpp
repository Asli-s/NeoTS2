#include "lta_popup.hpp"

namespace app {

namespace {

constexpr std::uint32_t kScript = 0x0BB4001D;
// In the live panel, the anchor the popup's pointer stands on.
constexpr std::uint32_t kAnchor = 0x8E9B1AB8;
// The popup's windows: the level and its description on their box, the secondary aspiration line,
// its description (Free Time's window, or the one without it) on its box, the benefit points, and
// the tip (Free Time's or the other) on its box.
constexpr std::uint32_t kLevelBox = 0xA000, kLevel = 0xA001, kDescription = 0xA003, kSecondaryLine = 0xA004,
                        kSecondaryBox = 0xA005, kTipBox = 0xA007, kPoints = 0xA00A;
constexpr std::uint32_t kSecondary[] = {0xB009, 0xA009}, kTip[] = {0xB008, 0xA008};

} // namespace

void LtaPopup::attach(ts2::ui::Screen& screen, int panel) {
    screen_ = &screen;
    // The lot's panel setup hides the parts it doesn't know. The game's script shows the button.
    screen.setVisible(screen.find(panel, kButton), true);
    popup_.attach(screen, panel, kScript, kTipBox);
    popup_.setPlace(kButton, kAnchor);
    popup_.growWithPopout(true);
}

void LtaPopup::update(const std::function<Content()>& make) {
    popup_.update([&](int popup) { return fill(popup, make()); });
}

// The parts stack from the top: the description as high as its text with its box down to it, the
// secondary aspiration line, its description (kept at the script's height) with its box on it, the
// points and the tip with its box on it, each at the script's gap below the part above.
int LtaPopup::fill(int popup, const Content& content) {
    auto& s = *screen_;
    auto part = [&](std::uint32_t id) { return s.find(popup, id); };
    auto top = [&](std::uint32_t id) { return s.y(part(id)); };
    auto bottomOf = [&](std::uint32_t id) { return s.y(part(id)) + s.height(part(id)); };
    const std::size_t pack = content.freeTime ? 1 : 0;
    if (!gaps_) {
        gaps_ = Gaps{top(kSecondaryLine) - bottomOf(kLevelBox), top(kPoints) - bottomOf(kSecondaryBox),
                     top(kTipBox) - bottomOf(kPoints)};
    }
    for (std::size_t i = 0; i < 2; ++i) {
        s.setVisible(part(kSecondary[i]), i == pack);
        s.setVisible(part(kTip[i]), i == pack);
    }
    auto moveTo = [&](int w, int y) { s.move(w, s.x(w), y); };
    // An empty text keeps the script's.
    auto fitText = [&](int w, const std::string& text) {
        s.setWrapped(w, true);
        if (!text.empty()) {
            s.setText(w, text);
        }
        s.fitHeightToText(w);
    };

    s.setText(part(kLevel), content.level);
    const int description = part(kDescription), levelBox = part(kLevelBox);
    fitText(description, content.description);
    int bottom = s.y(description) + s.height(description);
    s.resize(levelBox, s.width(levelBox), bottom - s.y(levelBox));

    const int line = part(kSecondaryLine);
    moveTo(line, bottom + gaps_->secondaryLine);
    fitText(line, content.secondary);
    bottom = s.y(line) + s.height(line);

    const int secondary = part(kSecondary[pack]), secondaryBox = part(kSecondaryBox);
    moveTo(secondary, bottom);
    if (content.freeTime && !content.secondaryDescription.empty()) {
        s.setWrapped(secondary, true);
        s.setText(secondary, content.secondaryDescription);
    }
    bottom = s.y(secondary) + s.height(secondary);
    s.move(secondaryBox, s.x(secondaryBox), s.y(secondary));
    s.resize(secondaryBox, s.width(secondaryBox), s.height(secondary));

    const int points = part(kPoints);
    moveTo(points, bottom + gaps_->points);
    fitText(points, content.points);
    bottom = s.y(points) + s.height(points);

    const int tip = part(kTip[pack]), tipBox = part(kTipBox);
    moveTo(tip, bottom + gaps_->tip);
    s.setWrapped(tip, true);
    s.fitHeightToText(tip);
    bottom = s.y(tip) + s.height(tip);
    s.move(tipBox, s.x(tip), s.y(tip));
    s.resize(tipBox, s.width(tip), s.height(tip));
    return bottom;
}

} // namespace app
