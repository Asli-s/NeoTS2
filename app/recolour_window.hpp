#pragma once

#include "colour_wheel.hpp"
#include "content/material_shine.hpp"
#include "description_box.hpp"
#include "formats/tga.hpp"
#include "platform/platform.hpp"
#include "scene/edit_history.hpp"
#include "swatch_strip.hpp"
#include "ui/screen.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace app {

class RecolourWindow {
public:
    using Rgb = wheel::Rgb;
    static constexpr std::size_t kMostParts = 8, kMostColours = 3;
    struct Recolours {
        std::vector<SwatchStrip::Choices> strips;
        std::vector<std::vector<std::string>> names;
        std::vector<std::string> worn;
        std::vector<std::vector<std::filesystem::path>> files;
    };
    struct Source {
        Recolours recolours;
        bool unsaved = false;  // The object wears an unsaved recolour, which can be saved as it is.
        std::vector<ts2::tga::Pixels> pictures;
        std::vector<std::vector<Rgb>> colours;
        std::vector<std::size_t> materials;
        std::vector<std::optional<ts2::content::Shine>> shine;
        // `turn` is in radians.
        std::function<std::optional<ts2::tga::Pixels>(unsigned width, unsigned height, float turn, float away)> view;
        std::function<void(std::size_t part, std::span<const std::optional<Rgb>> colours)> paint;
        std::function<std::vector<Rgb>(std::size_t part, std::size_t count)> split;
        std::function<void(std::size_t part, const ts2::content::ShineChange& shine)> polish;
        std::function<void()> save;
        std::function<std::uint32_t(const ts2::platform::Event&)> commandOf;
    };
    enum class Answer { Accept, Cancel };

    bool open(ts2::ui::Screen& screen, int width, int height, Source source);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    std::optional<std::vector<std::string>> asksToWear() const;
    void restart(ts2::ui::Screen& screen, Source source, bool worn);
    void listRecolours(ts2::ui::Screen& screen, Recolours recolours);

    static int pictureSide(std::size_t parts);

    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    std::optional<Answer> clicked(ts2::ui::Screen& screen, int window);
    bool holdsMouse() const { return drag_ != Drag::None || copyFrom_ || colourFrom_ || code_.holdsMouse(); }
    bool typing() const { return code_.focused(); }
    void stopTyping(ts2::ui::Screen& screen) { leaveCode(screen); }
    bool over(const ts2::ui::Screen& screen, int x, int y) const;
    enum class Pointer { Arrow, Turn, Hand, Holding };
    Pointer pointer(const ts2::ui::Screen& screen, int x, int y) const;
    std::optional<Answer> takeAnswer() { return std::exchange(answer_, std::nullopt); }
    void update(ts2::ui::Screen& screen);
    void showAgain() { moved_ = true; }
    void saved(ts2::ui::Screen& screen);
    // The recolour whose file the new colours go in, empty when they make a new one.
    void edit(ts2::ui::Screen& screen, const std::filesystem::path& file);
    const std::filesystem::path& editing() const { return editing_; }

    struct Look {
        std::vector<std::string> worn;
        std::vector<std::optional<Rgb>> colours;
        std::vector<ts2::content::ShineChange> shine;
        std::vector<std::size_t> counts;
        bool operator==(const Look&) const = default;
    };
    const Look& look() const { return now_.look; }
    bool edited() const;
    bool differs() const { return now_.look != opened_.look; }
    std::optional<std::size_t> savedAs() const;
    bool changed() const { return !savedAs(); }

private:
    struct Base {
        float hue = 0, saturation = 0, light = 0;
        bool operator==(const Base&) const = default;
    };
    struct State {
        Look look;
        std::vector<wheel::Hsv> places;
        std::vector<Base> bases;
    };
    struct Next {
        std::vector<std::string> worn;
        std::optional<State> state;
        std::uint32_t mark = 0;
        bool step = true;
    };
    enum class Drag { None, Wheel, Bar, Gloss, Mirror, View, Window, Copy, CopyColour };
    using Numbers = std::array<bool, kMostColours>;
    struct Swatch {
        int button = -1;
        Rgb colour{};
    };

    struct ShineBar {
        float ts2::content::Shine::*value = nullptr;
        std::optional<float> ts2::content::ShineChange::*change = nullptr;
        int fill = -1, light = -1, rim = -1;
        int handleFill = -1, handleLight = -1, handleRings = -1;
        std::optional<float> drawn{};
    };

    std::filesystem::path editing_;

    void clearScript(ts2::ui::Screen& screen);
    void fitFrame(ts2::ui::Screen& screen);
    void buildRecolours(ts2::ui::Screen& screen);
    void markRecolours();
    bool pressRecolour(ts2::ui::Screen& screen, int window);
    void buildGrip(ts2::ui::Screen& screen);
    void buildPanel(ts2::ui::Screen& screen);
    void buildParts(ts2::ui::Screen& screen);
    void buildSquares(ts2::ui::Screen& screen);
    void buildWheelPage(ts2::ui::Screen& screen);
    void buildSwatchPage(ts2::ui::Screen& screen);
    void buildButtons(ts2::ui::Screen& screen);
    void drawWheel(ts2::ui::Screen& screen);

