#pragma once

#include "face_preset_component.hpp"
#include "face_slider_component.hpp"
#include "overlay_rows.hpp"
#include "pet_coat_shape.hpp"
#include "platform/platform.hpp"
#include "sim/create_sim_events.hpp"
#include "sim/pet_look_edit.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

class CreatePetBody {
public:
    enum class Tiles { None, Eyes, Ears, Tail, Fur };
    struct Event {
        ts2::sim::CreateSimEvent event;
        std::int16_t place = 0;
    };
    struct Pick {
        std::string family;
        bool nudge = false;
    };

    void attach(ts2::ui::Screen& screen, int page);
    void setSpecies(ts2::ui::Screen& screen, int species);
    void open(ts2::ui::Screen& screen);
    void leave();
    bool clicked(ts2::ui::Screen& screen, int window);
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen);

    using TileSources = std::array<OverlayRows::Source, 4>;
    void setTileSources(TileSources sources);
    Tiles tiles() const { return page_ >= 0 ? tilesOf(view_) : Tiles::None; }
    void showTiles(ts2::ui::Screen& screen, std::vector<std::string> worn);
    void showEyes(ts2::ui::Screen& screen, const ts2::sim::PetEyes& eyes);
    void startEyesOver() { eyesOver_ = !keepsEye_; }
    void showCoatShape(ts2::ui::Screen& screen, const ts2::sim::CoatShape& shape);
    std::optional<ts2::sim::PetEyes> takeEyes() { return std::exchange(eyesPicked_, std::nullopt); }
    struct TilePick {
        Tiles tiles = Tiles::None;
        std::vector<std::string> worn;
    };
    std::optional<TilePick> takeTiles() { return std::exchange(tilesPicked_, std::nullopt); }
    std::optional<ts2::sim::CoatShape> takeCoatShape() { return coatShape_.takeChange(); }

    FacePresetComponent* shapes();
    FaceSliderComponent* sliders();
    std::vector<Event> takeEvents() { return std::exchange(events_, {}); }
    std::optional<Pick> takePick() { return std::exchange(pick_, std::nullopt); }
    std::optional<FaceSliderComponent::Change> takeChange() { return std::exchange(change_, std::nullopt); }
    bool takeViewOpened() { return std::exchange(viewOpened_, false); }
    bool takeLeft() { return std::exchange(left_, false); }
    void forget();
    bool isOpen(const ts2::ui::Screen& screen) const { return page_ >= 0 && screen.visible(page_); }

private:
    static constexpr std::size_t kViews = 9;
    void openView(ts2::ui::Screen& screen, std::size_t view);
    void markIcons(ts2::ui::Screen& screen);
    static Tiles tilesOf(std::size_t view);
    enum class Eye { Both, Left, Right };
    void pickEye(ts2::ui::Screen& screen, Eye eye);
    void markEyes(ts2::ui::Screen& screen);
    void clickedTiles(ts2::ui::Screen& screen, int window);

    int page_ = -1;
    int species_ = 0;
    bool cat_ = false;
    std::size_t view_ = 0;
    std::array<int, kViews> windows_{};
    std::array<FacePresetComponent, kViews> shapes_;
    std::array<FaceSliderComponent, kViews> sliders_;
    std::array<OverlayRows, kViews> rows_;
    PetCoatShape coatShape_;
    ts2::sim::PetEyes eyes_;
    Eye eye_ = Eye::Both;
    bool keepsEye_ = false;
    bool eyesOver_ = true;
    bool tilesFromStart_ = true;
    std::optional<ts2::sim::PetEyes> eyesPicked_;
    std::optional<TilePick> tilesPicked_;
    std::vector<Event> events_;
    std::optional<Pick> pick_;
    std::optional<FaceSliderComponent::Change> change_, dragged_;
    bool viewOpened_ = false, left_ = false;
};

} // namespace app
