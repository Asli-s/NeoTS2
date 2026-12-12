#pragma once

#include "content/wants.hpp"
#include "create_sim_personality.hpp"
#include "name_box.hpp"
#include "platform/platform.hpp"
#include "sim/made_person.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace app {

// Create a Sim's window (UI script 0xCB980E50): the puck, and beside it the household's name or the
// edited Sim's pages.
class CreateSimWindow {
public:
    enum class Action {
        None, CancelHousehold, NewSimMenu, NewSim, AcceptSim, CancelSim, Random, Age, Gender, Skin, Undo, Redo, Aspiration, Zodiac, TurnOnSlot
    };
    struct Click {
        Action action = Action::None;
        std::uint32_t flag = 0;  // an age, gender or aspiration flag, a sign from 1 or a turn-on slot from 0
        std::string tone;        // a skin tone's GUID
    };
    struct Sim {
        std::uint32_t age = 8, gender = 2;
        std::string skin;
        std::string firstName, lastName;
        ts2::sim::MadePerson person;
        bool canUndo = false, canRedo = false;
    };

    // `college`, `pets` and `pleasure` pick the versions of buttons the script has for them. `wants` may
    // be null and has to outlive the window.
    void open(ts2::ui::Screen& screen, int height, bool college, bool pets, bool pleasure, const ts2::content::WantDefinitions* wants);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    void showHousehold(ts2::ui::Screen& screen);
    void toggleNewSimMenu(ts2::ui::Screen& screen);
    void showSim(ts2::ui::Screen& screen, const Sim& sim);

    // Buttons that only change what the window shows are handled here.
    Click clicked(ts2::ui::Screen& screen, int window);
    void showProblem(ts2::ui::Screen& screen, ts2::sim::MadeSimProblem problem);

    // A family's Sims all have the family's name, and students each their own.
    std::string firstName() const { return firstName_.name(); }
    std::string lastName() const { return (college_ ? lastName_ : familyName_).name(); }
    std::string biography() const { return biography_.name(); }
    CreateSimPersonality& personality() { return personality_; }
    // True when a text box took the event.
    bool nameEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void leaveNames(ts2::ui::Screen& screen);
    void tick(ts2::ui::Screen& screen);
    // Which way its held buttons turn the Sim (1 clockwise, -1 the other way) and zoom (1 in, -1 out),
    // 0 when none is held.
    int turning(const ts2::ui::Screen& screen) const;
    int zooming(const ts2::ui::Screen& screen) const;
    bool turnsAt(const ts2::ui::Screen& screen, int x, int y) const;

private:
    int heldWay(const ts2::ui::Screen& screen, std::uint32_t one, std::uint32_t other) const;
    void enableTools(ts2::ui::Screen& screen, bool enabled);
    int loadPage(ts2::ui::Screen& screen, std::uint32_t script);
    void openFirstPage(ts2::ui::Screen& screen);
    void openTab(ts2::ui::Screen& screen, std::uint32_t tab);
    void showBiography(ts2::ui::Screen& screen, bool shown);
    void openBar(ts2::ui::Screen& screen);
    void openNames(ts2::ui::Screen& screen);
    void showWholeName(ts2::ui::Screen& screen);
    std::array<NameBox*, 4> names() { return {&firstName_, &lastName_, &familyName_, &biography_}; }

    int root_ = -1, puck_ = -1;
    int controls_ = -1;
    int page_ = -1, personalityPage_ = -1;
    CreateSimPersonality personality_;
    int bar_ = -1, newSim_ = -1;
    bool college_ = false;
    NameBox firstName_, lastName_, familyName_, biography_;
};

} // namespace app
