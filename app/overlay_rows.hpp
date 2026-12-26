#pragma once

#include "formats/scenegraph.hpp"
#include "formats/tga.hpp"
#include "game_scroll_bar.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace app {

// The Delete Custom Content button of every page that has one.
constexpr std::uint32_t kDeleteCustomButton = 0x2CFD6FDC;

// Read as C reads a number, so "0x8c159283" too.
std::uint32_t tableNumber(const std::vector<std::string>& lines, std::string_view name, std::uint32_t fallback);

// A grid's columns and choices a page from a script's constants, so a mod's wider layout shows more.
// Capped so a broken script can't load an unbounded page of items.
std::pair<std::size_t, std::size_t> scriptGridSize(const std::vector<std::string>& constants, const char* columnsName,
                                                   const char* perPageName, int columns, int perPage);

// The page bars' pictures differ between Create a Sim and Change Appearance.
struct OverlayRowsBar {
    std::uint32_t track = 0xCF091020, thumb = 0xCF091010;
};

// The face overlay rows ("overlays component" windows) of Create a Sim's makeup page and the
// mirror's Change Appearance dialog, and a pet's ears and tails ("body options component").
class OverlayRows {
public:
    struct Choice {
        std::string family;
        std::uint32_t product = 0xFFFF;
        std::optional<ts2::scenegraph::Link> icon;
        std::uint32_t subtype = 0, bin = 0;
        bool mesh = false;
        bool deletable = false;  // its package can be deleted from Downloads
        bool disabled = false;
    };
    // `bins` filters only when it names any. pictureOf's nullopt keeps the item's own picture.
    struct Source {
        std::function<std::vector<Choice>(const std::vector<std::uint32_t>& subtypes, const std::vector<std::uint32_t>& bins,
                                          const std::string& hairTone)>
            overlaysOf;
        std::function<std::optional<std::uint32_t>(const std::string& family)> binOf;
        std::function<std::optional<ts2::tga::Pixels>(const Choice& choice, const std::string& hairTone)> pictureOf;
    };
    // A `swap` row always has one worn. A pick takes its place, and picking the worn one keeps it.
    struct Kinds {
        std::uint32_t component;
        std::vector<std::uint32_t> subtypes, bins;
        bool swap = false;
    };

    using BarPictures = OverlayRowsBar;
    static constexpr BarPictures kCreateSimBar{0xCA200405, 0xCA200400};
    void attach(ts2::ui::Screen& screen, int root, std::span<const Kinds> rows, BarPictures bar = {});
    void clear();
    // `faceTone` colours eyebrows and facial hair. Every row lists anew.
    void setSource(Source source, std::vector<std::string> worn, std::string faceTone);
    // For another Sim, whose pictures differ.
    void forgetPictures() { pictures_.clear(); }
    void setFaceTone(std::string tone);
    // Shows once the rows are filled again.
    void setWorn(std::vector<std::string> worn) { worn_ = std::move(worn); }
    void setKinds(std::size_t row, std::vector<std::uint32_t> subtypes, std::vector<std::uint32_t> bins);
    const std::vector<std::uint32_t>& bins(std::size_t row) const { return rows_[row].bins; }
    void fill(ts2::ui::Screen& screen, std::size_t row);
    // A released button. Nullopt when it isn't a row's, else whether a pick changed the worn list.
    std::optional<bool> clicked(ts2::ui::Screen& screen, int window);
    // True when a page bar took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen);
    bool offers(const std::vector<std::uint32_t>& subtypes, const std::vector<std::uint32_t>& bins) const;
    // The worn family to delete, when `window` is a row's delete button.
    std::optional<std::string> toDelete(const ts2::ui::Screen& screen, int window);
    void relist(bool keepsPage = true);

    const std::vector<std::string>& worn() const { return worn_; }
    // The family the last pick put on, empty for none.
    const std::string& picked() const { return picked_; }
    const std::string& faceTone() const { return faceTone_; }

private:
    struct Row {
        std::uint32_t component = 0;
        std::vector<std::uint32_t> subtypes, bins;
        bool none = true;
        bool built = false;
        bool keepsPage = false;  // when it lists anew
        bool swap = false;
        std::vector<Choice> choices;  // the none button's has no family
        std::size_t first = 0;
        std::size_t columns = 4, perPage = 4;
        std::uint32_t itemScript = 0;
        std::vector<int> items;
        GameScrollBar bar;
    };
    void show(ts2::ui::Screen& screen, Row& row);
    void pick(ts2::ui::Screen& screen, Row& row, const Choice& choice);
    Row* rowOf(const ts2::ui::Screen& screen, int window);

    int root_ = -1;
    std::vector<Row> rows_;
    Source source_;
    std::vector<std::string> worn_;
    std::string picked_;
    std::string faceTone_;
    std::map<std::string, std::optional<ts2::tga::Pixels>> swatches_;
    std::map<std::pair<std::string, std::string>, std::optional<ts2::tga::Pixels>> pictures_;
};

} // namespace app
