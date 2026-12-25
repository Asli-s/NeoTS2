#pragma once

#include "behavior_page.hpp"
#include "cell_list.hpp"
#include "command_list.hpp"
#include "game_scroll_bar.hpp"
#include "name_box.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace app {

// "Adopt a Pet" (Dialog type 0x38, UI script 0xFEED8005): the pets waiting for a home by kind, large
// dogs, small dogs and cats, with the chosen one's fee, traits and what it has learned. The player can
// give it another first name.
class AdoptPetDialog {
public:
    struct Pet {
        std::int16_t neighbor = 0;
        int species = 1;  // person data 0xBA: a large dog 1, a small dog 2, a cat 3
        int fee = 0;
        std::string first, last;
        bool female = false;
        std::int16_t personality = 0;  // person data 0xC7
    };
    struct Learned {
        std::vector<std::string> commands;
        std::vector<BehaviorPage::Behavior> behaviors;
    };
    struct Sources {
        std::function<Learned(std::int16_t neighbor)> learned;
        std::function<const ts2::tga::Pixels*(std::int16_t neighbor)> portrait;  // null while it loads
        BehaviorPage::Picture behavior;
    };
    struct Answer {
        std::int16_t neighbor = 0;
        std::string firstName;  // empty when the pet keeps its own
    };

    // Opens on the first kind that has pets, each kind's first pet chosen. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, const std::vector<Pet>& pets, Sources sources);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    // True when the click answers the window. `answer` then holds the choice, or nothing for Cancel.
    bool clicked(ts2::ui::Screen& screen, int window, std::optional<Answer>& answer);
    // The mouse and keys of the name, the command list and the scroll bar. True when one took the event.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);

private:
    struct Kind {
        std::vector<Pet> pets;
        std::size_t chosen = 0;  // each kind keeps its own choice
    };
    const Pet* chosen() const;
    void showKind(ts2::ui::Screen& screen, std::size_t kind);
    void showPets(ts2::ui::Screen& screen);
    void showPet(ts2::ui::Screen& screen);
    void showPage(ts2::ui::Screen& screen, bool behaviors);

    int root_ = -1, modalBefore_ = -1, grid_ = -1;
    Sources sources_;
    std::array<Kind, 3> kinds_;
    std::size_t kind_ = 0;
    CellList cells_;
    GameScrollBar bar_;
    NameBox name_;
    CommandList commands_;
    BehaviorPage behaviors_;
    Learned learned_;
    std::string feeFormat_;
    ts2::tga::Pixels shape_;
    std::vector<std::int16_t> waiting_;  // the pets on the page whose portraits are still loading
};

} // namespace app
