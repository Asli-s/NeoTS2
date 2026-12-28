#pragma once

#include "content/wants.hpp"
#include "create_pet_pages.hpp"
#include "create_sim_bar.hpp"
#include "create_sim_clothes.hpp"
#include "create_sim_head_bin.hpp"
#include "create_sim_strip.hpp"
#include "create_sim_cosmetics.hpp"
#include "create_sim_hair.hpp"
#include "create_sim_personality.hpp"
#include "create_sim_sides.hpp"
#include "create_sim_widen.hpp"
#include "name_box.hpp"
#include "platform/platform.hpp"
#include "sim/create_sim_events.hpp"
#include "sim/made_person.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace app {

// Create a Sim's window (UI script 0xCB980E50): the puck in the bottom left corner, and beside it the
// household's name or, while a Sim is edited, the Sim's pages.
class CreateSimWindow {
public:
    enum class Action {
        None, CancelHousehold, AcceptHousehold, Relationships, NewSim, MakeChild, NewDog, NewCat, Pet, EditMember, DeleteMember, AcceptSim, CancelSim, Random, Age, Gender, Skin, Fitness, SimBin, SimBinPick, SimBinDone, SkinBin, SkinBinPick, SkinBinDone, Options, Undo, Redo, Aspiration, Zodiac, TurnOnSlot, Face, Jewelry, Clothes, Hair, Head
    };
    struct Click {
        Action action = Action::None;
        std::uint32_t flag = 0;  // an age, gender or aspiration flag, a sign from 1, or a turn-on slot, household Sim or head from 0,
                                 // or for Jewelry 1 for a piece picked and 0 for another outfit shown
        std::string tone;        // a skin tone's GUID
        CreateSimClothes::Click clothes;
        CreatePetPages::Click pet;
    };
    struct Sim {
        std::uint32_t age = 8, gender = 2;
        std::string skin;
        std::string firstName, lastName;
        ts2::sim::MadePerson person;
        bool canUndo = false, canRedo = false;
        bool inHousehold = false;  // hides the dice and the Sim bin
        bool fat = false;
    };

    // `college` picks the versions of the buttons a college shows, for a household of students, and
    // `pets` the ones shown with Pets installed, as `pleasure` does for the Pleasure aspiration. `wants`,
    // which may be null, gives the aspirations' lifetime wants and has to outlive the window.
    void open(ts2::ui::Screen& screen, int width, int height, bool college, bool pets, bool pleasure, const ts2::content::WantDefinitions* wants);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    int root() const { return root_; }
    int puck() const { return puck_; }
    // Shows the Options button pressed and the household hidden while the options menu is open.
    void setOptionsShown(ts2::ui::Screen& screen, bool shown);
    // Places and widens the pages for the screen. True when the pages that list things were loaded
    // again, and so need their lists again.
    bool fit(ts2::ui::Screen& screen, int width, int height);

    void showHousehold(ts2::ui::Screen& screen);
    void showMembers(ts2::ui::Screen& screen, const std::vector<CreateSimBar::Member>& members);
    // Checks Family Relationships while its page is open, else Create Family.
    void showRelationships(ts2::ui::Screen& screen, bool open);
    void showSim(ts2::ui::Screen& screen, const Sim& sim);
    void showPet(ts2::ui::Screen& screen, const CreatePetPages::Shown& pet);
    CreatePetPages& petPages() { return pet_; }
    void openPetName(ts2::ui::Screen& screen) { pet_.openName(screen); }

    // A released button. Those that only change what the window shows are done here.
    Click clicked(ts2::ui::Screen& screen, int window);
    // Opens the page where a Sim that can't be accepted yet is put right.
    void showProblem(ts2::ui::Screen& screen, ts2::sim::MadeSimProblem problem);

