#pragma once

#include "cell_list.hpp"
#include "list_box_rows.hpp"
#include "meter_bar.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace app {

// "Magic Spell Book": the spells and craftables a witch knows, what each spell needs, and the witch's
// skill and alignment. What the book hasn't shown before has a mark.
class SpellbookDialog {
public:
    struct Reagent {
        std::uint32_t guid = 0;
        std::string name;
        int count = 0;
    };
    struct Entry {
        std::string name, description;
        bool fresh = false;
        std::vector<Reagent> reagents;
    };
    // The tabs in the order of their buttons.
    enum Tab : std::size_t { kNeutral, kGood, kEvil, kCraftables, kTabs };
    enum class Side { Evil, Neutral, Good };
    struct Contents {
        std::string name;
        std::int16_t neighbor = 0;
        int skill = 0, alignment = 0;  // 0 to 1000, and -1000 (evil) to 1000 (good)
        Side side = Side::Neutral;     // the emblem
        bool balanced = false;         // the alignment bar shows its neutral picture
        std::array<std::vector<Entry>, kTabs> tabs;
    };

    // Shows it in the middle of a `width` x `height` screen. False when the UI script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Contents contents);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // Puts in the pictures that are ready, a Sim's by neighbor id and an object's by GUID and side.
    void updatePictures(ts2::ui::Screen& screen, const std::function<const ts2::tga::Pixels*(std::int16_t)>& simPicture,
                        const std::function<const ts2::tga::Pixels*(std::uint32_t, std::uint32_t)>& objectPicture);
    // True when the click closes the book.
    bool clicked(ts2::ui::Screen& screen, int window);
    ListBoxRows& list() { return list_; }

private:
    void showTab(ts2::ui::Screen& screen, Tab tab);
    void pick(ts2::ui::Screen& screen, std::size_t entry);
    void showReagents(ts2::ui::Screen& screen);
    void showWitch(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1;
    Contents contents_;
    Tab tab_ = kGood;
    std::size_t picked_ = 0;
    ListBoxRows list_;
    std::vector<int> rows_;
    CellList reagents_;
    struct Wanted {
        int window = -1;
        std::uint32_t guid = 0;
    };
    std::vector<Wanted> wanted_;  // the reagent pictures not put in yet
    MeterBar skill_, good_, evil_;
    bool portrayed_ = false;
};

} // namespace app
