#pragma once

#include "formats/scenegraph.hpp"
#include "formats/tga.hpp"
#include "game_scroll_bar.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <tuple>
#include <vector>

namespace app {

class CreateSimClothes {
public:
    // Categories are outfit category flags, and parts 4 top, 8 body and 16 bottom.
    struct Source {
        std::function<std::vector<ts2::scenegraph::Link>(std::uint32_t category, std::uint32_t part)> pieces;
        std::function<std::vector<ts2::scenegraph::Link>(std::uint32_t category, std::uint32_t part)> listed;
        std::function<std::vector<ts2::scenegraph::Link>(std::uint32_t category, std::uint32_t part)> worn;
        std::function<std::optional<ts2::tga::Pixels>(const ts2::scenegraph::Link& piece)> pictureOf;
        std::function<bool(const ts2::scenegraph::Link& piece)> deletable;
        std::function<std::uint32_t(const ts2::scenegraph::Link& piece)> product;
        bool seasons = true;
    };
    struct Click {
        enum class Kind { None, Wear, Category } kind = Kind::None;
        ts2::scenegraph::Link piece;
        std::uint32_t category = 0, part = 0;
    };

    void attach(ts2::ui::Screen& screen, int page);
    void detach();
    void setSim(ts2::ui::Screen& screen, Source source, bool listsChanged);
    // Opens on everyday tops, or full outfits when everyday has no tops.
    void open(ts2::ui::Screen& screen);
    Click clicked(ts2::ui::Screen& screen, int window);
    // The worn piece the delete button is for, when `window` is that button.
    std::optional<ts2::scenegraph::Link> toDelete(const ts2::ui::Screen& screen, int window) const;
    std::optional<ts2::scenegraph::Link> picked() const;
    void refill(ts2::ui::Screen& screen);
    // Lists the open part again, on the page it shows.
    void relist(ts2::ui::Screen& screen);
    // True when the page bar took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen);
    std::uint32_t category() const { return category_; }

private:
    bool offers(std::uint32_t category, std::uint32_t parts) const;
    bool offersEachPart(std::uint32_t category) const;
    void showButtons(ts2::ui::Screen& screen);
    void fill(ts2::ui::Screen& screen);
    void showPage(ts2::ui::Screen& screen);

    int page_ = -1;
    std::uint32_t category_ = 1, part_ = 4;
    bool partsOffered_ = false;
    Source source_;
    std::vector<ts2::scenegraph::Link> list_;
    std::size_t first_ = 0, columns_ = 3, perPage_ = 9;
    std::uint32_t itemScript_ = 0;
    std::vector<int> items_;
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>, std::optional<ts2::tga::Pixels>> pictures_;
    GameScrollBar bar_;
};

} // namespace app
