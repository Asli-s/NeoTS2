#pragma once

#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

int addSliderPictures(ts2::ui::Screen& screen, int slider);
void placeSliderThumb(ts2::ui::Screen& screen, int slider, int thumb, float share);
float sliderShareAt(const ts2::ui::Screen& screen, int slider, int x);
bool overWindow(const ts2::ui::Screen& screen, int window, int x, int y);

// One face part's sliders in Create a Sim (the modifier component), each between two picture buttons
// that step it.
class FaceSliderComponent {
public:
    struct Item {
        std::string family;
        float negativeLimit = -1.5f, positiveLimit = 1.5f;
        std::array<std::uint32_t, 2> images{};
        float value = 0;
        bool enabled = true;
        std::array<std::string, 2> tips{};
    };
    struct Change {
        std::string family;
        float value = 0;
    };

    void attach(ts2::ui::Screen& screen, int component);
    void clear();
    bool attached() const { return component_ >= 0; }
    // The face part its records name (kCAFModifiersValidGroup): 0 face, 1 brow, 2 eyes, 3 nose,
    // 4 mouth, 5 chin. A pet's pages have ts2::scene::pet::sliderChoices' numbers.
    int part() const { return part_; }

    // Keeps the page when the sliders are the same ones.
    void setItems(ts2::ui::Screen& screen, std::vector<Item> items);
    // A change when the button stepped a slider.
    std::optional<Change> clicked(ts2::ui::Screen& screen, int window);
    // A drag on a slider. True while one is held.
    bool mouseEvent(const ts2::platform::Event& e, int x, int y);
    std::optional<Change> takeMoved() { return std::exchange(moved_, std::nullopt); }
    bool takeReleased() { return std::exchange(released_, false); }

private:
    struct Shown {
        int item = -1, slider = -1, thumb = -1;
        std::size_t index = 0;
    };
    void showPage(ts2::ui::Screen& screen);
    int positionOf(const Item& item) const;
    float valueAt(const Item& item, int position) const;
    void placeThumb(const Shown& shown);
    void dragTo(int x);

    ts2::ui::Screen* screen_ = nullptr;
    int component_ = -1, part_ = -1;
    std::uint32_t itemScript_ = 0;
    bool reversed_ = false;
    std::size_t columns_ = 2, perPage_ = 6, first_ = 0;
    std::vector<Item> items_;
    std::vector<Shown> shown_;
    std::optional<std::size_t> held_;  // index in shown_
    std::optional<Change> moved_;
    bool released_ = false;
};

} // namespace app
