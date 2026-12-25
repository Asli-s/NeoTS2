#pragma once

#include "content/ui_meters.hpp"
#include "formats/tga.hpp"
#include "ui/animated_bitmap.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace app {

// The live panel's bars between the portrait and the wants: the aspiration bar (the aspiration
// score, -100..100) in front of the lifetime aspiration bar (its happiness, 0..30000) in front of
// the influence bar (0..100, in one of five pictures by influence level), each painted from its
// own gradient, the first two with their platinum pictures. A value that changes while the same Sim
// is shown moves there, the first two with stripes running over them. A new influence level plays
// the level's animations: a glow on the old picture, a strip that turns it into the new one, and a
// glow that fades from the new one. Several levels go one at a time.
class AspirationBars {
public:
    // `panel` is the loaded live panel script's root window.
    void attach(ts2::ui::Screen& screen, int panel);

    // Shows an aspiration score (person data 0xA0), a lifetime aspiration happiness (0xD8) and
    // the influence bar's value at an influence level (0..4) of `sim`. Call it every frame.
    void show(int sim, int aspirationScore, int lifetimeHappiness, int influence, int influenceLevel, std::uint64_t nowMs);
    // The next Sim shown counts as another one, so its bars stand at their values at once.
    void forgetSim() { sim_ = -1; }
    // The UI sound an animation started with since last asked, empty for none.
    std::string takeSound() { return std::exchange(sound_, {}); }

private:
    enum class LevelStep { None, GlowUp, GlowDown, StripUp, StripDown, EndUp, EndDown };
    // Moves the influence level's animations on towards `level`.
    void stepLevel(int level, std::uint64_t nowMs);
    void playLevel(LevelStep step, std::uint32_t animation, std::uint64_t nowMs);
    void showLevel(int level);
    // Hides the shown level's two animations from `first`.
    void hideLevelAnimations(std::uint32_t first);

    struct Bar {
        int fill = -1;
        ts2::tga::Pixels picture, gradient;
        int platinum = -1;
        int column = -1;
        std::optional<int> stripe;
        std::uint32_t stripes = 0;  // the pattern painted
        int platinumShown = -1;
        ts2::content::MeterMove move;
    };
    // `stripes` is the pattern's picture, 0 for a bar without one.
    void paint(Bar& bar, int value, int min, int max, bool platinum, std::uint32_t stripes, bool animate, std::uint64_t nowMs);
    const ts2::tga::Pixels& stripesOf(std::uint32_t picture);

    ts2::ui::Screen* screen_ = nullptr;
    Bar aspiration_, lifetime_;
    std::array<Bar, 5> influence_;
    std::array<int, 5> capacities_{-1, -1, -1, -1, -1};
    int influenceLevel_ = -1;
    LevelStep step_ = LevelStep::None;
    std::optional<ts2::ui::AnimatedBitmap> animation_;
    int animationWindow_ = -1;
    std::uint64_t animationStarted_ = 0;
    std::string sound_;
    int sim_ = -1;
    int happinessAtFirst_ = 0;  // the lifetime aspiration happiness when the Sim was selected
    std::map<std::uint32_t, ts2::tga::Pixels> stripes_;
};

} // namespace app
