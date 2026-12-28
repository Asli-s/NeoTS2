#pragma once

#include "formats/tga.hpp"
#include "game_scroll_bar.hpp"
#include "name_box.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// Used where the page's constants don't name the grid's size or item.
struct CreateSimHeadBinDefaults {
    int columns = 3, perPage = 9;
    std::uint32_t itemScript = 0xCB980E53, itemShape = 0xCA200705;
    // Items from Downloads show the custom content mark, and items with no picture a stand-in.
    bool marksDownloaded = false;
    std::uint32_t itemName = 0;
    std::size_t nameLetters = 0;
    bool takesAgain = false;
    bool drawsLater = false;
};

// Create a Sim's head bin (UI script 0xCB980E88, "Change Head"), Sim bin (0xCB980E86) and custom
// skins panel (0xCB980E92). See CreateSimStrip for the collections.
class CreateSimHeadBin {
public:
    using Defaults = CreateSimHeadBinDefaults;

    struct Source {
        std::vector<std::string> heads;
        std::vector<bool> downloaded;
        std::vector<std::uint32_t> products;  // for the star and pack logo (see showPackMarks), empty to leave them alone
        std::vector<std::string> names;
        std::function<std::optional<ts2::tga::Pixels>(std::size_t head)> pictureOf;
        std::function<std::string()> worn;  // empty for none
    };

    void attach(ts2::ui::Screen& screen, int page, Defaults defaults = {});
    void detach();
    void setSim(ts2::ui::Screen& screen, Source source, bool listsChanged);
    void setHeads(ts2::ui::Screen& screen, std::vector<std::string> heads, std::vector<bool> downloaded, std::vector<std::uint32_t> products);
    void open(ts2::ui::Screen& screen);
    void tick(ts2::ui::Screen& screen);
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    std::optional<std::size_t> clicked(ts2::ui::Screen& screen, int window);
    std::optional<std::size_t> picked() const;
    std::optional<std::size_t> toDelete(const ts2::ui::Screen& screen, int window) const;
    void remove(ts2::ui::Screen& screen, std::size_t head);
    std::vector<NameBox*> nameBoxes();
    std::optional<std::pair<std::string, std::string>> takeRenamed(bool typing);
    void setItemName(ts2::ui::Screen& screen, const std::string& head, const std::string& name);
    void leaveNames(ts2::ui::Screen& screen);

private:
    void showPage(ts2::ui::Screen& screen);
    void drawPicture(ts2::ui::Screen& screen, std::size_t head);
    void showPicture(ts2::ui::Screen& screen, std::size_t head);
    void showBarPage(ts2::ui::Screen& screen);
    void keepNames(bool typing);

    int page_ = -1;
    Source source_;
    std::size_t first_ = 0, columns_ = 3, perPage_ = 9;
    Defaults options_;
    std::vector<int> items_;
    struct ItemName {
        std::string head;
        NameBox box;
        std::string shown;
    };
    std::vector<ItemName> itemNames_;
    std::vector<std::pair<std::string, std::string>> renamed_;
    std::map<std::string, std::optional<ts2::tga::Pixels>> pictures_;
    GameScrollBar bar_;
};

} // namespace app
