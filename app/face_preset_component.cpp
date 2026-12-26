#include "face_preset_component.hpp"

#include "overlay_rows.hpp"
#include "plan_outfit_dialog.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kGrid = 0x4011, kNextPage = 0x4009, kPreviousPage = 0x4008, kPageBar = 0xEC8D06FF;
constexpr std::uint32_t kBarTrack = 0xCA200405, kBarThumb = 0xCA200400;
constexpr std::uint32_t kItemScript = 0xCB980E51, kSlider = 3, kButton = 4, kPicture = 6, kCard = 0xCA200705;
constexpr std::uint32_t kPetItemScript = 0xFEEDCAC1, kPetCard = 0xFEEDCC94;
struct RegionMask {
    std::string_view region;
    std::uint32_t window;
};
constexpr std::array<RegionMask, 5> kRegionMasks{{{"brow", 7}, {"eyes", 8}, {"nose", 9}, {"mouth", 0x10}, {"jaw", 0x11}}};
// Weights this close to 1 count as the whole preset.
constexpr float kChecked = 0.99f;
// Capped so a broken script can't load an unbounded page of items.
constexpr int kMostPerPage = 64;

// A constant's text ("kName=text"), empty when the window has none.
std::string constantText(const std::vector<std::string>& lines, std::string_view name) {
    for (const auto& line : lines) {
        if (line.size() > name.size() && line.compare(0, name.size(), name) == 0 && line[name.size()] == '=') {
            return line.substr(name.size() + 1);
        }
    }
    return {};
}

} // namespace

void FacePresetComponent::attach(ts2::ui::Screen& screen, int component) {
    clear();
    screen_ = &screen;
    component_ = component;
    if (component_ < 0) {
        return;
    }
    const auto constants = screen.childTexts(component_);
    list_ = constantText(constants, "kCAFArchetypeBinName");
    regions_ = constantText(constants, "kCAFArchetypeRegionMask");
    columns_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, "kCAFArchetypesGridNumColumns", 3), 1, kMostPerPage));
    rows_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, "kCAFArchetypesGridNumRows", 2), 1, kMostPerPage));
    perPage_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, "kCAFArchetypesGridNumPerPage", 6), 1, kMostPerPage));
    itemScript_ = tableNumber(constants, "kArchetypeThumbnailScript", kItemScript);
    if (itemScript_ == kPetItemScript) {
        pictureRegion_ = constantText(constants, "kCAFArchetypeCameraRegion");
    }
    for (const auto& mask : kRegionMasks) {
        if (itemScript_ != kPetItemScript && regions_.find(mask.region) != std::string::npos) {
            pictureRegion_ = mask.region;
            break;
        }
    }
    bar_.attach(screen, screen.find(component_, kPageBar), kImages, kBarTrack, kBarThumb, true);
}

void FacePresetComponent::clear() {
    if (screen_ != nullptr) {
        for (const auto& s : shown_) {
            screen_->remove(s.item);
        }
    }
    shown_.clear();
    items_.clear();
    pictures_.clear();
    pictureOf_ = nullptr;
    first_ = 0;
    component_ = -1;
    list_.clear();
    regions_.clear();
    pictureRegion_.clear();
    bar_ = {};
}

void FacePresetComponent::setItems(ts2::ui::Screen& screen, std::vector<Item> items,
                                   std::function<std::optional<ts2::tga::Pixels>(const std::string&)> pictureOf) {
    const bool same = items.size() == items_.size() &&
                      std::equal(items.begin(), items.end(), items_.begin(), [](const Item& a, const Item& b) { return a.family == b.family; });
    items_ = std::move(items);
    pictureOf_ = std::move(pictureOf);
    if (!same) {
        first_ = 0;
        pictures_.clear();
    }
    showPage(screen);
}

