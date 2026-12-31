#include "test_support.hpp"

#include "../app/wall_tool.hpp"

#include <optional>

namespace {

using app::WallTool;
using Mode = WallTool::Mode;

constexpr Mode kModes[] = {Mode::Wall, Mode::Demolish, Mode::Room, Mode::DiagonalRoom, Mode::OctagonRoom};

void modifiersPickTheMode() {
    for (const Mode base : kModes) {
        CHECK(WallTool::modeFor(false, false, false, base) == base);
        CHECK(WallTool::modeFor(false, true, false, base) == Mode::Room);
        CHECK(WallTool::modeFor(true, false, true, base) == Mode::DiagonalRoom);
        for (const bool shift : {false, true}) {
            CHECK(WallTool::modeFor(true, shift, false, base) == Mode::Demolish);
        }
        CHECK(WallTool::modeFor(true, true, true, base) == Mode::Demolish);
    }
}

void altWithoutCtrlRestsTheTool() {
    for (const Mode base : kModes) {
        CHECK(!WallTool::modeFor(false, false, true, base));
        CHECK(!WallTool::modeFor(false, true, true, base));
    }
}

void roomKeysTurnTheirRoomOnAndOff() {
    CHECK(WallTool::toggledBase(Mode::Wall, Mode::OctagonRoom) == Mode::OctagonRoom);
    CHECK(WallTool::toggledBase(Mode::OctagonRoom, Mode::OctagonRoom) == Mode::Wall);
    CHECK(WallTool::toggledBase(Mode::OctagonRoom, Mode::DiagonalRoom) == Mode::DiagonalRoom);
    CHECK(WallTool::toggledBase(Mode::DiagonalRoom, Mode::DiagonalRoom) == Mode::Wall);
    CHECK(WallTool::toggledBase(Mode::Room, Mode::DiagonalRoom) == Mode::DiagonalRoom);
}

} // namespace

std::vector<Test> wallToolTests() {
    return {
        {"modifier keys pick the wall tool's mode", modifiersPickTheMode},
        {"Alt without Ctrl rests the wall tool", altWithoutCtrlRestsTheTool},
        {"the room keys turn their room on and off", roomKeysTurnTheirRoomOnAndOff},
    };
}
