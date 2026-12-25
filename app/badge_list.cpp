#include "badge_list.hpp"

#include "ui/edge_upscale.hpp"

namespace app {

namespace {

constexpr std::uint32_t kImages = 0x499DB772, kBadgeShape = 0xABBA7410;
// A cell's mask, whose place the picture takes, and the button over it, which has the tip.
constexpr std::uint32_t kPicture = 2, kButton = 3;
constexpr std::uint32_t kUiText = 0x7FA7DC7C, kNames = 0x12F;  // string ids, leakcheck: ok

} // namespace

void BadgeList::attach(ts2::ui::Screen& screen, int page, std::uint32_t cellScript) {
    screen_ = &screen;
    badges_.clear();
    shape_ = screen.data().image(kImages, kBadgeShape).value_or(ts2::tga::Pixels{});
    cells_.attach(screen, page, cellScript, CellList::Place::TopLeft);
}

void BadgeList::show(const std::vector<ts2::sim::TalentBadge>& badges, const Picture& picture) {
    if (screen_ == nullptr || (badges == badges_ && !cells_.turned())) {
        return;
    }
    if (badges != badges_) {
        badges_ = badges;
        cells_.toFirstPage();
    }
    auto& s = *screen_;
    cells_.show(badges_.size(), [&](int cell, std::size_t index) {
        const ts2::sim::TalentBadge& badge = badges_[index];
        const int window = s.find(cell, kPicture);
        const ts2::tga::Pixels* shown = picture(badge);
        s.setVisible(window, shown != nullptr);
        if (shown != nullptr) {
            s.setImage(window, shape_.width > 0 ? ts2::ui::cutToShape(*shown, shape_, s.uiSize()) : *shown);
        }
        s.setTip(s.find(cell, kButton), s.data().text(kUiText, kNames << 16 | ts2::sim::talentBadgeName(badge)));
    });
}

} // namespace app
