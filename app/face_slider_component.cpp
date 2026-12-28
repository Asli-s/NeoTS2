#include "face_slider_component.hpp"

#include "overlay_rows.hpp"
#include "scene/face_sliders.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kGrid = 0x4011, kNextPage = 0x4009, kPreviousPage = 0x4008, kPageBar = 0xEC8D06FF, kConstants = 0xACA51846;
constexpr std::uint32_t kItemScript = 0xCB980E52, kLeftPicture = 1, kRightPicture = 2, kSlider = 3, kCaption = 5;
// The slider's picture holds its track, then its thumb. Widths are in pixels.
constexpr std::uint32_t kSliderPicture = 0xCA200785;
constexpr int kTrackWidth = 87, kThumbWidth = 29, kPictureWidth = 116, kCap = 6;

int addPicture(ts2::ui::Screen& screen, int parent, int w, int h, const std::array<int, 4>& part) {
    const ts2::ui::Window window{{{"iid", "IGZWinGen"},
                                  {"winflag_visible", "yes"},
                                  {"winflag_ignoremouse", "yes"},
                                  {"paint", "yes"},
                                  {"area", std::format("(0,0,{},{})", w, h)},
                                  {"image", std::format("{{{:08x},{:08x}}}", kImages, kSliderPicture)}},
                                 {}};
    const int made = screen.addWindows({window}, 0, 0, parent);
    if (made >= 0) {
        screen.setImagePart(made, part);
    }
    return made;
}

} // namespace

int addSliderPictures(ts2::ui::Screen& screen, int slider) {
    if (slider < 0) {
        return -1;
    }
    const int w = screen.width(slider), h = screen.height(slider);
    addPicture(screen, slider, kCap, h, {0, 0, kCap, h});
    const int middle = addPicture(screen, slider, w - 2 * kCap, h, {kCap, 0, kTrackWidth - kCap, h});
    const int right = addPicture(screen, slider, kCap, h, {kTrackWidth - kCap, 0, kTrackWidth, h});
    screen.move(middle, kCap, 0);
    screen.move(right, w - kCap, 0);
    return addPicture(screen, slider, kThumbWidth, h, {kTrackWidth, 0, kPictureWidth, h});
}

void placeSliderThumb(ts2::ui::Screen& screen, int slider, int thumb, float share) {
    if (thumb >= 0) {
        const int room = screen.width(slider) - kThumbWidth;
        screen.move(thumb, static_cast<int>(share * static_cast<float>(room) + 0.001f), 0);
    }
}

float sliderShareAt(const ts2::ui::Screen& screen, int slider, int x) {
    const int room = std::max(1, screen.width(slider) - kThumbWidth);
    return static_cast<float>(std::clamp(x - screen.position(slider)[0] - kThumbWidth / 2, 0, room)) / static_cast<float>(room);
}

bool overWindow(const ts2::ui::Screen& screen, int window, int x, int y) {
    if (window < 0) {
        return false;
    }
    const auto at = screen.position(window);
    return x >= at[0] && x < at[0] + screen.width(window) && y >= at[1] && y < at[1] + screen.height(window);
}

void FaceSliderComponent::attach(ts2::ui::Screen& screen, int component) {
    clear();
    screen_ = &screen;
    component_ = component;
    if (component_ < 0) {
        return;
    }
    const int table = screen.find(component_, kConstants);
    const auto constants = table >= 0 ? screen.childTexts(table) : std::vector<std::string>{};
    part_ = ts2::ui::Screen::constantOf(constants, "kCAFModifiersValidGroup", -1);
    columns_ = static_cast<std::size_t>(std::max(1, ts2::ui::Screen::constantOf(constants, "kCAFModifiersGridNumColumns", 2)));
    perPage_ = static_cast<std::size_t>(std::max(1, ts2::ui::Screen::constantOf(constants, "kCAFModifiersGridNumPerPage", 6)));
    itemScript_ = tableNumber(constants, "kModifierThumbnailScript", kItemScript);
    reversed_ = std::ranges::find(constants, "kCAFModifiersReversed=true") != constants.end();
    screen.setVisible(screen.find(component_, kPageBar), false);
}

void FaceSliderComponent::clear() {
    if (screen_ != nullptr) {
        for (const auto& s : shown_) {
            screen_->remove(s.item);
        }
    }
    shown_.clear();
    items_.clear();
    first_ = 0;
    held_.reset();
    moved_.reset();
    released_ = false;
    component_ = -1;
}

void FaceSliderComponent::setItems(ts2::ui::Screen& screen, std::vector<Item> items) {
    const bool same = items.size() == items_.size() &&
                      std::equal(items.begin(), items.end(), items_.begin(), [](const Item& a, const Item& b) { return a.family == b.family; });
    items_ = std::move(items);
    if (!same) {
        first_ = 0;
    }
    showPage(screen);
}

