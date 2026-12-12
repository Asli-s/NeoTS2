#include "lifetime_wants.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "formats/hash.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kItem = 0x49065095, kWantBackground = 1, kFearBackground = 2, kPowerBurst = 3, kIcon = 4, kBadge = 5, kButton = 6;
constexpr std::uint32_t kIconShape = 0x000B2011;
constexpr std::uint32_t kLiveText = 0x7F96C284, kTexts = 0x91;

struct Lines {
    int flag;
    std::uint32_t title, description;
};
constexpr std::array<Lines, 8> kLines{{{1, 13, 6}, {2, 9, 1}, {4, 11, 3}, {0x10, 10, 2}, {0x20, 12, 4}, {0x40, 14, 7}, {0x80, 40, 42}, {0x100, 41, 43}}};

// The name of a want without a target. A few have only the other name.
std::string nameOf(ts2::content::UiData& data, std::uint32_t stringSet) {
    constexpr std::uint32_t kNameRow = 1, kPlainNameRow = 3;
    const std::uint32_t texts = ts2::hash::groupId("Wants");
    const std::string name = data.text(texts, stringSet << 16 | kPlainNameRow);
    return name.empty() ? data.text(texts, stringSet << 16 | kNameRow) : name;
}

} // namespace

std::string wantTip(ts2::content::UiData& data, const std::string& name, std::int32_t aspiration, std::int32_t influence) {
    constexpr std::uint32_t kLabels = 0x9F, kAspirationLabel = 0xE, kInfluenceLabel = 0xD;
    std::string tip = name;
    for (const auto& [label, points] : {std::pair{kAspirationLabel, aspiration}, std::pair{kInfluenceLabel, influence}}) {
        if (points != 0) {
            tip += "\n" + std::string(points > 0 ? "+" : "") + ts2::content::groupedNumber(points) + " " + data.text(kLiveText, kLabels << 16 | label);
        }
    }
    return tip;
}

AspirationText aspirationText(ts2::content::UiData& data, int flag) {
    const auto it = std::find_if(kLines.begin(), kLines.end(), [&](const Lines& l) { return l.flag == flag; });
    return it == kLines.end() ? AspirationText{}
                              : AspirationText{data.text(kLiveText, kTexts << 16 | it->title), data.text(kLiveText, kTexts << 16 | it->description)};
}

std::vector<LifetimeWant> lifetimeWants(const ts2::content::WantDefinitions& wants, int flag) {
    std::vector<LifetimeWant> out;
    const auto goals = wants.lifetimeGoals.find(flag);
    if (goals == wants.lifetimeGoals.end()) {
        return out;
    }
    for (const std::uint32_t guid : goals->second) {
        const auto it = wants.byGuid.find(guid);
        if (it == wants.byGuid.end() || it->second.primaryIcon == 0) {
            continue;
        }
        // A want not yet held has no argument, so only one that takes none shows its badge.
        const auto& d = it->second;
        constexpr std::uint32_t kNoBadge = 0xC0050000;
        const bool badge = d.secondaryIcon != 0 && d.secondaryIcon != kNoBadge && d.argument == ts2::content::WantArgument::None;
        out.push_back({d.primaryIcon, badge ? d.secondaryIcon : 0, d.isFear, d.level == ts2::content::WantLevel::Power, d.stringSet,
                       d.score, d.influence});
    }
    return out;
}

void showLifetimeWants(ts2::ui::Screen& screen, int area, const std::vector<LifetimeWant>& wants, int columns, int rows, int marginX,
                       int marginY, std::vector<int>& items) {
    if (area < 0 || columns <= 0 || rows <= 0) {
        return;
    }
    int stepX = 0, stepY = 0, left = 0;
    const std::size_t shown = std::min(wants.size(), static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows));
    for (std::size_t i = 0; i < shown; ++i) {
        const auto& want = wants[i];
        const int item = screen.load(kScripts, kItem, 0, 0, area);
        if (item < 0) {
            break;
        }
        if (stepX == 0) {
            stepX = screen.width(item) + marginX;
            stepY = screen.height(item) + marginY;
            left = std::max(0, (screen.width(area) - columns * stepX + marginX) / 2);
        }
        const int column = static_cast<int>(i) % columns, row = static_cast<int>(i) / columns;
        screen.move(item, left + column * stepX, row * stepY);
        screen.setVisible(screen.find(item, kWantBackground), !want.fear);
        screen.setVisible(screen.find(item, kFearBackground), want.fear);
        screen.setVisible(screen.find(item, kPowerBurst), want.power);
        const int icon = screen.find(item, kIcon), badge = screen.find(item, kBadge);
        const auto picture = want.icon != 0 ? screen.data().image(kImages, want.icon) : std::nullopt;
        screen.setVisible(icon, picture.has_value());
        if (picture) {
            // The icon keeps its own size in the middle of its window and is cut to the window's picture.
            if (const auto shape = screen.data().image(kImages, kIconShape)) {
                const auto middle = [](std::uint32_t room, std::uint32_t size) { return (static_cast<int>(room) - static_cast<int>(size)) / 2; };
                screen.setImage(icon, ts2::content::masked(ts2::content::placed(*picture, shape->width, shape->height, middle(shape->width, picture->width),
                                                                                middle(shape->height, picture->height)),
                                                           *shape));
            } else {
                screen.setImage(icon, *picture);
            }
        }
        const auto badgePicture = want.badge != 0 ? screen.data().image(kImages, want.badge) : std::nullopt;
        screen.setVisible(badge, badgePicture.has_value());
        if (badgePicture) {
            screen.setImage(badge, *badgePicture);
        }
        const int button = screen.find(item, kButton);
        screen.setEnabled(button, false);
        screen.setTip(button, wantTip(screen.data(), nameOf(screen.data(), want.stringSet), want.aspiration, want.influence));
        items.push_back(item);
    }
}

} // namespace app
