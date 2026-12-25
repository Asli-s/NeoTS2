#include "behavior_page.hpp"

#include "content/ui_text.hpp"
#include "content/ui_meters.hpp"

namespace app {

namespace {

constexpr std::uint32_t kPage = 0x3A000000, kList = 0x1000, kEmptyText = 0x3151E9E4;
constexpr std::uint32_t kCellScript = 0xFEED2016;
// A cell's picture, the buttons with the tips of the behavior and of its opposite, and its bar.
constexpr std::uint32_t kPicture = 2, kNameTip = 3, kOppositeTip = 4, kBar = 0xAA, kBarFill = 3;
constexpr std::uint32_t kImages = 0x499DB772, kFillPicture = 0xFEED2075, kGradientPicture = 0xFEED2085;
constexpr int kLeast = -1000, kMost = 1000;
// The Live text table 0xE8's first line, "name|description" in the behaviors' popup.
constexpr std::uint32_t kLiveText = 0x7F96C284, kTip = 0xE8 << 16 | 1;

} // namespace

void BehaviorPage::attach(ts2::ui::Screen& screen, int content) {
    const int page = screen.find(content, kPage);
    attach(screen, page, screen.find(page, kList));
}

void BehaviorPage::attach(ts2::ui::Screen& screen, int page, int list) {
    screen_ = &screen;
    behaviors_.clear();
    petName_.clear();
    cells_.attach(screen, list, kCellScript, CellList::Place::Centred);
    emptyText_ = screen.find(page, kEmptyText);
    emptyFormat_ = emptyText_ >= 0 ? screen.text(emptyText_) : std::string();
    fill_ = screen.data().image(kImages, kFillPicture).value_or(ts2::tga::Pixels{});
    gradient_ = screen.data().image(kImages, kGradientPicture).value_or(ts2::tga::Pixels{});
}

void BehaviorPage::show(const std::vector<Behavior>& behaviors, const std::string& petName, const Picture& picture) {
    if (screen_ == nullptr || (behaviors == behaviors_ && petName == petName_ && !cells_.turned())) {
        return;
    }
    auto& s = *screen_;
    behaviors_ = behaviors;
    petName_ = petName;
    if (emptyText_ >= 0) {
        s.setText(emptyText_, ts2::content::formatted(emptyFormat_, {petName}));
        s.setVisible(emptyText_, behaviors_.empty());
    }
    const std::string tip = s.data().text(kLiveText, kTip);
    cells_.show(behaviors_.size(), [&](int cell, std::size_t index) {
        const Behavior& behavior = behaviors_[index];
        const int window = s.find(cell, kPicture);
        const auto* shown = window >= 0 ? picture(behavior.type, static_cast<std::uint32_t>(s.width(window))) : nullptr;
        s.setVisible(window, shown != nullptr);
        if (shown != nullptr) {
            s.setImage(window, *shown);
        }
        s.setTip(s.find(cell, kNameTip), ts2::content::formatted(tip, {behavior.name, behavior.description}));
        s.setTip(s.find(cell, kOppositeTip),
                 behavior.opposite.empty() ? std::string() : ts2::content::formatted(tip, {behavior.opposite, behavior.oppositeDescription}));
        const int column = ts2::content::meterRow(behavior.value, kLeast, kMost, static_cast<int>(gradient_.width));
        s.setImage(s.find(s.find(cell, kBar), kBarFill), ts2::content::paintColumns(fill_, gradient_, column));
    });
}

} // namespace app
