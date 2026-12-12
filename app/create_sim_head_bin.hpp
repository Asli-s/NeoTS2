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

// Create a Sim's head bin (UI script 0xCB980E88, "Change Head"). The collections along the bottom
// are not done yet.
class CreateSimHeadBin {
public:
    struct Source {
        std::vector<std::string> heads;
        std::vector<bool> downloaded;
        std::function<std::optional<ts2::tga::Pixels>(std::size_t head)> pictureOf;
        std::function<std::string()> worn;  // empty for none
    };

    void attach(ts2::ui::Screen& screen, int page);
    void detach();
    void setSim(ts2::ui::Screen& screen, Source source, bool listsChanged);
    void open(ts2::ui::Screen& screen);
    // The head clicked, by its place in the list, unless it is the one the Sim has.
    std::optional<std::size_t> clicked(ts2::ui::Screen& screen, int window);

private:
    void showPage(ts2::ui::Screen& screen);

    int page_ = -1;
    Source source_;
    std::size_t first_ = 0, columns_ = 3, perPage_ = 9;
    std::uint32_t itemScript_ = 0;
    std::vector<int> items_;
    std::map<std::string, std::optional<ts2::tga::Pixels>> pictures_;
    GameScrollBar bar_;
};

} // namespace app