// Each item's own weight slider isn't shown.
void FacePresetComponent::showPage(ts2::ui::Screen& screen) {
    if (component_ < 0) {
        return;
    }
    for (const auto& s : shown_) {
        screen.remove(s.item);
    }
    shown_.clear();
    const int grid = screen.find(component_, kGrid);
    const auto card = screen.data().image(kImages, itemScript_ == kPetItemScript ? kPetCard : kCard);
    if (grid >= 0) {
        const int cellWidth = screen.width(grid) / static_cast<int>(columns_), cellHeight = screen.height(grid) / static_cast<int>(rows_);
        const std::size_t last = std::min(items_.size(), first_ + perPage_);
        for (std::size_t i = first_; i < last; ++i) {
            const int item = screen.load(kScripts, itemScript_, 0, 0, grid);
            if (item < 0) {
                continue;
            }
            const std::size_t at = i - first_;
            screen.move(item, static_cast<int>(at % columns_) * cellWidth + (cellWidth - screen.width(item)) / 2,
                        static_cast<int>(at / columns_) * cellHeight + (cellHeight - screen.height(item)) / 2);
            screen.setVisible(screen.find(item, kSlider), false);
            for (const auto& mask : kRegionMasks) {
                screen.setVisible(screen.find(item, mask.window), itemScript_ != kPetItemScript && mask.region == pictureRegion_);
            }
            auto [kept, asked] = pictures_.try_emplace(items_[i].family);
            if (asked && pictureOf_) {
                if (auto picture = pictureOf_(items_[i].family)) {
                    kept->second = card ? framedClothingPicture(std::move(*picture), *card) : std::move(*picture);
                }
            }
            if (const int picture = screen.find(item, kPicture); picture >= 0 && kept->second) {
                screen.setImage(picture, *kept->second);
            }
            const int button = screen.find(item, kButton);
            screen.setChecked(button, items_[i].weight > kChecked);
            shown_.push_back({item, button, i});
        }
    }
    screen.setVisible(screen.find(component_, kNextPage), items_.size() > first_ + perPage_);
    screen.setVisible(screen.find(component_, kPreviousPage), first_ != 0);
    const int pages = static_cast<int>((items_.size() + perPage_ - 1) / perPage_);
    bar_.set(screen, pages, 1, static_cast<int>(first_ / perPage_));
}

bool FacePresetComponent::mouseEvent(const ts2::platform::Event& e, int x, int y) {
    if (screen_ == nullptr || component_ < 0) {
        return false;
    }
    // A right click on a preset moves the face a tenth of the way more toward it. Not while Ctrl is held.
    if (e.type == ts2::platform::Event::Type::MouseDown && e.button == ts2::platform::MouseButton::Right) {
        if (e.ctrl) {
            return false;
        }
        for (const auto& s : shown_) {
            if (s.button >= 0 && inside(s.button, x, y)) {
                nudge_ = items_[s.index].family;
                return true;
            }
        }
        return false;
    }
    const bool on = e.type == ts2::platform::Event::Type::MouseDown && bar_.hit(*screen_, x, y) != GameScrollBar::Part::None;
    if (bar_.mouseEvent(*screen_, e, x, y, ts2::platform::ticksNs() / 1'000'000)) {
        first_ = static_cast<std::size_t>(bar_.value()) * perPage_;
        showPage(*screen_);
    }
    return on || bar_.holdsMouse();
}

bool FacePresetComponent::inside(int window, int x, int y) const {
    int left = 0, top = 0;
    for (int w = window; w >= 0; w = screen_->parent(w)) {
        if (!screen_->visible(w)) {
            return false;
        }
        left += screen_->x(w);
        top += screen_->y(w);
    }
    return x >= left && y >= top && x < left + screen_->width(window) && y < top + screen_->height(window);
}

void FacePresetComponent::tick() {
    if (screen_ != nullptr && component_ >= 0 && bar_.tick(*screen_, ts2::platform::ticksNs() / 1'000'000)) {
        first_ = static_cast<std::size_t>(bar_.value()) * perPage_;
        showPage(*screen_);
    }
}

std::optional<std::string> FacePresetComponent::clicked(ts2::ui::Screen& screen, int window) {
    if (component_ < 0 || window < 0) {
        return std::nullopt;
    }
    if (window == screen.find(component_, kNextPage) && items_.size() > first_ + perPage_) {
        first_ += perPage_;
        showPage(screen);
        return std::nullopt;
    }
    if (window == screen.find(component_, kPreviousPage) && first_ != 0) {
        first_ -= std::min(first_, perPage_);
        showPage(screen);
        return std::nullopt;
    }
    for (const auto& s : shown_) {
        if (s.button == window) {
            return items_[s.index].family;
        }
    }
    return std::nullopt;
}

} // namespace app
