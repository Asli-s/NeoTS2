#include "pet_coat_shape.hpp"

#include "face_slider_component.hpp"
#include "scene/outfit_catalog.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace app {

namespace {

constexpr std::uint32_t kNoShape = 0x51E50000, kLess = 0x51E500F1, kMore = 0x51E500F2, kSlider = 0x51E500F3;
constexpr float kArrowStep = 0.1f, kMost = 1;

struct Shape {
    const char* family;
    float least = -0.5f;
};
constexpr std::array<Shape, 7> kShapes{{{"647dfc52-aee4-4a52-abc5-291285e5e9bf"},
                                        {"8d617f79-aeee-4797-8d27-1eb3c35b20b9"},
                                        {"e2cacf57-5999-41fd-9527-b7119c006b50"},
                                        {"db34d739-31e1-4038-ba31-124c63eee884"},
                                        {"70c712cd-712b-4da6-9d0f-fa02b286fab9", -1.0f},
                                        {"39b7f14a-34de-4fbc-857f-cc3cd7cc81c4"},
                                        {"80221b4c-744c-414f-bc42-5cf658c38e30"}}};

bool isShape(const std::string& family, const Shape& shape) {
    return ts2::scene::catalogGuid(family) == ts2::scene::catalogGuid(shape.family);
}

float leastOf(const std::string& family) {
    const auto shape = std::ranges::find_if(kShapes, [&](const Shape& s) { return isShape(family, s); });
    return shape != kShapes.end() ? shape->least : Shape{}.least;
}

} // namespace

void PetCoatShape::attach(ts2::ui::Screen& screen, int view) {
    *this = {};
    view_ = view;
    slider_ = screen.find(view_, kSlider);
    thumb_ = addSliderPictures(screen, slider_);
}

void PetCoatShape::show(ts2::ui::Screen& screen, const ts2::sim::CoatShape& shape) {
    shape_ = shape;
    held_ = false;
    const bool none = shape_.family.empty();
    screen.setChecked(screen.find(view_, kNoShape), none);
    for (std::size_t i = 0; i < kShapes.size(); ++i) {
        screen.setChecked(screen.find(view_, kNoShape + 1 + static_cast<std::uint32_t>(i)), !none && isShape(shape_.family, kShapes[i]));
    }
    for (const std::uint32_t id : {kLess, kMore, kSlider}) {
        screen.setEnabled(screen.find(view_, id), !none);
    }
    placeThumb(screen);
}

void PetCoatShape::placeThumb(ts2::ui::Screen& screen) {
    const float least = leastOf(shape_.family), amount = shape_.family.empty() ? kMost : std::clamp(shape_.amount, least, kMost);
    placeSliderThumb(screen, slider_, thumb_, (amount - least) / (kMost - least));
}

void PetCoatShape::clicked(ts2::ui::Screen& screen, int window) {
    const std::uint32_t id = screen.id(window);
    if (id == kNoShape) {
        change_ = ts2::sim::CoatShape{};
    } else if (id - kNoShape - 1 < kShapes.size()) {
        change_ = ts2::sim::CoatShape{kShapes[id - kNoShape - 1].family, shape_.family.empty() ? kMost : shape_.amount};
    } else if ((id == kLess || id == kMore) && !shape_.family.empty()) {
        change_ = shape_;
        change_->amount = std::clamp(shape_.amount + (id == kLess ? -kArrowStep : kArrowStep), leastOf(shape_.family), kMost);
    }
}

bool PetCoatShape::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    const bool left = e.button == ts2::platform::MouseButton::Left;
    if (e.type == Type::MouseDown && left && !shape_.family.empty() && overWindow(screen, slider_, x, y)) {
        held_ = true;
    } else if (!held_) {
        return false;
    }
    if (e.type == Type::MouseDown || e.type == Type::MouseMotion) {
        const float least = leastOf(shape_.family);
        shape_.amount = least + sliderShareAt(screen, slider_, x) * (kMost - least);
        placeThumb(screen);
    } else if (e.type == Type::MouseUp && left) {
        held_ = false;
        change_ = shape_;
    }
    return true;
}

} // namespace app
