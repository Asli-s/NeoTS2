#pragma once

#include "formats/cursor.hpp"
#include "platform/platform.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <vector>

namespace ts2::content {
class UiData;
}

namespace app {

// The game's mouse cursors, by the ids the game gives them, from the newest TSData/Res/UI/Cursors
// folder that has each file.
class Cursors {
public:
    // The arrow the game shows over its panels and outside live mode.
    static constexpr std::uint32_t kArrow = 0x01;
    // The game's animated hourglass, shown while a lot or neighborhood loads.
    static constexpr std::uint32_t kHourglass = 0x0F;
    // Live mode: over ground, a Sim, an object the selected Sim can use (also over a lot in the
    // neighborhood), and anything else.
    static constexpr std::uint32_t kLiveNothing = 0x2B, kLivePerson = 0x2C, kLiveObjectAvailable = 0x2D, kLiveObjectUnavailable = 0x2E;
    // Over a view that turns the Sim in it when dragged (the appearance editor's).
    static constexpr std::uint32_t kSimsRotate = 0x1B;
    // Buy mode's hand: open over an object it can lift, closed while it holds one.
    static constexpr std::uint32_t kHandOpen = 0x19, kHandHolding = 0x1A;
    // Buy mode's Design tool.
    static constexpr std::uint32_t kDesignTool = 0x39;
    // Buy mode's eyedropper and sledgehammer, the same over anything.
    static constexpr std::uint32_t kEyedropper = 0x38, kSledgehammer = 0x3C;
    // Build mode's stair railing and roof angle tools, the same over anything.
    static constexpr std::uint32_t kRailing = 0x3A, kRoofAngle = 0x3D;
    // Open for Business's For Sale tool, the same over anything.
    static constexpr std::uint32_t kForSale = 0x3B;
    // Over a door or window Ctrl would delete while the hand holds one from the catalog.
    static constexpr std::uint32_t kDelete = 0x15;
    // The neighborhood's Bulldoze tool, the same over anything.
    static constexpr std::uint32_t kBulldoze = 0x31;
    static constexpr std::uint32_t kMoveFamily = 0x32, kMoveStudents = 0x33;
    // The lots bin's Move House tool.
    static constexpr std::uint32_t kMoveHouse = 0x34;
    static constexpr std::uint32_t kScrollLeft = 0x20, kScrollRight = 0x21, kScrollUp = 0x22, kScrollDown = 0x23;
    static constexpr std::uint32_t kScrollUpRight = 0x24, kScrollUpLeft = 0x25, kScrollDownRight = 0x26, kScrollDownLeft = 0x27;
    // The drag turn's cursors, by the quarter dragged toward (BuyHand::DragTurn).
    static constexpr std::uint32_t kRotateNorthWest = 0x1C, kRotateNorthEast = 0x1D, kRotateSouthWest = 0x1E, kRotateSouthEast = 0x1F;

    Cursors(const std::filesystem::path& install, ts2::content::UiData& ui);
    ~Cursors();
    Cursors(const Cursors&) = delete;
    Cursors& operator=(const Cursors&) = delete;

    // Shows a cursor by id (the system arrow for one that could not be loaded). While busy, it is
    // shown once the hourglass goes.
    void show(std::uint32_t id);
    // Shows the camera drag arrow pointing at `angle` radians (screen direction, y up). Not while busy.
    void showDragArrow(float angle);
    // Shows the hourglass over every other cursor while `busy`, then the cursor last asked for.
    void setBusy(bool busy);
    void setOver(std::uint32_t id);
    // Moves an animated cursor on to its picture at `seconds` (any steady clock).
    void animate(double seconds);

    // A cursor's pictures and, for an animated one, the steps that show them in turn.
    struct Shape {
        std::vector<ts2::platform::CursorPtr> frames;
        std::vector<ts2::cursor::AnimatedCursor::Step> steps;
    };

private:
    void display(std::uint32_t id);

    std::map<std::uint32_t, Shape> cursors_;
    std::uint32_t shown_ = 0;
    std::uint32_t wanted_ = kArrow;  // the cursor last asked for, shown when not busy
    std::uint32_t over_ = 0;
    bool busy_ = false;
    ts2::cursor::CursorPlayback playback_;      // the animated cursor's steps
    const ts2::platform::Cursor* set_ = nullptr;  // the picture last set
    std::vector<std::uint8_t> arrow_;  // the drag arrow's grey picture, 32 x 32
    ts2::platform::CursorPtr turned_;  // the drag arrow as last turned
    float turnedAngle_ = 0;
};

} // namespace app
