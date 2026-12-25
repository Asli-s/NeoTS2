#pragma once

#include "face_preset_component.hpp"
#include "face_slider_component.hpp"
#include "formats/face_shape.hpp"
#include "formats/tga.hpp"
#include "platform/platform.hpp"
#include "scene/face_sliders.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace app {

// "Perform Plastic Surgery" (UI script 0x8C159286), the appearance editor as the Home Plastic Surgery Kit
// opens it: a view of the Sim beside the full face, brow, eyes, nose, mouth and jaw, each with the
// presets and sliders of Create a Sim. Buttons under the view turn the Sim and zoom.
class SurgeryDialog {
public:
    using Shape = std::shared_ptr<const ts2::faceshape::FaceShape>;
    using Steps = std::vector<ts2::scene::FaceStep>;
    struct Source {
        // A face part's sliders and a preset list's families, for the Sim's age and gender.
        std::function<std::vector<FaceSliderComponent::Item>(int part)> sliders;
        std::function<std::vector<std::string>(const std::string& list)> presets;
        std::function<std::optional<ts2::tga::Pixels>(const std::string& family, const std::string& region)> presetPicture;
        // The Sim's own face after `steps`, null when it can't be made.
        std::function<Shape(const Steps& steps)> reshaped;
        // Moves the face the view shows to `steps` without building the Sim again, for a slider's drag.
        std::function<void(const Steps& steps)> drag;
        // The view's picture, the Sim turned `turn` radians and the camera `away` times as far off.
        std::function<std::optional<ts2::tga::Pixels>(const Shape& face, unsigned width, unsigned height, float turn, float away)> simView;
    };

    // Opens over everything in the middle of a `width` x `height` screen, on the full face. `start` is the
    // face the Sim wears. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Source source, Shape start);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // The face as edited.
    const Shape& face() const { return face_; }

    // A released button. The answer once given: true for OK, false for Cancel.
    std::optional<bool> clicked(ts2::ui::Screen& screen, int window);
    // True when a slider, preset or page bar took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    bool overSimView(const ts2::ui::Screen& screen, int x, int y) const;
    // Dragging the view: from where the drag starts, to where the pointer is now, and its end, which
    // gives the middle of the view.
    void startTurn(int x) { turnFrom_ = x; }
    void turnTo(int x);
    std::array<int, 2> endTurn(const ts2::ui::Screen& screen);
    bool turning() const { return turnFrom_.has_value(); }
    // Once a frame: the held buttons, and the view again when it changed or while the Sim's hair `swings`.
    void update(ts2::ui::Screen& screen, bool swings);

private:
    static constexpr std::size_t kPartCount = 6;
    void showPart(ts2::ui::Screen& screen, std::size_t part);
    void fillPart(ts2::ui::Screen& screen);
    void change(ts2::ui::Screen& screen, Steps steps);
    void slide(ts2::ui::Screen& screen, const FaceSliderComponent::Change& change);
    void pickPreset(ts2::ui::Screen& screen, const std::string& family, bool nudge);
    void moveCamera(ts2::ui::Screen& screen);
    void showSimView(ts2::ui::Screen& screen);

    int root_ = -1;
    int modalBefore_ = -1;
    Source source_;
    Shape face_;
    Steps steps_;
    std::size_t part_ = 0;
    std::array<FaceSliderComponent, kPartCount> sliders_;
    std::array<FacePresetComponent, kPartCount> presets_;
    std::optional<FaceSliderComponent::Change> dragged_;
    float turn_ = 0, away_ = 1;
    std::optional<int> turnFrom_;  // the pointer's last x while dragging
    std::optional<std::uint64_t> heldSince_;
    bool moved_ = false;  // the view waits to be drawn again
};

} // namespace app