    Rgb colourOf(std::size_t colour) const { return now_.look.colours[colour].value_or(own_[colour]); }
    std::uint32_t markOf(std::size_t colour) const;
    std::size_t partOf(std::size_t colour) const;
    void pick(ts2::ui::Screen& screen, std::size_t colour);
    void showMarked(ts2::ui::Screen& screen);
    void lightFrames(ts2::ui::Screen& screen);
    void carryPart(ts2::ui::Screen& screen, std::size_t part, int byX, int byY);
    void copyColours(ts2::ui::Screen& screen, std::size_t from, std::size_t to);
    void lightSquares(ts2::ui::Screen& screen);
    void carrySquare(ts2::ui::Screen& screen, int byX, int byY);
    void copyColour(ts2::ui::Screen& screen, std::size_t from, std::size_t to);
    void showSquares(ts2::ui::Screen& screen);
    void layOut();
    void split(ts2::ui::Screen& screen, bool more);
    void showSwatches(ts2::ui::Screen& screen, bool shown);
    void showColour(ts2::ui::Screen& screen);
    void showHistory(ts2::ui::Screen& screen);
    void setPlace(ts2::ui::Screen& screen, const wheel::Hsv& place, bool brightnessOnly = false);
    void change(std::size_t colour, const wheel::Hsv& place);
    void rebase();
    bool isLocked(std::size_t part) const { return locked_[part]; }
    const std::vector<int>& partFrames() const { return partGrips_.empty() ? partButtons_ : partGrips_; }
    bool allLocked() const { return std::ranges::all_of(locked_, std::identity{}); }
    void showLocks(ts2::ui::Screen& screen);
    // With two colors a lock on one holds both, as a color can only be locked to another.
    Numbers lockedColours(std::size_t part) const;
    Numbers withLocked(std::size_t part, Numbers changed) const;
    void addShineBar(ts2::ui::Screen& screen, ShineBar& bar, int y, const char* tip);
    float shineOn(const ShineBar& bar, std::size_t part) const;
    void showShine(ts2::ui::Screen& screen);
    void setShine(ts2::ui::Screen& screen, const ShineBar& bar, float value);
    void setColour(ts2::ui::Screen& screen, const Rgb& colour);
    void keepStep(ts2::ui::Screen& screen);
    void step(ts2::ui::Screen& screen, bool back);
    void reset(ts2::ui::Screen& screen);
    void apply(State state);
    bool paintNext();
    void paintAll();
    void save();

    bool keyDown(ts2::ui::Screen& screen, const ts2::platform::Event& e);
    void codeKey(ts2::ui::Screen& screen, const ts2::platform::Event& e);
    void typeCode(ts2::ui::Screen& screen, const std::string& typed);
    bool applyCode(ts2::ui::Screen& screen);
    void leaveCode(ts2::ui::Screen& screen);
    void pressCode(ts2::ui::Screen& screen, int x, int y, bool shift);
    int codeX(ts2::ui::Screen& screen, int x) const;

    bool pressSlider(ts2::ui::Screen& screen, int handle, int bar, Drag slider, int x, int y);
    bool press(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void drag(ts2::ui::Screen& screen, int x, int y);
    void endDrag(ts2::ui::Screen& screen);
    bool onTop(const ts2::ui::Screen& screen, int x, int y) const;
    wheel::Place onWheelAt(const ts2::ui::Screen& screen, int x, int y) const;
    void zoom(float by);
    void moveTo(ts2::ui::Screen& screen, int x, int y);
    void showView(ts2::ui::Screen& screen);

    int root_ = -1, grip_ = -1, modalBefore_ = -1;
    std::array<int, 2> size_{};
    Source source_;
    std::optional<Answer> answer_;

    State now_;
    ts2::scene::EditHistory<State> history_;
    State opened_;
    Look kept_;
    std::vector<Look> saved_;
    std::vector<Rgb> own_;
    std::vector<std::size_t> most_;
    std::vector<std::size_t> first_;
    std::vector<bool> toPaint_, toPolish_;
    std::size_t nextPaint_ = 0;
    std::vector<bool> locked_;
    std::vector<Numbers> coloursLocked_;
    std::size_t picked_ = 0;

    std::array<SwatchStrip, 2> strips_;
    std::optional<Next> next_;
    int view_ = -1;
    int partsY_ = 0;
    std::vector<int> partButtons_, partLocks_, partGrips_;
    std::vector<Swatch> squares_;
    int fewer_ = -1, more_ = -1;
    struct PartPiece {
        int window = -1, x = 0, y = 0;
    };
    std::vector<std::vector<PartPiece>> partPieces_;
    int front_ = -1;
    ts2::tga::Pixels usualFrame_, litFrame_;
    std::vector<bool> framesLit_;
    bool byGrip_ = false;
    std::optional<std::size_t> copyFrom_, copyTo_;
    std::optional<std::size_t> colourFrom_, colourTo_;
    std::vector<int> squareFills_;
    std::vector<int> squareFrames_, squareLocks_;
    std::vector<bool> squaresLit_;
    ts2::tga::Pixels usualSquare_, litSquare_;
    int wheelPage_ = -1, swatchPage_ = -1;
    int disc_ = -1, rim_ = -1, marker_ = -1;
    int ramp_ = -1, barRim_ = -1, handleFill_ = -1, handleRings_ = -1;
    ShineBar gloss_{&ts2::content::Shine::gloss, &ts2::content::ShineChange::gloss};
    ShineBar mirror_{&ts2::content::Shine::mirror, &ts2::content::ShineChange::mirror};
    int codeBox_ = -1;
    std::vector<Swatch> swatches_;
    int lockButton_ = -1, swatchButton_ = -1, saveButton_ = -1, undoButton_ = -1, redoButton_ = -1, resetButton_ = -1;
    float drawnSize_ = 0;

    DescriptionBox code_;
    Drag drag_ = Drag::None;
    std::array<int, 2> dragFrom_{};
    float turn_ = 0, away_ = 1;
    bool moved_ = false;
};

} // namespace app
