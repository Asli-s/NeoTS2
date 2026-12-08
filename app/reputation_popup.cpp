#include "reputation_popup.hpp"

#include "content/ui_text.hpp"

#include <cstdlib>

namespace app {

namespace {

constexpr std::uint32_t kScript = 0xC11F0007;
// The popup's windows: the description, the "%s's Reputation Level is:" line, the level's name, and
// the bar's good (left to right) and bad (right to left) halves, each filled by its child 3.
constexpr std::uint32_t kDescription = 0xA3, kLevelLine = 0xA004, kLevel = 0xA006, kGood = 0x1001, kBad = 0x1002, kFill = 3;
// Live text 0x333: the title, the description, the level line, then the eleven levels as
// "name|reputation", worst first.
constexpr std::uint32_t kLiveText = 0x7F96C284, kTexts = 0x333;
constexpr std::uint32_t kDescriptionLine = 2, kLevelLineText = 3, kFirstLevel = 4;
constexpr int kLevels = 11;
// The halves run from 0 to 100.
constexpr int kTop = 100;

} // namespace

void ReputationPopup::attach(ts2::ui::Screen& screen, int page) {
    screen_ = &screen;
    popup_.attach(screen, page, kScript);
}

void ReputationPopup::show(int button, int reputation, const std::string& firstName) {
    popup_.show(button, [&](int popup) { fill(popup, reputation, firstName); });
}

// A level below 0 is the Sim's while its reputation is at most the level's. From 0 up it is the
// Sim's while the reputation is under the level's plus 20, and the last level takes the rest.
void ReputationPopup::fill(int popup, int reputation, const std::string& firstName) {
    auto& s = *screen_;
    auto part = [&](std::uint32_t id) { return s.find(popup, id); };
    auto text = [&](std::uint32_t line) { return s.data().text(kLiveText, kTexts << 16 | line); };
    if (!barsMade_) {
        barsMade_ = true;
        const int good = part(kGood), bad = part(kBad);
        good_ = MeterBar(s, good >= 0 ? s.find(good, kFill) : -1, 0xC11F100C, false, kTop);
        bad_ = MeterBar(s, bad >= 0 ? s.find(bad, kFill) : -1, 0xC11F100B, false, kTop, true);
    }
    s.setText(part(kDescription), text(kDescriptionLine));
    s.setText(part(kLevelLine), ts2::content::formatted(text(kLevelLineText), {firstName}));
    const auto value = static_cast<std::int16_t>(reputation);
    for (int i = 0; i < kLevels; ++i) {
        const std::string line = text(kFirstLevel + static_cast<std::uint32_t>(i));
        const std::size_t bar = line.find('|');
        const auto needed = static_cast<std::int16_t>(bar == std::string::npos ? 0 : std::strtol(line.c_str() + bar + 1, nullptr, 10));
        const bool level = needed < 0 ? value <= needed : value < needed + 20 || i == kLevels - 1;
        if (level) {
            s.setText(part(kLevel), line.substr(0, bar));
            break;
        }
    }
    good_.show(value > 0 ? value : 0, kTop);
    bad_.show(value < 0 ? -value : 0, kTop);
}

} // namespace app
