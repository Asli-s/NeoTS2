#include "turn_on_dialog.hpp"

#include "content/turn_ons.hpp"
#include "content/ui_meters.hpp"
#include "dialog_fills.hpp"
#include "platform/platform.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xCAFE7000, kItem = 0xCAFE7005, kImages = 0x499DB772;
constexpr std::uint32_t kGrid = 0x1006, kPrevious = 0x1004, kNext = 0x1005, kBar = 0x1008, kConstants = 0x3000;
constexpr std::uint32_t kItemButton = 1, kItemPicture = 2;
constexpr std::uint32_t kBarTrack = 0xAB201675, kBarThumb = 0xA9200335;
constexpr std::uint32_t kUiText = 0x7FA7DC7C;
// Capped so a broken script can't load an unbounded page of items.
constexpr int kMostRows = 16, kMostColumns = 16;

} // namespace

void TurnOnDialog::open(ts2::ui::Screen& screen, int width, int height, int current, std::span<const int> used) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return;
    }
    const auto constants = screen.childTexts(screen.find(root_, kConstants));
    rows_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedRows", 2), 1, kMostRows));
    columns_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedColumns", 3), 1, kMostColumns));
    list_.clear();
    if (current != 0) {
        list_.push_back(current);
    }
    for (int number = 1; number <= ts2::content::kTurnOnCount; ++number) {
        if (std::find(used.begin(), used.end(), number) == used.end()) {
            list_.push_back(number);
        }
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    screen.setVisible(screen.find(root_, kGrid), true);
    bar_.attach(screen, screen.find(root_, kBar), kImages, kBarTrack, kBarThumb, true);
    page_ = 0;
    showPage(screen);
}

void TurnOnDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    items_.clear();
    bar_ = {};
}

void TurnOnDialog::showPage(ts2::ui::Screen& screen) {
    for (const int item : items_) {
        screen.remove(item);
    }
    items_.clear();
    const int grid = screen.find(root_, kGrid);
    const std::size_t size = rows_ * columns_, pages = (list_.size() + size - 1) / size;
    const std::size_t first = page_ * size, last = std::min(list_.size(), first + size);
    for (std::size_t i = first; grid >= 0 && i < last; ++i) {
        const int item = screen.load(kScripts, kItem, 0, 0, grid);
        if (item < 0) {
            break;
        }
        const int w = screen.width(item), h = screen.height(item);
        const int left = (screen.width(grid) - static_cast<int>(columns_) * w) / 2, top = (screen.height(grid) - static_cast<int>(rows_) * h) / 2;
        screen.move(item, left + static_cast<int>((i - first) % columns_) * w, top + static_cast<int>((i - first) / columns_) * h);
        const int picture = screen.find(item, kItemPicture);
        const auto icon = screen.data().image(kImages, ts2::content::turnOnIcon(list_[i]));
        screen.setVisible(picture, icon.has_value());
        if (icon && picture >= 0) {
            screen.setImage(picture, ts2::content::scaled(*icon, static_cast<std::uint32_t>(screen.width(picture)),
                                                          static_cast<std::uint32_t>(screen.height(picture))));
        }
        screen.setTip(screen.find(item, kItemButton), screen.data().text(kUiText, ts2::content::turnOnName(list_[i])));
        items_.push_back(item);
    }
    screen.setVisible(screen.find(root_, kPrevious), page_ > 0);
    screen.setVisible(screen.find(root_, kNext), page_ + 1 < pages);
    bar_.set(screen, static_cast<int>(pages), 1, static_cast<int>(page_));
}

std::optional<int> TurnOnDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    const auto item = std::find(items_.begin(), items_.end(), screen.parent(window));
    if (id == kItemButton && item != items_.end()) {
        return list_[page_ * rows_ * columns_ + static_cast<std::size_t>(item - items_.begin())];
    }
    if (id == kNext && (page_ + 1) * rows_ * columns_ < list_.size()) {
        ++page_;
        showPage(screen);
    } else if (id == kPrevious && page_ > 0) {
        --page_;
        showPage(screen);
    }
    return std::nullopt;
}

void TurnOnDialog::followBar(ts2::ui::Screen& screen) {
    if (const auto page = static_cast<std::size_t>(std::max(0, bar_.value())); page != page_) {
        page_ = page;
        showPage(screen);
    }
}

bool TurnOnDialog::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    const bool left = e.button == ts2::platform::MouseButton::Left, held = bar_.holdsMouse();
    if (e.type == Type::MouseDown && left) {
        bar_.mouseDown(screen, x, y, ts2::platform::ticksNs() / 1'000'000);
    } else if (e.type == Type::MouseMotion) {
        bar_.mouseMove(screen, x, y);
    } else if (e.type == Type::MouseUp && left) {
        bar_.mouseUp(screen, x, y);
    }
    followBar(screen);
    return held || bar_.holdsMouse();
}

void TurnOnDialog::tick(ts2::ui::Screen& screen) {
    if (root_ >= 0 && bar_.tick(screen, ts2::platform::ticksNs() / 1'000'000)) {
        followBar(screen);
    }
}

} // namespace app
