#pragma once

#include "audio_options_panel.hpp"
#include "camera_options_panel.hpp"
#include "game_tips_panel.hpp"
#include "credits_panel.hpp"
#include "game_options_panel.hpp"
#include "graphics_options_panel.hpp"
#include "options_menu.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>

namespace app {

// Create a Sim's options menu, with no Main Menu button.
class CreateSimOptions {
public:
    explicit CreateSimOptions(ts2::ui::Screen& screen)
        : screen_(screen), menu_(screen), game_(screen, menu_), graphics_(screen, menu_), audio_(screen, menu_),
          camera_(screen, menu_), tips_(screen, menu_), credits_(screen, menu_) {}

    // Loads the menu hidden into Create a Sim's window `root`, drawn under its `puck`.
    void load(int root, int puck);
    void remove();
    bool isLoaded() const { return window_ >= 0; }
    void toggle();
    void hide();
    bool shown() const { return window_ >= 0 && screen_.visible(window_); }

    enum class Result { None, Quit, GraphicsChanged, AudioChanged, GameChanged, CameraChanged };
    // `handled` is false for a click on neither the menu nor its panels.
    Result clicked(int window, bool& handled);
    // True when a panel took the mouse event. A sound choice it made is told by takeAudioChanged.
    bool mouseEvent(const ts2::platform::Event& e, int x, int y);
    bool takeAudioChanged() { return audio_.takeChanged(); }
    // Counts down the keep-these-settings box, which may put the graphics settings back.
    Result tick(std::uint64_t ms);
    // Moves the keep-these-settings box to the middle of a resized window.
    void fit(int width, int height, int uiWidth, int uiHeight);

    GameOptionsPanel& gameOptions() { return game_; }
    GraphicsOptionsPanel& graphicsOptions() { return graphics_; }
    AudioOptionsPanel& audioOptions() { return audio_; }
    CameraOptionsPanel& cameraOptions() { return camera_; }
    GameTipsPanel& gameTips() { return tips_; }
    CreditsPanel& credits() { return credits_; }

private:
    ts2::ui::Screen& screen_;
    OptionsMenu menu_;
    GameOptionsPanel game_;
    GraphicsOptionsPanel graphics_;
    AudioOptionsPanel audio_;
    CameraOptionsPanel camera_;
    GameTipsPanel tips_;
    CreditsPanel credits_;
    int window_ = -1;
    std::array<int, 4> size_{};
};

} // namespace app
