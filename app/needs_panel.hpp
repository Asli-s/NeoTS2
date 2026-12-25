#pragma once

#include "content/ui_meters.hpp"
#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The live panel's needs: one bar per need, laid out for the Sim (see needsLayout). Each bar is
// coloured from the game's bar gradient by the need's value. A bar is repainted only when its colour
// row changes. Arrows beside a bar show how fast its need is rising or falling (see NeedTrend). A
// need's name has a popup about it. Pets have names and popups of their own.
class NeedsPanel {
public:
    // `content` is the loaded needs script's root window. `pets` lays it out for pets.
    void attach(ts2::ui::Screen& screen, int content, bool pets = false);

    // A Sim's needs: its motives as whole numbers and the ones its person data holds, a servo's
    // Power (0x68) and a PlantSim's Sunlight (0x6F). Its species names a pet's motive 1.
    struct Needs {
        std::int16_t sim = 0, species = 0;
        ts2::content::NeedsLayout layout = ts2::content::NeedsLayout::Grown;
        std::array<int, 16> motives{};
        int power = 0, sunlight = 0;
    };
    // `open` is whether the needs panel is showing: the arrows only follow the needs while it is.
    void show(const Needs& needs, bool open);

    void setDrag(bool on);
    // A left press (`down`) or release at (x, y). With dragging allowed, a press strictly inside a
    // bar's fill starts dragging it.
    void mouseButton(int x, int y, bool down);
    void mouseMoved(int x, int y);
    // A dragged bar's new value for the shown Sim, -100 to 100: a motive's, or for a `need` of
    // kPersonData and up the person data field that many past it.
    static constexpr std::size_t kPersonData = 0x100;
    struct Edit {
        std::size_t need = 0;
        int value = 0;
    };
    std::vector<Edit> takeEdits() { return std::exchange(edits_, {}); }

private:
    struct Bar {
        std::size_t need = 0;  // as Edit's
        int fill = -1;  // the bar's fill window
        int row = -1;   // the gradient row it shows
        int window = -1;  // the bar script's window, which holds the arrows
        ts2::content::NeedTrend trend;
    };
    struct Layout {
        ts2::content::NeedsLayout kind = ts2::content::NeedsLayout::Grown;
        int group = -1;
        std::vector<Bar> bars;
    };

    Layout build(ts2::content::NeedsLayout kind, std::uint32_t group, const std::vector<std::pair<std::uint32_t, std::size_t>>& slots);
    void nameBar(const Layout& layout, const Bar& bar, std::int16_t species);
    // Shows `arrows` arrows beside the bar: falling ones when negative, rising ones when positive.
    void showArrows(const Bar& bar, int arrows);
    void dragTo(int x);

    ts2::ui::Screen* screen_ = nullptr;
    int content_ = -1;
    bool pets_ = false;
    std::vector<Layout> layouts_;
    std::int16_t species_ = -1;  // the species the names are for
    ts2::tga::Pixels fill_, gradient_;
    std::int16_t sim_ = 0;  // whose needs the arrows follow
    std::chrono::steady_clock::time_point lastSample_{};
    Layout* shown_ = nullptr;
    bool drag_ = false;
    Bar* dragged_ = nullptr;
    int draggedValue_ = 0;
    std::vector<Edit> edits_;
};

} // namespace app