void FaceSliderComponent::showPage(ts2::ui::Screen& screen) {
    if (component_ < 0) {
        return;
    }
    for (const auto& s : shown_) {
        screen.remove(s.item);
    }
    shown_.clear();
    held_.reset();
    const int grid = screen.find(component_, kGrid);
    if (grid >= 0) {
        const int cellWidth = screen.width(grid) / static_cast<int>(columns_);
        const std::size_t last = std::min(items_.size(), first_ + perPage_);
        for (std::size_t i = first_; i < last; ++i) {
            const int item = screen.load(kScripts, itemScript_, 0, 0, grid);
            if (item < 0) {
                continue;
            }
            const std::size_t at = i - first_;
            screen.move(item, static_cast<int>(at % columns_) * cellWidth + (cellWidth - screen.width(item)) / 2,
                        static_cast<int>(at / columns_) * screen.height(item));
            const std::size_t left = reversed_ ? 1 : 0;
            for (const auto [window, side] : {std::pair{kLeftPicture, left}, std::pair{kRightPicture, 1 - left}}) {
                screen.setEnabled(screen.find(item, window), items_[i].enabled);
                screen.setTip(screen.find(item, window), items_[i].tips[side]);
                if (const auto picture = screen.data().image(kImages, items_[i].images[side]); picture) {
                    screen.setImage(screen.find(item, window), *picture);
                }
            }
            // The game gives sliders no caption, only the pictures' tooltips.
            screen.setVisible(screen.find(item, kCaption), false);
            Shown shown{item, screen.find(item, kSlider), -1, i};
            shown.thumb = addSliderPictures(screen, shown.slider);
            placeThumb(shown);
            shown_.push_back(shown);
        }
    }
    screen.setVisible(screen.find(component_, kNextPage), items_.size() > first_ + perPage_);
    screen.setVisible(screen.find(component_, kPreviousPage), first_ != 0);
}

int FaceSliderComponent::positionOf(const Item& item) const {
    const int position = ts2::scene::sliderPosition(item.value, item.negativeLimit, item.positiveLimit);
    return reversed_ ? -position : position;
}

float FaceSliderComponent::valueAt(const Item& item, int position) const {
    return ts2::scene::sliderValue(reversed_ ? -position : position, item.negativeLimit, item.positiveLimit);
}

void FaceSliderComponent::placeThumb(const Shown& shown) {
    if (screen_ == nullptr || shown.thumb < 0) {
        return;
    }
    const auto& item = items_[shown.index];
    placeSliderThumb(*screen_, shown.slider, shown.thumb,
                     static_cast<float>(positionOf(item) + ts2::scene::kSliderEnd) / (2.0f * ts2::scene::kSliderEnd));
}

std::optional<FaceSliderComponent::Change> FaceSliderComponent::clicked(ts2::ui::Screen& screen, int window) {
    if (component_ < 0 || window < 0) {
        return std::nullopt;
    }
    const auto id = screen.id(window);
    if (screen.parent(window) == component_ && id == kNextPage && first_ + perPage_ < items_.size()) {
        first_ += perPage_;
        showPage(screen);
        return std::nullopt;
    }
    if (screen.parent(window) == component_ && id == kPreviousPage && first_ > 0) {
        first_ -= std::min(first_, perPage_);
        showPage(screen);
        return std::nullopt;
    }
    for (const auto& s : shown_) {
        if (screen.parent(window) != s.item || (id != kLeftPicture && id != kRightPicture) || !items_[s.index].enabled) {
            continue;
        }
        // A step lands on the slider's track, so the value is the one its position shows.
        auto& item = items_[s.index];
        const float stepped = item.value + ((id == kLeftPicture) != reversed_ ? -ts2::scene::kPictureStep : ts2::scene::kPictureStep);
        const int position = ts2::scene::sliderPosition(stepped, item.negativeLimit, item.positiveLimit);
        item.value = ts2::scene::sliderValue(position, item.negativeLimit, item.positiveLimit);
        placeThumb(s);
        return Change{item.family, item.value};
    }
    return std::nullopt;
}

// The thumb's middle follows the mouse, snapped to the middle near 0.
void FaceSliderComponent::dragTo(int x) {
    const auto& s = shown_[*held_];
    auto& item = items_[s.index];
    const int position = ts2::scene::snappedPosition(static_cast<int>(sliderShareAt(*screen_, s.slider, x) * 2.0f * ts2::scene::kSliderEnd + 0.001f) -
                                                     ts2::scene::kSliderEnd);
    const float value = valueAt(item, position);
    if (value != item.value) {
        item.value = value;
        moved_ = Change{item.family, value};
    }
    placeThumb(s);
}

bool FaceSliderComponent::mouseEvent(const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    if (component_ < 0 || screen_ == nullptr || !screen_->visible(component_)) {
        return false;
    }
    const bool left = e.button == ts2::platform::MouseButton::Left;
    if (e.type == Type::MouseDown && left) {
        for (std::size_t i = 0; i < shown_.size(); ++i) {
            const int slider = shown_[i].slider;
            if (slider < 0 || !items_[shown_[i].index].enabled) {
                continue;
            }
            if (overWindow(*screen_, slider, x, y)) {
                held_ = i;
                dragTo(x);
                return true;
            }
        }
        return false;
    }
    if (!held_) {
        return false;
    }
    if (e.type == Type::MouseMotion) {
        dragTo(x);
    } else if (e.type == Type::MouseUp && left) {
        held_.reset();
        released_ = true;
    }
    return true;
}

} // namespace app
