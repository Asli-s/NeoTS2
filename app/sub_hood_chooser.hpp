#pragma once

#include "formats/tga.hpp"
#include "list_box_rows.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ts2::content {
class UiData;
}

namespace app {

// The chooser the main menu's neighborhood preview opens from a sub-neighborhood button: a list of
// the neighborhood's sub-neighborhoods of that kind with the picked one's picture and description.
class SubHoodChooser {
public:
    struct Item {
        std::string name, description;
        std::optional<ts2::tga::Pixels> picture;
        std::filesystem::path package;
    };

    // Shows the chooser of neighborhood type `type` (2 to 5) centered over `parent`, with the first
    // item picked. False when there is nothing to list or the type has no chooser.
    bool open(ts2::ui::Screen& screen, ts2::content::UiData& data, int parent, const std::string& hoodName, std::vector<Item> items,
              std::uint32_t type);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    // What a click asks for: nothing, closing, or playing `items[played]`.
    struct Answer {
        enum class Kind { None, Closed, Play } kind = Kind::None;
        std::size_t played = 0;
    };
    Answer clicked(ts2::ui::Screen& screen, int window);
    // Play or Close, as Enter and Escape press them.
    Answer key(ts2::ui::Screen& screen, bool play);
    const Item& item(std::size_t n) const { return items_.at(n); }
    // The mouse and the wheel on the list (see ListBoxRows), while the chooser shows.
    ListBoxRows* list() { return root_ >= 0 ? &list_ : nullptr; }

private:
    void pick(ts2::ui::Screen& screen, std::size_t row);

    int root_ = -1;
    int modalBefore_ = -1;
    std::vector<Item> items_;
    std::vector<int> rows_, rowMarks_;  // each row's button and its picked background
    std::size_t picked_ = 0;
    ListBoxRows list_;
};

} // namespace app
