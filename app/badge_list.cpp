#include "badge_list.hpp"

#include "ui/edge_upscale.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772, kBadgeShape = 0xABBA7410;
constexpr std::uint32_t kPrevious = 0x1004, kNext = 0x1005, kBadges = 0x1006, kConstants = 0x3000;
// A cell's mask, whose place the picture takes, and the button over it, which has the tip.
constexpr std::uint32_t kPicture = 2, kButton = 3;
constexpr int kMostColumns = 8, kMostRows = 4;  // no more cells than this from a broken script
constexpr std::uint32_t kUiText = 0x7FA7DC7C, kNames = 0x12F;  // string ids, leakcheck: ok

} // namespace

void BadgeList::attach(ts2::ui::Screen& screen, int page, std::uint32_t cellScript) {
    screen_ = &screen;
    page_ = page;
    cells_.clear();
    badges_.clear();
    first_ = 0;
    shape_ = screen.data().image(kImages, kBadgeShape).value_or(ts2::tga::Pixels{});
    const int area = screen.find(page, kBadges);
    const auto constants = screen.childTexts(screen.find(page, kConstants));
    const int columns = std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedColumns", 1), 1, kMostColumns);
    const int rows = std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedRows", 1), 1, kMostRows);
    for (int i = 0; i < columns * rows && area >= 0; ++i) {
        const int cell = screen.load(kScripts, cellScript, 0, 0, area);
        if (cell < 0) {
            break;
        }
        screen.move(cell, i % columns * screen.width(cell), i / columns * screen.height(cell));
        screen.setVisible(cell, false);
        cells_.push_back(cell);
    }
    stale_ = true;
}

void BadgeList::show(const std::vector<ts2::sim::TalentBadge>& badges, const Picture& picture) {
    if (screen_ == nullptr || (badges == badges_ && !stale_)) {
        return;
    }
    if (badges != badges_) {
        badges_ = badges;
        first_ = 0;
    }
    stale_ = false;
    auto& s = *screen_;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const bool used = first_ + i < badges_.size();
        s.setVisible(cells_[i], used);
        if (!used) {
            continue;
        }
        const ts2::sim::TalentBadge& badge = badges_[first_ + i];
        const int window = s.find(cells_[i], kPicture);
        const ts2::tga::Pixels* shown = picture(badge);
        s.setVisible(window, shown != nullptr);
        if (shown != nullptr) {
            s.setImage(window, shape_.width > 0 ? ts2::ui::cutToShape(*shown, shape_, s.uiSize()) : *shown);
        }
        s.setTip(s.find(cells_[i], kButton), s.data().text(kUiText, kNames << 16 | ts2::sim::talentBadgeName(badge)));
    }
    s.setVisible(s.find(page_, kPrevious), first_ > 0);
    s.setVisible(s.find(page_, kNext), first_ + cells_.size() < badges_.size());
}

bool BadgeList::clicked(int window) {
    if (screen_ == nullptr || screen_->parent(window) != page_) {
        return false;
    }
    const std::uint32_t id = screen_->id(window);
    if (id == kNext && first_ + cells_.size() < badges_.size()) {
        first_ += cells_.size();
    } else if (id == kPrevious) {
        first_ -= std::min(first_, cells_.size());
    }
    stale_ = stale_ || id == kNext || id == kPrevious;
    return id == kNext || id == kPrevious;
}

} // namespace app
