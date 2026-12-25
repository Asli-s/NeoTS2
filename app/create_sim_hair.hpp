#pragma once

#include "face_preset_component.hpp"
#include "face_slider_component.hpp"
#include "hair_component.hpp"
#include "overlay_rows.hpp"
#include "ui/screen.hpp"

#include <array>
#include <optional>
#include <string>
#include <utility>

namespace app {

// Create a Sim's face and hair page (UI script 0xCB980E82): hair, the full face and the face's parts,
// each part with its presets and sliders, and the eyes with their colours.
class CreateSimHair {
public:
    void attach(ts2::ui::Screen& screen, int page);
    void detach();
    // While the page is hidden this waits until it is shown, so the pictures are drawn only then.
    void setHairs(ts2::ui::Screen& screen, const std::string& tone, const ts2::scene::HairSlots& slots, HairComponent::Source source);
    void open(ts2::ui::Screen& screen);
    // A released button. True when it changed the Sim or opened a face part.
    bool clicked(ts2::ui::Screen& screen, int window);
    // Back to the everyday outfit, as another page is opened. True when another was open.
    bool leave(ts2::ui::Screen& screen);
    // The outfit category a click opened, once.
    std::optional<std::uint32_t> takeOutfitShown() { return std::exchange(outfitShown_, std::nullopt); }
    // The shown face part's sliders and presets, null while the hair part is shown.
    FaceSliderComponent* faceSliders();
    FacePresetComponent* facePresets();
    std::optional<std::string> takePresetPick() { return std::exchange(presetPick_, std::nullopt); }
    std::optional<std::string> takePresetNudge() {
        auto* presets = facePresets();
        return presets != nullptr ? presets->takeNudge() : std::nullopt;
    }
    // A slider's value from a picture button or a finished drag, and while it is being dragged.
    std::optional<FaceSliderComponent::Change> takeFaceChange() { return std::exchange(faceChange_, std::nullopt); }
    std::optional<FaceSliderComponent::Change> takeFaceDrag() { return std::exchange(faceDrag_, std::nullopt); }
    // True when a page bar, preset or slider took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen);
    // The eye colours (texture overlays of subtype 3), and the face's overlays, which hold the worn one.
    void setEyes(ts2::ui::Screen& screen, OverlayRows::Source source, std::vector<std::string> worn, std::string faceTone, bool rebuild);
    const std::vector<std::string>& eyeWorn() const { return eyes_.worn(); }
    // The worn eye colour's family, or the open outfit's hair, when `window` is its delete button.
    std::optional<std::string> eyeToDelete(const ts2::ui::Screen& screen, int window);
    std::optional<ts2::scenegraph::Link> hairToDelete(const ts2::ui::Screen& screen, int window) const;
    void relist() { eyes_.relist(); }
    // A picked eye colour, with the face's overlays wearing it in the old one's place.
    struct EyeColour {
        std::string family;
        std::vector<std::string> overlays;
    };
    std::optional<EyeColour> takeEyeColour() { return std::exchange(eyeColour_, std::nullopt); }
    const std::string& hairTone() const { return hair_.hairTone(); }
    const ts2::scene::HairSlots& hairSlots() const { return hair_.hairSlots(); }

private:
    struct Waiting {
        std::string tone;
        ts2::scene::HairSlots slots;
        HairComponent::Source source;
    };
    void showPart(ts2::ui::Screen& screen, std::size_t part);

    int page_ = -1;
    std::size_t part_ = 0;  // 0 hair
    HairComponent hair_;
    OverlayRows eyes_;
    std::optional<EyeColour> eyeColour_;
    std::array<FaceSliderComponent, 6> faces_;
    std::array<FacePresetComponent, 6> presets_;
    std::optional<std::string> presetPick_;
    std::optional<FaceSliderComponent::Change> faceChange_, faceDrag_, dragged_;
    std::optional<Waiting> waiting_;
    std::optional<std::uint32_t> outfitShown_;
};

} // namespace app
