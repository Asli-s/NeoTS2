#pragma once

#include "formats/tga.hpp"
#include "game_scroll_bar.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace app {

// Used where the page's constants don't name the grid's size or item.
struct CreateSimHeadBinDefaults {
    int columns = 3, perPage = 9;
    std::uint32_t itemScript = 0xCB980E53, itemShape = 0xCA200705;
    // Items from Downloads show the custom content mark, and items with no picture a stand-in.
    bool marksDownloaded = false;
};

// Create a Sim's head bin (UI script 0xCB980E88, "Change Head"), Sim bin (0xCB980E86) and custom
// skins panel (0xCB980E92). The collections along the bottom are not done yet.
class CreateSimHeadBin {
public:
    using Defaults = CreateSimHeadBinDefaults;

    struct Source {
        std::vector<std::string> heads;
        std::vector<bool> downloaded;
        std::vector<std::string> names;  // tooltips, may be shorter than heads
        std::function<std::optional<ts2::tga::Pixels>(std::size_t head)> pictureOf;
        std::function<std::string()> worn;  // empty for none
    };

    void attach(ts2::ui::Screen& screen, int page, Defaults defaults = {});
    void detach();
    void setSim(ts2::ui::Screen& screen, Source source, bool listsChanged);
    void open(ts2::ui::Screen& screen);
    // The head clicked, by its place in the list, unless it is the one the Sim has.
    std::optional<std::size_t> clicked(ts2::ui::Screen& screen, int window);
    // The head the Sim has, when `window` is the delete button.
    std::optional<std::size_t> toDelete(const ts2::ui::Screen& screen, int window) const;
    void remove(ts2::ui::Screen& screen, std::size_t head);

private:
    void showPage(ts2::ui::Screen& screen);

    int page_ = -1;
    Source source_;
    std::size_t first_ = 0, columns_ = 3, perPage_ = 9;
    std::uint32_t itemScript_ = 0, itemShape_ = 0;
    bool marksDownloaded_ = false;
    std::vector<int> items_;
    std::map<std::string, std::optional<ts2::tga::Pixels>> pictures_;
    GameScrollBar bar_;
};

} // namespace app
