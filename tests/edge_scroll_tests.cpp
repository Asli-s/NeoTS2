#include "test_support.hpp"

#include "../app/edge_scroll.hpp"
#include "../app/orbit.hpp"

#include <cmath>
#include <string>

namespace {

using app::EdgeScroll;
using Way = EdgeScroll::Way;

Way lookAt(EdgeScroll& scroll, float x, float y, float pixel = 1) {
    scroll.look(x, y, 800, 600, pixel);
    return scroll.way();
}

void startsAtFourPixelsAndHoldsWithinSixteen() {
    EdgeScroll scroll;
    CHECK(lookAt(scroll, 4, 300) == Way{});
    CHECK((lookAt(scroll, 3, 300) == Way{-1, 0}));
    CHECK((lookAt(scroll, 15, 300) == Way{-1, 0}));
    CHECK((lookAt(scroll, 15, 599) == Way{-1, 1}));
    CHECK(lookAt(scroll, 16, 300) == Way{});
    CHECK(lookAt(scroll, 15, 300) == Way{});
    CHECK((lookAt(scroll, 799, 0) == Way{1, -1}));
    CHECK(lookAt(scroll, 800, 300) == Way{});
    CHECK((lookAt(scroll, 7, 300, 2) == Way{-1, 0}));
}

void speedsUpAndStopsOnce() {
    EdgeScroll scroll;
    Way first{}, second{}, ahead{};
    CHECK(!scroll.step(10, 0.8f, ahead));
    lookAt(scroll, 799, 300);
    CHECK(scroll.step(10, 0.8f, first) && first[0] > 0 && first[1] == 0);
    CHECK(scroll.step(10, 0.8f, second) && second[0] > first[0]);
    scroll.stop();
    CHECK(scroll.step(10, 0.8f, ahead) && ahead == Way{});
    CHECK(!scroll.step(10, 0.8f, ahead));
    lookAt(scroll, 799, 300);
    CHECK(scroll.step(10, 0.8f, ahead) && ahead == first);
}

void upAndDownIsFasterThanSideways() {
    EdgeScroll side, up;
    Way sideways{}, forward{};
    lookAt(side, 799, 300);
    lookAt(up, 400, 0);
    CHECK(side.step(10, 0.8f, sideways) && up.step(10, 0.8f, forward));
    CHECK(forward[1] > 0 && std::abs(forward[1] / sideways[0] - 1.6f) < 0.001f);
}

void cameraFilesSetTheWheelAndEasing() {
    const auto orbitOf = [](const char* text) {
        app::Orbit orbit;
        orbit.rig = ts2::camera::parse(std::string("camera \"Live\" Live\nzoom 1 (70 3)\n") + text).at(0);
        orbit.goal = orbit.target;
        orbit.minDistance = 3;
        orbit.maxDistance = 70;
        orbit.zoomTo(30);
        orbit.distanceGoal = 30;
        orbit.useRigEasing();
        ts2::platform::Event wheel;
        wheel.type = ts2::platform::Event::Type::MouseWheel;
        wheel.wheel = 1;
        CHECK(app::orbitEvent(orbit, wheel));
        orbit.dragSpeed = {2, -1};
        return orbit;
    };
    const app::Orbit plain = orbitOf(""), live = orbitOf("smoothing 5 8\nwheel 5\n"), broken = orbitOf("smoothing -4 0\nwheel 1e9\n");
    app::Orbit mod = orbitOf("smoothing 2 3\nwheel 3\n");
    CHECK(std::abs(live.distanceGoal - 26) < 0.001f && std::abs(mod.distanceGoal - 27.6f) < 0.001f && std::abs(plain.distanceGoal - 28.4f) < 0.001f);
    CHECK(live.scrolledGoal()[0] == 10 && live.scrolledGoal()[1] == -5 && mod.scrolledGoal()[0] == 4 && mod.scrolledGoal()[1] == -2);
    CHECK(live.zoomPeriod == 5 && live.yawPeriod == 8 && mod.zoomPeriod == 2 && mod.yawPeriod == 3 && plain.zoomPeriod == 7 && plain.yawPeriod == 8);
    CHECK(broken.zoomPeriod == 7 && broken.yawPeriod == 8 && broken.distanceGoal == plain.distanceGoal);
    CHECK(orbitOf("smoothing 99999999999 8\n").zoomPeriod == 100 && orbitOf("wheel 1e5\n").distanceGoal == 3);
    mod.rig = plain.rig;
    mod.useRigEasing();
    CHECK(mod.zoomPeriod == 7 && mod.yawPeriod == 8 && mod.wheelScale == 2);
}

void smoothTurnMovesAtOnceAndLeavesNothing() {
    app::Orbit orbit;
    orbit.goal = orbit.target;
    orbit.yaw = orbit.yawGoal = 1;
    orbit.pitchBlend = orbit.pitchBlendGoal = 0.5f;
    orbit.previous = app::Orbit::Pose{orbit.target, 1, orbit.pitch, orbit.distance};
    orbit.yawBeforePrevious = 1;
    orbit.between = 0.25f;
    const auto drawnYaw = [&] {
        const auto c = orbit.camera();
        return std::atan2(c.eye[1] - c.target[1], c.eye[0] - c.target[0]);
    };
    orbit.turnWithMouse(100, -20);
    CHECK(std::abs(orbit.yaw - 1.3f) < 1e-4f && std::abs(orbit.yawGoal - 1.3f) < 1e-4f);
    CHECK(std::abs(drawnYaw() - 1.3f) < 1e-3f);
    CHECK(std::abs(orbit.pitchBlend - 0.6f) < 1e-4f && std::abs(orbit.pitchBlendGoal - 0.6f) < 1e-4f);
    orbit.gamePixel = 2;
    orbit.turnWithMouse(-200, 100000);
    CHECK(std::abs(orbit.yaw - 1) < 1e-4f && orbit.pitchBlend == 0 && orbit.pitchBlendGoal == 0);
}

void smoothTurnStopsAtAHill() {
    app::Orbit orbit;
    orbit.goal = orbit.target;
    orbit.yaw = orbit.yawGoal = 1;
    orbit.tooNearGround = [](const app::Orbit& o, const app::Vec3&, std::size_t) { return o.yawGoal > 1.2f; };
    orbit.turnWithMouse(50, 0);
    CHECK(std::abs(orbit.yaw - 1.15f) < 1e-4f);
    orbit.turnWithMouse(50, 0);
    CHECK(std::abs(orbit.yaw - 1.15f) < 1e-4f && std::abs(orbit.yawGoal - 1.15f) < 1e-4f);
    orbit.turnWithMouse(-50, 0);
    CHECK(std::abs(orbit.yaw - 1) < 1e-4f);
}

void mouseMovesCountOnce() {
    using Move = std::array<float, 2>;
    app::Orbit orbit;
    const Move from{100, 100};
    orbit.turnSeen = from;
    CHECK((orbit.turnMoved(110, 95, from) == Move{10, -5}));
    CHECK((orbit.turnMoved(112, 95, from) == Move{2, 0}));
    CHECK((orbit.turnMoved(100, 100, from) == Move{0, 0}));
    CHECK((orbit.turnMoved(93, 100, from) == Move{-7, 0}));
    orbit.turnSeen = {100.5f, 100.25f};
    CHECK((orbit.turnMoved(103.5f, 100.25f, from) == Move{3, 0}));
    CHECK((orbit.turnMoved(100, 100, from) == Move{0, 0}));
}

void shiftWithAnArrowScrollsTwiceAsFast() {
    using ts2::platform::Key;
    for (const auto& key : app::kScrollKeys) {
        const bool arrow = key.key == Key::Up || key.key == Key::Down || key.key == Key::Left || key.key == Key::Right;
        CHECK(app::scrollSpeed(key, false, false, false) == 1);
        CHECK(app::scrollSpeed(key, true, false, false) == (arrow ? 2.0f : 0.0f));
        CHECK(app::scrollSpeed(key, false, true, false) == 0 && app::scrollSpeed(key, true, false, true) == 0);
    }
}

void aHeldScrollKeysRepeatTakesShift() {
    app::Orbit orbit;
    ts2::platform::Event e;
    e.type = ts2::platform::Event::Type::KeyDown;
    e.key = e.scancode = ts2::platform::Key::Left;
    e.repeat = e.shift = true;
    app::repeatScroll(orbit, e);
    CHECK(orbit.keyGoal[0] == 0);
    for (std::size_t i = 0; i < app::kScrollKeys.size(); ++i) {
        orbit.scrollKeysHeld[i] = app::kScrollKeys[i].key == e.scancode;
    }
    app::repeatScroll(orbit, e);
    CHECK(orbit.keyGoal[0] == -2 && orbit.keyGoal[1] == 0);
    e.ctrl = true;
    app::repeatScroll(orbit, e);
    CHECK(orbit.keyGoal[0] == -2);
    e.ctrl = e.shift = false;
    app::repeatScroll(orbit, e);
    CHECK(orbit.keyGoal[0] == -1);
}

void aHeldZoomStaysWithinItsLimits() {
    app::Orbit orbit;
    orbit.minDistance = 5;
    orbit.maxDistance = 200;
    orbit.distanceGoal = 90;
    orbit.puckZoomShare = 0.06f;
    app::zoomByHeld(orbit, 1);
    CHECK(std::abs(orbit.distanceGoal - 96) < 1e-3f && orbit.freeZoom);
    orbit.distanceGoal = 90;
    app::zoomByHeld(orbit, -1);
    CHECK(std::abs(orbit.distanceGoal - 84) < 1e-3f);
    orbit.distanceGoal = 199;
    app::zoomByHeld(orbit, 1);
    CHECK(orbit.distanceGoal == 200);
    orbit.distanceGoal = 5.1f;
    app::zoomByHeld(orbit, -1);
    CHECK(orbit.distanceGoal == 5);
}

}

std::vector<Test> edgeScrollTests() {
    return {
        {"edge scrolling starts at 4 pixels and holds within 16", startsAtFourPixelsAndHoldsWithinSixteen},
        {"edge scrolling speeds up and stops once", speedsUpAndStopsOnce},
        {"edge scrolling is faster up and down than sideways", upAndDownIsFasterThanSideways},
        {"camera files set the wheel and the easing", cameraFilesSetTheWheelAndEasing},
        {"smooth camera turning moves at once and leaves nothing", smoothTurnMovesAtOnceAndLeavesNothing},
        {"smooth camera turning stops at a hill", smoothTurnStopsAtAHill},
        {"a drag's mouse moves count once", mouseMovesCountOnce},
        {"Shift with an arrow scrolls twice as fast", shiftWithAnArrowScrollsTwiceAsFast},
        {"a held scroll key's repeat takes Shift", aHeldScrollKeysRepeatTakesShift},
        {"a held zoom stays within its limits", aHeldZoomStaysWithinItsLimits},
    };
}