    // The names in the boxes. A family's Sims all have the family's name, and students each their own.
    std::string firstName() const { return firstName_.name(); }
    std::string lastName() const { return (college_ ? lastName_ : familyName_).name(); }
    std::string familyName() const { return familyName_.name(); }
    void setFamilyName(ts2::ui::Screen& screen, const std::string& name) { familyName_.setName(screen, name); }
    std::string biography() const { return biography_.name(); }
    CreateSimPersonality& personality() { return personality_; }
    CreateSimCosmetics& cosmetics() { return cosmetics_; }
    CreateSimClothes& clothes() { return clothes_; }
    CreateSimHair& hair() { return hair_; }
    CreateSimHeadBin& headBin() { return headBin_; }
    CreateSimHeadBin& simBin() { return simBin_; }
    CreateSimHeadBin& skinBin() { return skinBin_; }
    enum class StripPage { Clothes, Heads, Sims, Breeds };
    CreateSimStrip& strip(StripPage page) { return page == StripPage::Breeds ? pet_.strip() : strips_[static_cast<std::size_t>(page)]; }
    std::optional<StripPage> openStripPage(const ts2::ui::Screen& screen) const;
    void closeSimBin(ts2::ui::Screen& screen);
    void closeSkinBin(ts2::ui::Screen& screen);
    void setCustomSkins(ts2::ui::Screen& screen, bool any);
    // Offers the text boxes a mouse or key event at (x, y) of the UI. True when one took it.
    bool nameEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void leaveNames(ts2::ui::Screen& screen);  // no text box has the keyboard any more
    void tick(ts2::ui::Screen& screen);        // called each frame
    // Which way its held buttons turn the Sim (1 clockwise, -1 the other way) and zoom (1 in, -1 out),
    // 0 when none is held.
    int turning(const ts2::ui::Screen& screen) const;
    // In order: EditFace as a face page or part shows, DoneEditFace as one hides, and ViewJewelry with
    // its place as the jewelry of one opens.
    struct FaceEvent {
        ts2::sim::CreateSimEvent event;
        std::int16_t place = 0;
    };
    std::vector<FaceEvent> takeFaceEvents() { return std::exchange(faceEvents_, {}); }
    // True once after a page that shows the Sim's other outfits was left for another tab.
    bool takeOutfitsLeft() { return std::exchange(outfitsLeft_, false); }
    int zooming(const ts2::ui::Screen& screen) const;
    // Whether a press at (x, y) of the UI starts turning the Sim with the mouse.
    bool turnsAt(const ts2::ui::Screen& screen, int x, int y) const;

private:
    int heldWay(const ts2::ui::Screen& screen, std::uint32_t one, std::uint32_t other) const;
    void enableTools(ts2::ui::Screen& screen, bool enabled);
    int loadPage(ts2::ui::Screen& screen, std::uint32_t script);
    void loadSimBin(ts2::ui::Screen& screen);
    void loadSkinBin(ts2::ui::Screen& screen);
    void widenPages(ts2::ui::Screen& screen, int width);
    void enableRelationships(ts2::ui::Screen& screen);
    void openFirstPage(ts2::ui::Screen& screen);
    void openTab(ts2::ui::Screen& screen, std::uint32_t tab);
    void showBiography(ts2::ui::Screen& screen, bool shown);
    void openNames(ts2::ui::Screen& screen);
    void showWholeName(ts2::ui::Screen& screen);
    std::vector<NameBox*> names() {
        auto all = pet_.boxes();
        all.insert(all.begin(), {&firstName_, &lastName_, &familyName_, &biography_});
        return all;
    }

    int root_ = -1, puck_ = -1;
    int controls_ = -1;  // what surrounds the Sim's pages: their tabs, cancel, undo and redo
    int page_ = -1, personalityPage_ = -1;  // the first page and the last
    int cosmeticsPage_ = -1;
    int clothesPage_ = -1;
    int headBinPage_ = -1;
    int simBinPage_ = -1;
    int skinBinPage_ = -1;
    std::vector<FaceEvent> faceEvents_;
    bool outfitsLeft_ = false;
    int hairPage_ = -1;
    CreateSimPersonality personality_;
    CreateSimCosmetics cosmetics_;
    CreateSimClothes clothes_;
    CreateSimHair hair_;
    CreateSimHeadBin headBin_;
    CreateSimHeadBin simBin_;
    CreateSimHeadBin skinBin_;
    std::array<CreateSimStrip, 3> strips_;
    CreateSimSides sides_;
    CreatePetPages pet_;
    PageWidening widening_;
    std::array<int, 2> fitSize_{};
    std::array<int, 2> scriptSize_{1024, 768};
    CreateSimBar bar_;
    std::size_t members_ = 0;
    bool householdShown_ = false;
    bool college_ = false;
    bool optionsShown_ = false;
    NameBox firstName_, lastName_, familyName_, biography_;
};

} // namespace app
