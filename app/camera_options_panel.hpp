#pragma once

#include "options_menu.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>

namespace app {

// The options menu's Camera Options panel (script 0x49060F05), in a lot's menu or the neighborhood's.
// Each choice is saved to Config/userProps.xml under the game's own key as soon as it is made.
// Settings the user folder hasn't saved come from the install's globalProps.xml.
class CameraOptionsPanel {
public:
    CameraOptionsPanel(ts2::ui::Screen& screen, OptionsMenu& menu) : screen_(screen), menu_(menu) {}

    void readSettings(const std::filesystem::path& install, const std::filesystem::path& userFolder);
    void takeSettings(const CameraOptionsPanel& other);
    void load();
    void remove();
    void show(bool show);
    bool shown() const { return menu_.isOpen(panel_); }

    // True when the click was on the Camera Options button or the panel.
    bool clicked(int window);
    // True once after a choice has changed.
    bool takeChanged();

    // A saved true or false setting, else globalProps.xml's, else `fallback`.
    bool flag(const std::string& key, bool fallback) const;
    // An option picked by number. `fallback` when it has no whole number.
    int number(const std::string& key, int fallback) const;
    // Special Event Camera: whether cutscenes play.
    static constexpr const char* kEventCameras = "CameraSpecialEventEnabled";
    // Neighborhood Camera Drift: whether the neighborhood camera drifts while the mouse and keys rest.
    static constexpr const char* kDrift = "CameraDriftCamEnabled";
    // Picture In Picture: whether scripts may open the small window that shows a second view.
    static constexpr const char* kLivePicture = "livePIP";

private:
    void showChoices();
    void choose(const std::string& key, const std::string& value, bool isBool);
    void stepSeconds(int step);
    void restoreDefaults();
    std::string value(const std::string& key) const;

    ts2::ui::Screen& screen_;
    OptionsMenu& menu_;
    int panel_ = -1;
    std::filesystem::path userFolder_;
    std::map<std::string, std::string> saved_;     // userProps.xml
    std::map<std::string, std::string> defaults_;  // globalProps.xml
    bool changed_ = false;
};

} // namespace app
