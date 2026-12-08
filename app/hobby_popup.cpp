#include "hobby_popup.hpp"

#include "content/ui_text.hpp"

#include <array>
#include <cstdlib>
#include <string_view>
#include <vector>

namespace app {

namespace {

constexpr std::uint32_t kScript = 0x0BB40014;
// In the hobbies page, the anchor the popup's pointer stands on.
constexpr std::uint32_t kAnchor = 0x1007;
// The popup's windows: the hobby's name, its description, the title line and the title, the
// unlockables' heading and box, the Hobby Club line and the hobby's picture strip. The unlockables
// are two columns of five texts.
constexpr std::uint32_t kName = 0xA0, kDescriptionBox = 0xA1, kDescription = 0xA2, kTitleLine = 0xA3, kTitle = 0xA5,
                        kUnlockablesHeading = 0xA6, kUnlockablesBox = 0xA7, kClub = 0xA8, kPicture = 0xA9;
constexpr std::uint32_t kLeftColumn = 0xB0, kRightColumn = 0xB5;
constexpr int kRows = 5;

// Live texts: each hobby's tip (table 0xF3) is "name|description|Hobby Club|picture||popup", its
// titles (tables 0x100 on) and unlockables (tables 0xF5 on) are "text|enthusiasm needed".
constexpr std::uint32_t kLiveText = 0x7F96C284, kHobbyTexts = 0xF2, kTips = 0xF3, kTitles = 0x100, kUnlockables = 0xF5;
constexpr std::uint32_t kNotMember = 0x0F, kClubLine = 0x10, kTitleLineText = 0x11;
constexpr std::uint32_t kImages = 0x499DB772;

// Unlockables the Sim's enthusiasm reaches are dark blue, the others grey.
constexpr std::array<float, 4> kReached{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kNotReached{128 / 255.0f, 128 / 255.0f, 128 / 255.0f, 1};

std::vector<std::string_view> fields(std::string_view text) {
    std::vector<std::string_view> out;
    for (std::size_t start = 0;;) {
        const std::size_t bar = text.find('|', start);
        out.push_back(text.substr(start, bar == std::string_view::npos ? std::string_view::npos : bar - start));
        if (bar == std::string_view::npos) {
            return out;
        }
        start = bar + 1;
    }
}

// A "text|number" line: its text and the number after the first bar.
struct Step {
    std::string text;
    int needed = 0;
};
Step step(const std::string& line) {
    const std::size_t bar = line.find('|');
    if (bar == std::string::npos) {
        return {line, 0};
    }
    return {line.substr(0, bar), static_cast<int>(std::strtol(line.c_str() + bar + 1, nullptr, 10))};
}

// The game compares enthusiasm with what a step needs unsigned.
bool reaches(int enthusiasm, int needed) { return static_cast<std::uint32_t>(enthusiasm) >= static_cast<std::uint32_t>(needed); }

} // namespace

void HobbyPopup::attach(ts2::ui::Screen& screen, int page) {
    screen_ = &screen;
    popup_.attach(screen, page, kScript, kPicture);
    popup_.setPlace(0, kAnchor);
}

void HobbyPopup::mouseAt(int item, int x, int y) {
    if (screen_ == nullptr) {
        return;
    }
    popup_.setHoverWindow(item);
    popup_.mouseAt(x, y);
}

void HobbyPopup::update(const std::function<Content()>& make) {
    popup_.update([&](int popup) { return fill(popup, make()); });
}

// The popup keeps its script's layout. Only the description, the title line, the unlockables'
// heading and the Hobby Club line are made as high as their texts, in place.
int HobbyPopup::fill(int popup, const Content& content) {
    auto& s = *screen_;
    auto part = [&](std::uint32_t id) { return s.find(popup, id); };
    auto text = [&](std::uint32_t table, int line) { return s.data().text(kLiveText, table << 16 | static_cast<std::uint32_t>(line)); };
    // An empty text keeps the script's.
    auto fitText = [&](int w, const std::string& value) {
        if (w < 0) {
            return;
        }
        s.setWrapped(w, true);
        if (!value.empty()) {
            s.setText(w, value);
        }
        s.fitHeightToText(w);
    };

    // The Hobby Club is only read from a tip with five bars, and the picture follows it.
    const std::string tip = text(kTips, content.hobby + 1);
    const auto f = fields(tip);
    const bool withClub = f.size() == 6;
    auto field = [&](std::size_t i) { return i < f.size() ? std::string(f[i]) : std::string(); };
    const std::string club = withClub ? field(2) : std::string();
    const auto picture = static_cast<std::uint32_t>(std::strtoul(field(withClub ? 3 : 2).c_str(), nullptr, 16));

    s.setText(part(kName), field(0));
    if (part(kDescriptionBox) >= 0) {
        fitText(part(kDescription), field(1));
    }
    fitText(part(kTitleLine), ts2::content::formatted(text(kHobbyTexts, kTitleLineText), {content.firstName}));

    // The title is the last whose enthusiasm the Sim has reached.
    if (const int title = part(kTitle); title >= 0) {
        for (int i = 0; i < 5; ++i) {
            const Step t = step(text(kTitles + static_cast<std::uint32_t>(content.hobby), i + 1));
            if (reaches(content.enthusiasm, t.needed)) {
                s.setText(title, t.text);
            }
        }
    }
    fitText(part(kUnlockablesHeading), {});

    // The unlockables fill the rows two at a time, left then right.
    if (part(kUnlockablesBox) >= 0) {
        for (int row = 0; row < kRows; ++row) {
            for (int column = 0; column < 2; ++column) {
                const int w = part((column == 0 ? kLeftColumn : kRightColumn) + static_cast<std::uint32_t>(row));
                if (w < 0) {
                    continue;
                }
                const Step u = step(text(kUnlockables + static_cast<std::uint32_t>(content.hobby), 2 * row + column + 1));
                s.setText(w, u.text);
                s.setTextColor(w, reaches(content.enthusiasm, u.needed) ? kReached : kNotReached);
            }
        }
    }

    const std::string clubName = content.member ? club : text(kHobbyTexts, kNotMember);
    fitText(part(kClub), ts2::content::formatted(text(kHobbyTexts, kClubLine), {clubName}));

    const int strip = part(kPicture);
    if (strip >= 0 && picture != 0) {
        if (auto image = s.data().image(kImages, picture)) {
            s.setImage(strip, std::move(*image));
        }
    }
    return strip >= 0 ? s.y(strip) + s.height(strip) : s.height(popup);
}

} // namespace app
