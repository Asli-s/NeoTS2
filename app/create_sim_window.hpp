#pragma once

#include "content/wants.hpp"
#include "create_sim_bar.hpp"
#include "create_sim_clothes.hpp"
#include "create_sim_head_bin.hpp"
#include "create_sim_cosmetics.hpp"
#include "create_sim_hair.hpp"
#include "create_sim_personality.hpp"
#include "create_sim_sides.hpp"
#include "name_box.hpp"
#include "platform/platform.hpp"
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
        None, CancelHousehold, CreateFamily, NewSim, EditMember, DeleteMember, AcceptSim, CancelSim, Random, Age, Gender, Skin, Undo, Redo, Aspiration, Zodiac, TurnOnSlot, Face, Clothes, Hair, Head
    };
    struct Click {
        Action action = Action::None;
        std::uint32_t flag = 0;  // an age, gender or aspiration flag, a sign from 1, or a turn-on slot, household Sim or head from 0
        std::string tone;        // a skin tone's GUID
        CreateSimClothes::Click clothes;
    };
    struct Sim {
        std::uint32_t age = 8, gender = 2;
        std::string skin;
        std::string firstName, lastName;
        ts2::sim::MadePerson person;
        bool canUndo = false, canRedo = false;
        bool inHousehold = false;  // hides the dice and the Sim bin
    };

    // `college` picks the versions of the buttons a college shows, for a household of students, and
    // `pets` the ones shown with Pets installed, as `pleasure` does for the Pleasure aspiration. `wants`,
    // which may be null, gives the aspirations' lifetime wants and has to outlive the window.
    void open(ts2::ui::Screen& screen, int height, bool college, bool pets, bool pleasure, const ts2::content::WantDefinitions* wants);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // With `pagesRight` the tabs start at the screen's middle, unless the game has them further right.
    void fit(ts2::ui::Screen& screen, int width, int height, bool pagesRight);

    void showHousehold(ts2::ui::Screen& screen);
    void showMembers(ts2::ui::Screen& screen, const std::vector<CreateSimBar::Member>& members) { bar_.showMembers(screen, members); }
    void showSim(ts2::ui::Screen& screen, const Sim& sim);

    // A released button. Those that only change what the window shows are done here.
    Click clicked(ts2::ui::Screen& screen, int window);
    // Opens the page where a Sim that can't be accepted yet is put right.
    void showProblem(ts2::ui::Screen& screen, ts2::sim::MadeSimProblem problem);

    // The names in the boxes. A family's Sims all have the family's name, and students each their own.
    std::string firstName() const { return firstName_.name(); }
    std::string lastName() const { return (college_ ? lastName_ : familyName_).name(); }
    std::string familyName() const { return familyName_.name(); }
    std::string biography() const { return biography_.name(); }
    CreateSimPersonality& personality() { return personality_; }
    CreateSimCosmetics& cosmetics() { return cosmetics_; }
    CreateSimClothes& clothes() { return clothes_; }
    CreateSimHair& hair() { return hair_; }
    CreateSimHeadBin& headBin() { return headBin_; }
    // Offers the text boxes a mouse or key event at (x, y) of the UI. True when one took it.
    bool nameEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void leaveNames(ts2::ui::Screen& screen);  // no text box has the keyboard any more
    void tick(ts2::ui::Screen& screen);        // called each frame
    // Which way its held buttons turn the Sim (1 clockwise, -1 the other way) and zoom (1 in, -1 out),
    // 0 when none is held.
    int turning(const ts2::ui::Screen& screen) const;
    // In order: true for EditFace as a face page shows, false for DoneEditFace as one hides.
    std::vector<bool> takeFaceEvents() { return std::exchange(faceEvents_, {}); }
    int zooming(const ts2::ui::Screen& screen) const;
    // Whether a press at (x, y) of the UI starts turning the Sim with the mouse.
    bool turnsAt(const ts2::ui::Screen& screen, int x, int y) const;

private:
    int heldWay(const ts2::ui::Screen& screen, std::uint32_t one, std::uint32_t other) const;
    void enableTools(ts2::ui::Screen& screen, bool enabled);
    int loadPage(ts2::ui::Screen& screen, std::uint32_t script);
    void openFirstPage(ts2::ui::Screen& screen);
    void openTab(ts2::ui::Screen& screen, std::uint32_t tab);
    void showBiography(ts2::ui::Screen& screen, bool shown);
    void openNames(ts2::ui::Screen& screen);
    void showWholeName(ts2::ui::Screen& screen);
    std::array<NameBox*, 4> names() { return {&firstName_, &lastName_, &familyName_, &biography_}; }

    int root_ = -1, puck_ = -1;
    int controls_ = -1;  // what surrounds the Sim's pages: their tabs, cancel, undo and redo
    int page_ = -1, personalityPage_ = -1;  // the first page and the last
    int cosmeticsPage_ = -1;
    int clothesPage_ = -1;
    int headBinPage_ = -1;
    std::vector<bool> faceEvents_;
    int hairPage_ = -1;
    CreateSimPersonality personality_;
    CreateSimCosmetics cosmetics_;
    CreateSimClothes clothes_;
    CreateSimHair hair_;
    CreateSimHeadBin headBin_;
    CreateSimSides sides_;
    CreateSimBar bar_;
    bool college_ = false;
    NameBox firstName_, lastName_, familyName_, biography_;
};

} // namespace app
