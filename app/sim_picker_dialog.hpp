#pragma once

#include "list_box_rows.hpp"
#include "meter_bar.hpp"
#include "phone_book_dialog.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The game's Sim picker (Dialog type 0x46, "Pick Sims" before a trip), in the party guest list's UI
// script 0x8C159242. Both lists open sorted A-Z with the first Sim on the left picked. A restaurant's
// menu (Dialog type 0x33) is picked in the same way from its dishes, in script 0xABBA4750.
class SimPickerDialog {
public:
    using Entry = PhoneBookDialog::Entry;
    struct Texts {
        std::string title, available, picked;
        // The line under the picked list, with %d for the limit. Empty hides it.
        std::string most;
    };
    struct Style {
        std::uint32_t script = 0x8C159242;
        std::uint32_t mark = 0;  // a picture before the names of the `marked` Sims, none when 0
        std::set<std::int16_t> marked;
        PhoneBookDialog::Sort sort = PhoneBookDialog::Sort::Name;
        // Each side's sort buttons: A-Z, relationship and chemistry.
        std::array<std::array<std::uint32_t, 3>, 2> sorts{{{0x3000, 0x4000, 0xE000}, {0x7000, 0x8000, 0xF000}}};
        bool ownTexts = false;       // the script's texts stay as they are
        bool relationMarks = false;  // the asker's love and friend marks at the end of each row
        std::uint32_t portraitShape = 0xA9590995;
        std::set<std::int16_t> starting;               // the entries that open in the picked list
        std::map<std::int16_t, std::int16_t> skills;   // the skill bar's value for each entry, 0 to 10
        std::map<std::int16_t, std::uint32_t> endMarks;  // a picture at the end of an entry's row
        std::uint32_t ok = 0xAAAA, cancel = 0xBBBB, portrait = 0x9002;
        bool needsPicked = false;     // OK waits until someone is in the picked list
        bool firstAfterMove = false;  // a move picks the first row left, not the one in the moved row's place
    };
    static constexpr std::uint32_t kMenuScript = 0xABBA4750;
    // "Who Do You Want to Give Up for Adoption?" (Dialog type 0x37). `marks` as in Style::endMarks.
    static Style giveUpPets(std::map<std::int16_t, std::uint32_t> marks);
    // The mark such a row gets for what the asker feels for the pet, by the relationship's flags. Only
    // the strongest shows, and a best friend has none. 0 for none.
    static std::uint32_t petMark(int relationshipFlags, bool askerIsPet);

    // `limit` is the most Sims that can be picked, none when 0 or less. An empty title or heading
    // keeps the script's own. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, const Texts& texts, int limit, std::vector<Entry> entries, Style style);
    bool open(ts2::ui::Screen& screen, int width, int height, const Texts& texts, int limit, std::vector<Entry> entries) {
        return open(screen, width, height, texts, limit, std::move(entries), Style{});
    }
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    int root() const { return root_; }
    const Entry* chosen() const;
    std::vector<std::int16_t> picked() const;
    void updatePictures(ts2::ui::Screen& screen, const std::function<const ts2::tga::Pixels*(std::int16_t)>& pictureOf);
    // A released button or a click on a row. True when the dialog is answered: then `answer` is the
    // neighbors picked in the picked list's order, or nothing for Cancel.
    bool clicked(ts2::ui::Screen& screen, int window, std::optional<std::vector<std::int16_t>>& answer);
    std::array<ListBoxRows*, 2> lists() { return {&side_[0].list, &side_[1].list}; }

private:
    using Sort = PhoneBookDialog::Sort;
    struct Side {
        std::vector<Entry> entries;
        std::vector<int> rows;
        ListBoxRows list;
        Sort sort = Sort::Name;
        std::optional<std::size_t> picked;
    };

    void makeRows(ts2::ui::Screen& screen, std::size_t side);
    void sortSide(ts2::ui::Screen& screen, std::size_t side, Sort sort);
    void pick(ts2::ui::Screen& screen, std::size_t side, std::optional<std::size_t> row);
    void move(ts2::ui::Screen& screen, std::size_t from);
    bool hasRoom() const;
    void showPicked(ts2::ui::Screen& screen);

    int root_ = -1;
    int modalBefore_ = -1;
    int limit_ = 0;
    Style style_;
    MeterBar skill_;
    std::array<Side, 2> side_;  // the Sims to choose from, then those picked
};

} // namespace app
