#include "aspiration_popup.hpp"

#include "content/ui_meters.hpp"

#include <algorithm>
#include <array>

namespace app {

namespace {

constexpr std::uint32_t kScript = 0x4906502A, kImages = 0x499DB772;
// In the live panel, the anchor the popup's pointer stands on.
constexpr std::uint32_t kAnchor = 0xCD8B8B20;
// The popup's windows.
constexpr std::uint32_t kIntroBox = 0xA000, kIntro = 0xA001, kRewardsIcon = 0xA002, kRewards = 0xA003, kLevelLine = 0xA004,
                        kLevelBox = 0xA005, kLevel = 0xA006, kTipBox = 0xA007, kTip = 0xA008, kLifetimeLine = 0xA009,
                        kLifetimeSection = 0xA00A, kLifetimeIcon = 0xA00B, kLifetimeName = 0xA00C, kCheckMark = 0xA00D,
                        kLifetimeBlurb = 0xA00E;
// The lifetime want's section is at least this high.
constexpr int kSectionMinHeight = 53;

} // namespace

void AspirationPopup::attach(ts2::ui::Screen& screen, int panel) {
    screen_ = &screen;
    screen.setVisible(screen.find(panel, kButton), true);
    popup_.attach(screen, panel, kScript, kTip);
    popup_.setPlace(kButton, kAnchor);
    popup_.growWithPopout(true);
}

// Once the mouse has stayed on the button, the popup is filled for the Sim selected then and shows.
void AspirationPopup::update(const std::function<Content()>& make) {
    popup_.update([&](int popup) { return fill(popup, make()); });
}

int AspirationPopup::fill(int popup, const Content& content) {
    auto& s = *screen_;
    for (const std::uint32_t id : {kIntro, kRewards, kLifetimeName, kLifetimeBlurb, kTip}) {
        s.setWrapped(s.find(popup, id), true);
    }
    auto part = [&](std::uint32_t id) { return s.find(popup, id); };
    auto bottom = [&](int w) { return s.y(w) + s.height(w); };
    auto moveTo = [&](int w, int y) { s.move(w, s.x(w), y); };

    // The introduction and the rewards line stack in their box.
    const int intro = part(kIntro), rewards = part(kRewards), introBox = part(kIntroBox);
    s.fitHeightToText(intro);
    s.fitHeightToText(rewards);
    moveTo(rewards, bottom(intro) - 2);
    moveTo(part(kRewardsIcon), s.y(rewards) + 4);
    s.resize(introBox, s.width(introBox), bottom(rewards) - s.y(introBox));

    // The level, under its line, on its picture.
    const int levelLine = part(kLevelLine), level = part(kLevel);
    moveTo(levelLine, bottom(introBox) + 3);
    s.setText(levelLine, content.levelLine);
    s.fitHeightToText(levelLine);
    moveTo(level, bottom(levelLine));
    s.setText(level, content.level);
    moveTo(part(kLevelBox), s.y(level));
    int last = bottom(level);

    // The lifetime want, when the Sim has one: its icon (with a check mark once fulfilled), name and
    // blurb. The section grows with a long blurb and never shrinks back.
    const int lifetimeLine = part(kLifetimeLine), section = part(kLifetimeSection);
    s.setVisible(lifetimeLine, content.lifetime.has_value());
    s.setVisible(section, content.lifetime.has_value());
    if (content.lifetime) {
        moveTo(lifetimeLine, last - 4);
        s.setText(lifetimeLine, content.lifetimeLine);
        s.fitHeightToText(lifetimeLine);
        moveTo(section, bottom(lifetimeLine) - 3);
        const int icon = part(kLifetimeIcon);
        const auto picture = content.lifetime->icon != 0 ? s.data().image(kImages, content.lifetime->icon) : std::nullopt;
        const bool hasIcon = picture && picture->width > 0;
        s.setVisible(icon, hasIcon);
        s.setVisible(part(kCheckMark), hasIcon && content.lifetime->fulfilled);
        if (hasIcon) {
            const auto w = static_cast<std::uint32_t>(s.width(icon)), h = static_cast<std::uint32_t>(s.height(icon));
            s.setImage(icon, ts2::content::placed(*picture, w, h, (static_cast<int>(w) - static_cast<int>(picture->width)) / 2,
                                                  (static_cast<int>(h) - static_cast<int>(picture->height)) / 2));
        }
        const int name = part(kLifetimeName), blurb = part(kLifetimeBlurb);
        s.setText(name, content.lifetime->name);
        s.fitHeightToText(name);
        moveTo(blurb, bottom(name) - 8);
        s.setText(blurb, content.lifetime->blurb);
        s.fitHeightToText(blurb);
        if (bottom(blurb) > kSectionMinHeight) {
            s.resize(section, s.width(section), bottom(blurb));
        }
        last = bottom(section);
    }

    // The tip at the bottom, on its box.
    const int tip = part(kTip), tipBox = part(kTipBox);
    moveTo(tip, last + 9);
    s.fitHeightToText(tip);
    s.move(tipBox, s.x(tip), s.y(tip));
    s.resize(tipBox, s.width(tip), s.height(tip));

    return bottom(tip);
}

} // namespace app
