#pragma once

#include "content/user_props.hpp"
#include "options_menu.hpp"
#include "ui/screen.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The options menu's Game Options panel (script 0x49060F02), in a lot's menu or the neighborhood's.
// Its settings groups are read from their captions, show the user folder's saved choices, and save
// a new choice to Config/userProps.xml at once.
class GameOptionsPanel {
public:
    GameOptionsPanel(ts2::ui::Screen& screen, OptionsMenu& menu) : screen_(screen), menu_(menu) {}

    // Reads the settings: the user folder's, with the install's globalProps.xml for the ones it
    // hasn't saved.
    void readSettings(const std::filesystem::path& install, const std::filesystem::path& userFolder);
    // The other panel's settings, read once and kept the same after a choice made there.
    void takeSettings(const GameOptionsPanel& other);
    // Loads the panel hidden, inside the options menu. A neighborhood has no Free Will of its own, so
    // there the panel shows its greyed frame.
    enum class Place { Lot, Neighborhood };
    void load(Place place);
    void remove();
    // Opens or closes the panel in its menu.
    void show(bool show);
    bool shown() const { return menu_.isOpen(panel_); }

    // Handles a click on the menu's Game Options button or one of the panel's windows. True when the
    // window is one of those.
    bool clicked(int window);
    // True once after a choice has changed.
    bool takeChanged();
    bool takeGiftCodes() { return std::exchange(giftCodes_, false); }
    // The lot's Free Will, shown from now on.
    void setFreeWill(bool on) {
        freeWill_ = on;
        showFreeWill();
    }
    // The Free Will choice the player just made, once.
    std::optional<bool> takeFreeWill();
    // What lot view shows around a lot, from the Lot View Options: how many tiles of ground around
    // it (nothing for the install's default), whether the neighbors' lots and the neighborhood's
    // decorations (its plants among them) show, whether the nearest neighbors are real houses instead of
    // imposters or the imposters are drawn sharper (Lot Imposters, not in the original game and saved
    // in neots2Props.xml), and the Fade Distance squared, 0 for no fading. The panel gives the Real
    // Houses choice alone. Game::lotView works out whether they show, as they need the neighbors on, and
    // stops the fading then.
    struct LotView {
        std::optional<int> skirtMargin;
        bool neighbors = true, decorations = true, realHouses = false, highImposters = false;
        float fadeSquared = 50.0f * 50.0f;
    };
    // The widest skirt the game's settings ask for is 36 tiles. A larger number, typed or in a broken
    // file, is cut to this, so the skirt stays a size the neighborhood can hold.
    static constexpr int kMaxSkirtMargin = 256;
    LotView lotView() const;
    // A saved true or false setting, else globalProps.xml's, else `fallback`.
    bool flag(const std::string& key, bool fallback) const;
    void setFlag(const std::string& key, bool on);
    // Deep snow turns see-through round the pointer. On without a setting.
    static constexpr const char* kXRayCursor = "showXRayCursor";
    // Not in the original game, so saved in neots2Props.xml.
    bool smoothCamera() const { return smoothCamera_; }

private:
    struct Group {
        int window = -1;
        ts2::content::OptionControl control;
    };
    void showChoices();
    void saveChoice(const std::string& key, const std::string& value, bool isBool);
    void showFreeWill();
    void addImposterGroup();
    void addSmoothCameraGroup();
    enum class LotImposters : std::uint8_t { Original, High, RealHouses };
    void chooseImposters(LotImposters kind);
    // Real houses only go with the View Distance's Extra Large. Below it a saved Real Houses shows
    // and draws as High, and comes back with Extra Large.
    bool realHousesAllowed() const;
    LotImposters shownImposters() const;

    ts2::ui::Screen& screen_;
    OptionsMenu& menu_;
    Place place_ = Place::Lot;
    int panel_ = -1;
    std::vector<Group> groups_;
    std::filesystem::path userFolder_;
    std::map<std::string, std::string> saved_;     // by saved key, as userProps.xml keeps them
    std::map<std::string, std::string> defaults_;  // globalProps.xml's settings
    std::string graphicsRules_;                     // the install's Graphics Rules.sgr
    bool changed_ = false;
    bool giftCodes_ = false;
    bool freeWill_ = true;
    LotImposters imposters_ = LotImposters::Original;
    int imposterGroup_ = -1;
    bool smoothCamera_ = false;
    int smoothCameraGroup_ = -1;
    std::optional<bool> pickedFreeWill_;
};

} // namespace app
