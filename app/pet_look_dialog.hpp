#pragma once

#include "formats/tga.hpp"
#include "game_scroll_bar.hpp"
#include "overlay_rows.hpp"
#include "platform/platform.hpp"
#include "scene/pet_breeds.hpp"
#include "sim/pet_look_edit.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace app {

// "Change Your Pet's Appearance" (Dialog type 0x3B, UI script 0xFEEDBAA7), opened at a mirror: a view of
// the pet beside three pages, the coats to pick from, the coat's layers and fur, and the collars the
// household owns.
class PetLookDialog {
public:
    using Picture = std::optional<ts2::tga::Pixels>;
    struct Source {
        ts2::sim::PetLook look;
        std::uint32_t species = 2;  // a flag, as in ts2::sim::plainCoatColour
        std::vector<ts2::scene::pet::Breed> coats;
        // Colours are overlay subtype 10, markings 12 and collars 5. Families are written as the catalog has them.
        OverlayRows::Source overlays;
        std::function<std::string(const std::string& family)> nameOf;
        std::function<Picture(const ts2::scene::pet::Breed& coat)> coatPicture;
        // The pet turned `turn` radians, the camera at `zoom` of its usual distance.
        std::function<Picture(const ts2::sim::PetLook& look, unsigned width, unsigned height, float turn, float zoom)> petView;
    };

    // Shows the dialog in the middle of a `width` x `height` screen. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Source source);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button. The answer once given: true for OK, false for Cancel.
    std::optional<bool> clicked(ts2::ui::Screen& screen, int window);
    // True when a bar took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    const ts2::sim::PetLook& look() const { return source_.look; }
    bool changed() const { return changed_; }

    // Dragging the view turns the pet.
    bool overSimView(const ts2::ui::Screen& screen, int x, int y) const;
    void startTurn(int x) { turnFrom_ = x; }
    void turnTo(int x);
    std::array<int, 2> endTurn(const ts2::ui::Screen& screen);
    bool turning() const { return turnFrom_.has_value(); }
    // Once a frame: moves the camera while one of its buttons is held, then draws the view again when it changed.
    void update(ts2::ui::Screen& screen);

private:
    enum class Page { Coats, Layers, Collars };

    void showPage(ts2::ui::Screen& screen, Page page);
    void showCoats(ts2::ui::Screen& screen);
    void showLayers(ts2::ui::Screen& screen);
    void showPicked(ts2::ui::Screen& screen);
    void showFur(ts2::ui::Screen& screen);
    void pickLayer(ts2::ui::Screen& screen, std::size_t layer);
    void setLayers(ts2::ui::Screen& screen, std::vector<ts2::sim::CoatMark> layers, std::size_t picked);
    bool clickedLayers(ts2::ui::Screen& screen, int window, std::uint32_t id);
    bool clickedCoats(ts2::ui::Screen& screen, int window, std::uint32_t id);
    void lookChanged();
    std::size_t lastFirstLayer() const;
    void moveCamera(ts2::ui::Screen& screen);
    void showView(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1;
    Source source_;
    Page page_ = Page::Coats;
    bool changed_ = false, moved_ = false;

    std::size_t firstCoat_ = 0;
    std::optional<std::size_t> pickedCoat_;
    std::map<std::size_t, Picture> coatPictures_;
    std::vector<int> coatTiles_;

    std::vector<ts2::sim::CoatMark> layers_;  // bottom first, the base colour at 0
    std::size_t picked_ = 0, firstLayer_ = 0;
    std::vector<int> layerRows_;
    GameScrollBar layerBar_, amountBar_;
    OverlayRows colours_, markings_, collars_;

    float turn_ = 0, zoom_ = 1;
    std::optional<int> turnFrom_;
    std::optional<std::uint64_t> heldSince_;
};

} // namespace app
