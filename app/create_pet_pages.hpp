#pragma once

#include "create_pet_body.hpp"
#include "create_sim_head_bin.hpp"
#include "create_sim_strip.hpp"
#include "create_sim_sides.hpp"
#include "name_box.hpp"
#include "pet_coat_layers.hpp"
#include "sim/made_pet.hpp"
#include "ui/screen.hpp"

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

class CreatePetPages {
public:
    enum class Action { None, Accept, Cancel, Undo, Redo, Random, Gender, Age, Size, Breed, Coat, Collar, CoatBin, CoatBinPick, CoatBinDone, Sign, Traits, SaveBreed, SaveCoat, RemoveBreed, RemoveCoat, PackageBreed };
    struct Click {
        Action action = Action::None;
        int value = 0;
    };
    struct Shown {
        const ts2::sim::MadePet& pet;
        bool canUndo = false, canRedo = false;
        bool inHousehold = false;
        bool ownBreed = false, ownCoat = false;
    };

    void attach(ts2::ui::Screen& screen, int root);
    void fit(ts2::ui::Screen& screen, int shift);
    void show(ts2::ui::Screen& screen, const Shown& shown);
    void hide(ts2::ui::Screen& screen);
    std::optional<Click> clicked(ts2::ui::Screen& screen, int window);

    std::string name() const { return name_.name(); }
    std::string biography() const { return biography_.name(); }
    std::vector<NameBox*> boxes();
    void openName(ts2::ui::Screen& screen);
    CreateSimHeadBin& breeds() { return breeds_; }
    CreateSimStrip& strip() { return strip_; }
    int breedPage(const ts2::ui::Screen& screen) const;
    CreateSimHeadBin& coatBin() { return coatBin_; }
    CreatePetBody& body() { return body_; }
    void setOverlays(ts2::ui::Screen& screen, PetCoatLayers::Source source, std::uint32_t species);
    const ts2::sim::PetLook& coat() const { return coat_.look(); }
    std::vector<std::string> collars() const;
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen);
    bool takeCoatChange() { return std::exchange(coatChanged_, false); }
    void showName(ts2::ui::Screen& screen);

private:
    int loadPage(ts2::ui::Screen& screen, int root, std::uint32_t script);
    void loadFirstPage(ts2::ui::Screen& screen, int root);
    void loadBreedPage(ts2::ui::Screen& screen, int root);
    void openTab(ts2::ui::Screen& screen, std::size_t tab);
    void loadCoatPages(ts2::ui::Screen& screen, int root);
    void placeCoatBin(ts2::ui::Screen& screen);
    void openCoatBin(ts2::ui::Screen& screen);
    void closeCoatBin(ts2::ui::Screen& screen);
    std::optional<Click> clickedCoatBin(ts2::ui::Screen& screen, int window);
    void showPersonality(ts2::ui::Screen& screen, const ts2::sim::MadePet& pet);
    std::optional<Click> clickedPersonality(ts2::ui::Screen& screen, int window);
    void showBiography(ts2::ui::Screen& screen, bool shown);

    static constexpr std::size_t kTabCount = 7;
    int controls_ = -1, page_ = -1;
    std::array<int, kTabCount> pages_{};
    CreateSimHeadBin breeds_;
    CreateSimStrip strip_;
    CreatePetBody body_;
    PetCoatLayers coat_;
    OverlayRows collars_;
    int coatBinPage_ = -1;
    CreateSimHeadBin coatBin_;
    std::int16_t traits_ = 0;
    bool newPet_ = true;
    bool coatChanged_ = false;
    CreateSimSides sides_;
    NameBox name_, biography_;
};

} // namespace app
