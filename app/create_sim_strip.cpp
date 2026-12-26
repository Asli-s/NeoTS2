#include "create_sim_strip.hpp"

#include "overlay_rows.hpp"
#include "scene/catalog_bins.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kStrip = 0x0CFD6EC6, kAllPicture = 0x2CFD70DE;
constexpr std::uint32_t kAll = 0x6CFD0000, kCollections = 0x6CFD0001, kAllBreeds = 0x11D4A77C;
constexpr std::uint32_t kNew = 0xF001, kDelete = 0xF002, kAdd = 0xECFD6F92, kRemove = 0xCDEBBAEC;

} // namespace

void CreateSimStrip::attach(ts2::ui::Screen& screen, int page, std::uint32_t kind) {
    page_ = page;
    kind_ = kind;
    alwaysShown_ = kind == ts2::scene::kBreedCollectionKind;
    strip_ = page >= 0 ? screen.find(page, kStrip) : -1;
    cells_.attach(screen, strip_, {.columns = 5, .rows = 1, .gapX = 0, .gapY = 0});
    cells_.setEntries(entries_);
    show(screen);
    showButtons(screen, false);
}

std::optional<std::size_t> CreateSimStrip::placeOf(std::optional<std::uint64_t> id) const {
    const auto it = std::ranges::find_if(entries_, [&](const auto& e) { return e.id == id; });
    return it != entries_.end() ? std::optional(static_cast<std::size_t>(it - entries_.begin())) : std::nullopt;
}

void CreateSimStrip::setEntries(ts2::ui::Screen& screen, std::vector<CollectionPage::Entry> entries) {
    entries_ = std::move(entries);
    cells_.setEntries(entries_);
    if (!placeOf(chosen_)) {
        const bool first = collecting_ && !entries_.empty();
        const auto now = first ? std::optional(entries_.front().id) : std::nullopt;
        changed_ = changed_ || now != chosen_;
        chosen_ = now;
    }
    show(screen);
}

void CreateSimStrip::showAll(ts2::ui::Screen& screen) {
    changed_ = changed_ || alwaysShown_ || collecting();
    collecting_ = false;
    chosen_.reset();
    show(screen);
}

void CreateSimStrip::choose(ts2::ui::Screen& screen, std::uint64_t id) {
    if (placeOf(id)) {
        chosen_ = id;
        changed_ = true;
        show(screen);
    }
}

void CreateSimStrip::show(ts2::ui::Screen& screen) {
    cells_.choose(placeOf(chosen_));
    screen.setChecked(screen.find(page_, kAllBreeds), !chosen_);
    if (!alwaysShown_) {
        screen.setChecked(screen.find(page_, kAll), !collecting_);
        screen.setChecked(screen.find(page_, kCollections), collecting_);
        screen.setVisible(screen.find(page_, kAllPicture), !collecting_);
        screen.setVisible(strip_, collecting_);
    }
}

void CreateSimStrip::showButtons(ts2::ui::Screen& screen, bool picked) {
    screen.setEnabled(screen.find(strip_, kDelete), chosen_.has_value());
    screen.setEnabled(screen.find(page_, kAdd), picked && !entries_.empty());
    const int remove = screen.find(page_, kRemove);
    screen.setVisible(remove, collecting());
    screen.setEnabled(remove, picked);
    if (collecting()) {
        screen.setVisible(screen.find(page_, kDeleteCustomButton), false);
    }
}

bool CreateSimStrip::takeChanged() {
    return std::exchange(changed_, false);
}

CreateSimStrip::Click CreateSimStrip::clicked(ts2::ui::Screen& screen, int window) {
    if (strip_ < 0 || window < 0 || !screen.visible(page_)) {
        return Click::None;
    }
    if (screen.find(page_, kAdd) == window) {
        return Click::Add;
    }
    if (screen.find(page_, kRemove) == window) {
        return Click::Remove;
    }
    if (window == screen.find(page_, kAllBreeds) || window == screen.find(page_, kAll)) {
        showAll(screen);
        return Click::Taken;
    }
    if (window == screen.find(page_, kCollections)) {
        if (!std::exchange(collecting_, true)) {
            chosen_ = entries_.empty() ? std::nullopt : std::optional(entries_.front().id);
            changed_ = true;
        }
        show(screen);
        return Click::Taken;
    }
    bool inside = false;
    for (int w = screen.parent(window); w >= 0 && !inside; w = screen.parent(w)) {
        inside = w == strip_;
    }
    if (!inside) {
        return Click::None;
    }
    if (const std::uint32_t id = screen.id(window); screen.parent(window) == strip_ && (id == kNew || id == kDelete)) {
        return id == kNew ? Click::New : Click::Delete;
    }
    if (cells_.clicked(window)) {
        auto now = cells_.chosen();
        if (now == placeOf(chosen_)) {
            now = alwaysShown_ ? std::nullopt : std::optional<std::size_t>(0);
        }
        chosen_ = now ? std::optional(entries_[*now].id) : std::nullopt;
        changed_ = true;
        show(screen);
    }
    return Click::Taken;
}

} // namespace app
