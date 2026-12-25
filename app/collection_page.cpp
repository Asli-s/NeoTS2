#include "collection_page.hpp"

#include "content/ui_meters.hpp"
#include "platform/platform.hpp"
#include "scene/buy_collections.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kPrevious = 0x1004, kNext = 0x1005, kArea = 0x1006, kScrollbar = 0x1008;
constexpr std::uint32_t kBarImages = 0x499DB772, kBarThumb = 0xA9200335;
constexpr std::uint32_t kScripts = 0xA99D8A11;
// An icon's cell: a button for each kind of collection, of which one shows, and the icon.
constexpr std::uint32_t kIconCell = 0x8CABEAEE;
constexpr std::uint32_t kBothButton = 0x01, kHomeButton = 0xB1, kCommunityButton = 0xA1, kIcon = 0x02;
constexpr std::uint32_t kButtons[] = {kBothButton, kHomeButton, kCommunityButton};
// The catalog's cell: its background, which holds four 44 pixel frames, its picture and button.
constexpr std::uint32_t kGoodsCell = 0x49063002, kGoodsBackground = 0x01, kGoodsPicture = 0x02, kGoodsButton = 0x03;
constexpr int kGoodsSide = 44;
// The gaps between cells, the scripts' kCollapsedThumbMargin constants.
constexpr int kGapX = 2, kGapY = 6;

std::uint32_t buttonOf(std::uint32_t kind) {
    return kind == ts2::scene::kHomeCollection ? kHomeButton : kind == ts2::scene::kCommunityCollection ? kCommunityButton : kBothButton;
}

} // namespace

void CollectionPage::attach(ts2::ui::Screen& screen, int window, const Look& look) {
    *this = {};
    if (window < 0 || screen.find(window, kArea) < 0) {
        return;
    }
    screen_ = &screen;
    window_ = window;
    look_ = look;
    screen.setVisible(screen.find(window, kArea), true);
    bar_.attach(screen, screen.find(window, kScrollbar), kBarImages, look.barTrack, kBarThumb, true);
    layCells();
    showPage();
}

// The page has the columns its entries need, no fewer than the script's and no more than fit, and
// they stand in the middle of the area.
void CollectionPage::layCells() {
    auto& s = *screen_;
    const int area = s.find(window_, kArea);
    const auto load = [&] {
        const int cell = s.load(kScripts, look_.goods ? kGoodsCell : kIconCell, 0, 0, area);
        if (look_.goods && cell >= 0) {
            // The second frame is the blue one the catalog's goods have.
            s.setImagePart(s.find(cell, kGoodsBackground), {kGoodsSide, 0, 2 * kGoodsSide, kGoodsSide});
        }
        return cell;
    };
    if (cells_.empty()) {
        const int first = load();
        if (first < 0) {
            screen_ = nullptr;
            return;
        }
        cells_.push_back(first);
    }
    const int stepX = s.width(cells_[0]) + kGapX, stepY = s.height(cells_[0]) + kGapY;
    const int fitting = std::max(1, s.width(area) / std::max(1, stepX));
    const auto rows = static_cast<std::size_t>(look_.rows);
    const auto needed = std::min((entries_.size() + rows - 1) / rows, static_cast<std::size_t>(fitting));
    const int columns = std::min(std::max(static_cast<int>(needed), look_.columns), fitting);
    const auto count = static_cast<std::size_t>(columns * look_.rows);
    while (cells_.size() > count) {
        s.remove(cells_.back());
        cells_.pop_back();
    }
    while (cells_.size() < count) {
        cells_.push_back(load());
    }
    pictured_.assign(count, false);
    const int left = (s.width(area) - (columns * stepX - kGapX)) / 2, top = (s.height(area) - (look_.rows * stepY - kGapY)) / 2;
    for (int i = 0; i < static_cast<int>(count); ++i) {
        s.move(cells_[static_cast<std::size_t>(i)], left + (i % columns) * stepX, top + (i / columns) * stepY);
    }
}

void CollectionPage::setEntries(std::vector<Entry> entries) {
    entries_ = std::move(entries);
    if (screen_ != nullptr) {
        layCells();
    }
    choose(chosen());
}

std::optional<std::size_t> CollectionPage::chosen() const {
    const auto it = std::ranges::find_if(entries_, [&](const Entry& e) { return e.id == chosen_; });
    return it != entries_.end() ? std::optional(static_cast<std::size_t>(it - entries_.begin())) : std::nullopt;
}

