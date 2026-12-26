#pragma once

#include "platform/platform.hpp"
#include "sim/pet_steps.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace app {

class PetCoatShape {
public:
    void attach(ts2::ui::Screen& screen, int view);
    bool attached() const { return view_ >= 0; }
    void show(ts2::ui::Screen& screen, const ts2::sim::CoatShape& shape);
    void clicked(ts2::ui::Screen& screen, int window);
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    std::optional<ts2::sim::CoatShape> takeChange() { return std::exchange(change_, std::nullopt); }

private:
    void placeThumb(ts2::ui::Screen& screen);

    int view_ = -1, slider_ = -1, thumb_ = -1;
    ts2::sim::CoatShape shape_;
    std::optional<ts2::sim::CoatShape> change_;
    bool held_ = false;
};

} // namespace app
