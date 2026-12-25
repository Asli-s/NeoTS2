#pragma once

#include "description_box.hpp"
#include "dialog_box.hpp"
#include "list_box_rows.hpp"
#include "platform/platform.hpp"
#include "sim/sim_groups.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The windows for groups of Sims. "Gather Sims Together in Groups!" (UI script 0xCAFE0050) makes and
// deletes the asker's groups and moves Sims in and out of them. "Group Phone Book" (0xCAFE0056) only
// picks one. Nothing reaches the neighborhood before OK (see SimGroups).
class GroupDialog {
public:
    // A Sim the lists can show.
    struct Sim {
        std::int16_t neighbor = 0;
        std::uint32_t guid = 0;
        std::string first, last;
        bool playable = false;  // shows the plumbob
        bool known = false;     // to the asker, who is known too
    };
    struct Texts {
        std::string groups, known, members, noGroups;  // the headings, each with a %s
        std::string newName;                           // the name box's text at first
        std::string removeSelf, removeLast, deleteShared, nameUsed;
        std::string yes, no, ok;
        std::string most;  // the line that tells the limit, empty for none
    };
    struct Setup {
        bool picks = false;  // the phone book
        int limit = 0;       // the most Sims in a group
        Sim asker;
        std::vector<Sim> sims;  // the others
        Texts texts;
        std::function<const ts2::tga::Pixels*(std::int16_t)> picture;  // a neighbor's portrait, null while loading
    };
    enum class Answer { None, Ok, Cancel };

    // False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, ts2::sim::SimGroups groups, Setup setup);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    Answer clicked(ts2::ui::Screen& screen, int window);
    // True when a list or the name box took the event. Enter accepts the name box and Escape closes it.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);

    ts2::sim::SimGroups& groups() { return *groups_; }
    // The name of the group picked, empty without one.
    const std::string& picked() const { return group_; }

private:
    enum List : std::size_t { kGroups, kKnown, kMembers };
    struct Rows {
        ListBoxRows list;
        std::vector<int> windows;
        std::optional<std::size_t> picked;
    };
    enum class Asked { Nothing, RemoveSelf, Delete, Message };

    const Sim* sim(std::int32_t guid) const;
    std::size_t playableMembers() const;
    const Sim* pickedSim() const;
    void makeRows(ts2::ui::Screen& screen, List which, const std::vector<std::string>& names, const std::vector<const Sim*>& sims);
    void showGroups(ts2::ui::Screen& screen);
    void showSims(ts2::ui::Screen& screen);
    void showPicked(ts2::ui::Screen& screen);
    void pickGroup(ts2::ui::Screen& screen, const std::string& name);
    void pickFirstGroup(ts2::ui::Screen& screen);
    // Picks a Sim of one list, the last when `row` is past it, or the other list's first when it is empty.
    void pickSim(ts2::ui::Screen& screen, List which, std::size_t row);
    void move(ts2::ui::Screen& screen, List from);
    void removePicked(ts2::ui::Screen& screen);
    void deleteGroup(ts2::ui::Screen& screen);
    void ask(ts2::ui::Screen& screen, Asked what, const std::string& title, const std::string& text);
    void openNameBox(ts2::ui::Screen& screen);
    void closeNameBox(ts2::ui::Screen& screen);
    void acceptName(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1, width_ = 0, height_ = 0;
    Setup setup_;
    std::optional<ts2::sim::SimGroups> groups_;
    std::string group_;
    std::vector<std::string> names_;
    std::array<Rows, 3> rows_;
    std::vector<const Sim*> known_, members_;
    std::vector<const ts2::tga::Pixels*> shown_;  // the members' portraits as last drawn
    const ts2::tga::Pixels* portrait_ = nullptr;
    DialogBox question_;
    Asked asked_ = Asked::Nothing;
    int nameRoot_ = -1, nameModalBefore_ = -1;
    DescriptionBox name_;
    bool offersFirst_ = false;  // the name box still opens by itself, as there is no group
};

} // namespace app