void CollectionPage::choose(std::optional<std::size_t> place) {
    const bool there = place && *place < entries_.size();
    chosen_ = there ? std::optional(entries_[*place].id) : std::nullopt;
    if (there && !cells_.empty()) {
        page_ = static_cast<int>(*place / cells_.size());
    }
    page_ = std::clamp(page_, 0, std::max(0, pages() - 1));
    showPage();
}

int CollectionPage::pages() const {
    return cells_.empty() ? 0 : static_cast<int>((entries_.size() + cells_.size() - 1) / cells_.size());
}

bool CollectionPage::clicked(int window) {
    if (screen_ == nullptr || cells_.empty()) {
        return false;
    }
    const int parent = screen_->parent(window);
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const std::size_t place = static_cast<std::size_t>(page_) * cells_.size() + i;
        if (parent == cells_[i] && place < entries_.size() && entries_[place].enabled) {
            choose(place);
            return true;
        }
    }
    const std::uint32_t id = screen_->id(window);
    if (parent == window_ && (id == kPrevious || id == kNext)) {
        page_ = std::clamp(page_ + (id == kNext ? 1 : -1), 0, std::max(0, pages() - 1));
        showPage();
    }
    return false;
}

void CollectionPage::showCell(std::size_t cell, std::size_t place) {
    auto& s = *screen_;
    const Entry& e = entries_[place];
    const bool isChosen = e.id == chosen_;
    if (look_.goods) {
        const int button = s.find(cells_[cell], kGoodsButton);
        s.setEnabled(button, e.enabled);
        s.setChecked(button, isChosen);
        s.setVisible(s.find(cells_[cell], kGoodsPicture), false);
        return;
    }
    for (const std::uint32_t id : kButtons) {
        const int button = s.find(cells_[cell], id);
        s.setVisible(button, id == buttonOf(e.kind));
        s.setEnabled(button, e.enabled);
        s.setChecked(button, isChosen);
        s.setTip(button, e.name);
    }
    const int icon = s.find(cells_[cell], kIcon);
    s.setVisible(icon, e.icon.has_value());
    if (e.icon) {
        // An icon of another size, as a player's own can be, is fitted to the window.
        const auto w = static_cast<std::uint32_t>(s.width(icon)), h = static_cast<std::uint32_t>(s.height(icon));
        const bool fits = e.icon->width == w && e.icon->height == h;
        s.setImage(icon, fits ? *e.icon : ts2::content::cubicScaled(*e.icon, w, h));
    }
}

void CollectionPage::showPage() {
    if (screen_ == nullptr || cells_.empty()) {
        return;
    }
    auto& s = *screen_;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const std::size_t at = static_cast<std::size_t>(page_) * cells_.size() + i;
        s.setVisible(cells_[i], at < entries_.size());
        pictured_[i] = false;
        if (at < entries_.size()) {
            showCell(i, at);
        }
    }
    s.setVisible(s.find(window_, kPrevious), page_ > 0);
    s.setVisible(s.find(window_, kNext), page_ + 1 < pages());
    bar_.set(s, pages(), 1, page_);
}

void CollectionPage::showPictures(const std::function<const ts2::tga::Pixels*(std::size_t place)>& picture) {
    if (screen_ == nullptr || !look_.goods) {
        return;
    }
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const std::size_t at = static_cast<std::size_t>(page_) * cells_.size() + i;
        if (at >= entries_.size() || pictured_[i]) {
            continue;
        }
        if (const auto* pixels = picture(at)) {
            const int window = screen_->find(cells_[i], kGoodsPicture);
            screen_->setImage(window, *pixels);
            screen_->setVisible(window, true);
            pictured_[i] = true;
        }
    }
}

void CollectionPage::followBar() {
    if (page_ != bar_.value()) {
        page_ = bar_.value();
        showPage();
    }
}

void CollectionPage::mouseAt(int x, int y) {
    if (screen_ != nullptr && !cells_.empty()) {
        bar_.mouseMove(*screen_, x, y);
        followBar();
    }
}

void CollectionPage::mouseButton(int x, int y, bool down) {
    if (screen_ == nullptr || cells_.empty()) {
        return;
    }
    if (down) {
        bar_.mouseDown(*screen_, x, y, ts2::platform::ticksNs() / 1'000'000);
    } else {
        bar_.mouseUp(*screen_, x, y);
    }
    followBar();
}

void CollectionPage::tick() {
    if (screen_ != nullptr && !cells_.empty() && bar_.tick(*screen_, ts2::platform::ticksNs() / 1'000'000)) {
        followBar();
    }
}

} // namespace app
