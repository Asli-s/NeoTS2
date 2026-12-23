#pragma once

#include "name_box.hpp"
#include "platform/platform.hpp"
#include "sim/made_household.hpp"
#include "sim/send_to_college.hpp"
#include "sim_picker_dialog.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace app {

// "Gather a Household Together for College!" (UI script 0x49000018), from the family bin's Send Sims
// to College button: the teens who can go, those picked, the new household's name and its money.
class SendToCollegeDialog {
public:
    struct Teen {
        std::int16_t neighbor = 0;
        std::string first, last;
        ts2::tga::Pixels picture;
        bool household = false;   // of a household the player can play, marked with a plumb bob
        std::int32_t brings = 0;  // the money it brings
    };

    // `hoodName` is the main neighborhood's. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, const std::string& hoodName, std::vector<Teen> teens);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return picker_.isOpen(); }

    enum class Answer { None, Send, Cancel };
    Answer clicked(ts2::ui::Screen& screen, int window);
    // The Sims picked, in the list's order.
    std::vector<std::int16_t> picked() const { return picker_.picked(); }
    std::string name() const { return name_.name(); }
    // Whether the name is missing or holds a letter the game refuses.
    ts2::sim::MadeFamilyProblem nameProblem() const;
    void focusName(ts2::ui::Screen& screen) { name_.focus(screen); }

    // The name's mouse and keys, the mouse at (x, y) in UI pixels. True when the name took the event.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);
    std::array<ListBoxRows*, 2> lists() { return picker_.lists(); }

private:
    void showSim(ts2::ui::Screen& screen);
    std::int32_t brings(std::int16_t neighbor) const;

    SimPickerDialog picker_;
    NameBox name_;
    std::vector<Teen> teens_;
};

} // namespace app
