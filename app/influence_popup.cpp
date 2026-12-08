#include "influence_popup.hpp"

namespace app {

namespace {

constexpr std::uint32_t kScript = 0x49065030;
// In the live panel, the anchor the popup's pointer stands on.
constexpr std::uint32_t kAnchor = 0x8E9B1AB7;
// The popup's windows: the introduction and the second text with its icon on their box, the level
// line, the level's name on its box, the points, the friends line and the tip on its box.
constexpr std::uint32_t kIntroBox = 0xA000, kIntro = 0xA001, kIcon = 0xA002, kText = 0xA003, kLevelLine = 0xA004,
                        kLevelBox = 0xA005, kLevel = 0xA006, kTipBox = 0xA007, kTip = 0xA008, kFriends = 0xA009,
                        kPoints = 0xA00A;

} // namespace

void InfluencePopup::attach(ts2::ui::Screen& screen, int panel) {
    screen_ = &screen;
    // The lot's panel setup hides the parts it doesn't know. The game's script shows the button.
    screen.setVisible(screen.find(panel, kButton), true);
    popup_.attach(screen, panel, kScript, kTipBox);
    popup_.setPlace(kButton, kAnchor);
    popup_.growWithPopout(true);
}

void InfluencePopup::update(const std::function<Content()>& make) {
    popup_.update([&](int popup) { return fill(popup, make()); });
}

// The parts stack from the top at the script's gaps: the introduction and the second text each as
// high as their text with the icon beside the second and their box down to it, the level line, the
// level's name (kept at the script's height) on its box, the points, the friends line and the tip
// with its box on it.
int InfluencePopup::fill(int popup, const Content& content) {
    auto& s = *screen_;
    auto part = [&](std::uint32_t id) { return s.find(popup, id); };
    auto top = [&](std::uint32_t id) { return s.y(part(id)); };
    auto bottomOf = [&](std::uint32_t id) { return s.y(part(id)) + s.height(part(id)); };
    if (!gaps_) {
        gaps_ = Gaps{top(kText) - bottomOf(kIntro), top(kIcon) - top(kText),       top(kLevelLine) - bottomOf(kIntroBox),
                     top(kPoints) - bottomOf(kLevel), top(kFriends) - bottomOf(kPoints), top(kTipBox) - bottomOf(kFriends)};
    }
    auto moveTo = [&](int w, int y) { s.move(w, s.x(w), y); };
    // An empty text keeps the script's.
    auto fitText = [&](int w, const std::string& text) {
        s.setWrapped(w, true);
        if (!text.empty()) {
            s.setText(w, text);
        }
        s.fitHeightToText(w);
        return s.y(w) + s.height(w);
    };

    int bottom = fitText(part(kIntro), {});
    const int text = part(kText);
    moveTo(text, bottom + gaps_->text);
    bottom = fitText(text, {});
    moveTo(part(kIcon), s.y(text) + gaps_->icon);
    const int introBox = part(kIntroBox);
    s.resize(introBox, s.width(introBox), bottom - s.y(introBox));

    const int levelLine = part(kLevelLine);
    moveTo(levelLine, bottom + gaps_->levelLine);
    bottom = fitText(levelLine, content.levelLine);

    const int level = part(kLevel);
    moveTo(level, bottom);
    if (!content.level.empty()) {
        s.setText(level, content.level);
    }
    moveTo(part(kLevelBox), s.y(level));
    bottom = s.y(level) + s.height(level);

    const int points = part(kPoints);
    moveTo(points, bottom + gaps_->points);
    bottom = fitText(points, content.points);

    const int friends = part(kFriends);
    moveTo(friends, bottom + gaps_->friends);
    bottom = fitText(friends, content.friends);

    const int tip = part(kTip), tipBox = part(kTipBox);
    moveTo(tip, bottom + gaps_->tip);
    bottom = fitText(tip, {});
    s.move(tipBox, s.x(tip), s.y(tip));
    s.resize(tipBox, s.width(tip), s.height(tip));
    return bottom;
}

} // namespace app
