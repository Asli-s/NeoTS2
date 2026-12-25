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
#include <string>
#include <utility>
#include <vector>

namespace app {

// What the game's Buy Clothing, Buy Jewelry and Buy Collar windows share: a figure trying the pieces on beside two
// tabs, the rack, with buttons for the age and gender to shop for, and the cart with its total. A
// player's shop shows the rack's stock too. Dragging the figure turns it.
class ShopDialog {
public:
    using Piece = ts2::scenegraph::Link;
    struct Goods {
        std::uint32_t age = 8, gender = 1;  // the buyer's, as flags
        std::int32_t price = 0, funds = 0;
        // The rack's stock and its most, 0 for a rack that never runs out.
        std::int32_t stock = 0, mostStock = 0;
        std::vector<Piece> cart;  // what the cart holds at first
        std::function<bool(const Piece&)> owned;
        std::function<bool(const Piece&)> downloaded;
        std::function<std::uint32_t(const Piece&)> product;  // the pack it came with, 1 the base game
        std::function<std::optional<ts2::tga::Pixels>(const Piece&)> pictureOf;
    };
    // The buyer's answer: what stays in the cart, or nothing at all for Cancel.
    using Answer = std::optional<std::vector<Piece>>;

    virtual ~ShopDialog() = default;
    ShopDialog(const ShopDialog&) = delete;
    ShopDialog& operator=(const ShopDialog&) = delete;

    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button. True when it closes the window, and `answer` then says with what.
    std::optional<bool> clicked(ts2::ui::Screen& screen, int window);
    const Answer& answer() const { return answer_; }

    // Turning the figure (see PlanOutfitDialog).
    bool overSimView(const ts2::ui::Screen& screen, int x, int y) const;
    void startTurn(int x) { turnFrom_ = x; }
    void turnTo(int x);
    std::array<int, 2> endTurn(const ts2::ui::Screen& screen);
    bool turning() const { return turnFrom_.has_value(); }
    // Once a frame: draws the figure again when it has turned, or while its hair `swings`.
    void update(ts2::ui::Screen& screen, bool swings);
    // Takes the mouse for the open list's page bar. True when the bar used it.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);

protected:
    ShopDialog() = default;
    ShopDialog(ShopDialog&&) = default;
    ShopDialog& operator=(ShopDialog&&) = default;

    // How a list of pieces is laid out: the script's constants for its rows and columns, the script
    // of one item and the image its picture is cut to.
    struct Layout {
        const char* rows = "";
        const char* columns = "";
        std::uint32_t item = 0, shape = 0;
        const char* gapX = "";  // the constants for the space between items, none when they touch
        const char* gapY = "";
    };
    // The windows of the script whose ids differ between the shops.
    struct Controls {
        std::uint32_t ok = 0x6CC7318B, cancel = 0x6CC73195;
        std::optional<std::uint32_t> simView = 0x2CC7315A;  // none in a window without a figure
        std::uint32_t rackPage = kRackPage, cartPage = 0x2CCDF792;
        std::uint32_t cartList = 0x2CCDF792;  // the window that holds the cart's list and arrows
        std::uint32_t constants = 0x0CC73D96;
        bool ownConstants = false;  // whether each list has constants of its own
        std::uint32_t itemButton = 0x5, itemPicture = 0x6;
    };
    static constexpr std::uint32_t kRackPage = 0xECCDF759;
    static constexpr std::uint32_t kSquareItem = 0x8C159252, kSquareShape = 0xA9B30285, kTallShape = 0xA9B30295;

    virtual const Controls& controls() const;
    virtual const std::vector<Piece>& offered() const = 0;  // what the rack shows now
    virtual Layout rackLayout() const = 0;
    virtual Layout cartLayout() const = 0;
    virtual std::uint32_t rackList() const { return kRackPage; }  // the window that holds the rack's list and arrows
    virtual bool sells(std::uint32_t age) = 0;                    // whether the rack has anything for this age
    virtual void pickStart() = 0;                                 // sets the rack's pick as its list opens
    virtual void picked() = 0;                                    // a rack piece was clicked
    virtual void added() {}                                       // the rack's pick went into the cart
    virtual void shopFor(ts2::ui::Screen& screen, std::uint32_t age, std::uint32_t gender) = 0;
    virtual void showRackButtons(ts2::ui::Screen& screen) = 0;
    virtual bool rackButton(ts2::ui::Screen& screen, std::uint32_t id) = 0;  // a button of the window's own
    virtual std::optional<ts2::tga::Pixels> figure(unsigned width, unsigned height, float turn) = 0;
    virtual bool canAccept() const;  // whether OK is lit
    // OK was pressed. False when the window stays open for a question.
    virtual bool accept(ts2::ui::Screen& screen);
    virtual bool asking() const { return false; }  // whether that question is open
    virtual std::optional<bool> questionClicked(ts2::ui::Screen&, int) { return std::nullopt; }
    virtual void closeQuestion(ts2::ui::Screen&) {}
    virtual void forget() = 0;  // back to a closed window

    bool openWindow(ts2::ui::Screen& screen, int width, int height, std::uint32_t script, Goods goods);
    void openList(ts2::ui::Screen& screen);
    void startList(ts2::ui::Screen& screen);
    void showAll(ts2::ui::Screen& screen);
    void showList(ts2::ui::Screen& screen);
    void showButtons(ts2::ui::Screen& screen);
    void showAges(ts2::ui::Screen& screen);
    void showSimView(ts2::ui::Screen& screen);
    std::vector<Piece> sortedCart() const;
    // The first piece marked in the open list, in the list's order.
    std::optional<Piece> firstMarked() const;

    int root_ = -1;
    int width_ = 0, height_ = 0;
    Goods goods_;
    Answer answer_;
    std::uint32_t age_ = 0, gender_ = 0;
    bool cartTab_ = false;
    std::optional<Piece> rackPick_;  // the rack piece marked
    std::vector<Piece> cart_;
    std::size_t rackFirst_ = 0, cartFirst_ = 0, rows_ = 2, columns_ = 3;
    int gapX_ = 0, gapY_ = 0;

private:
    const std::vector<Piece>& shown() const { return cartTab_ ? cart_ : offered(); }
    std::size_t& first() { return cartTab_ ? cartFirst_ : rackFirst_; }
    bool inCart(const Piece& piece) const;
    bool canAdd() const;
    bool changed() const;
    std::int64_t total() const;
    int listWindow(const ts2::ui::Screen& screen, bool cart) const;
    void setPageSize(const ts2::ui::Screen& screen);
    void turnPage(ts2::ui::Screen& screen);
    void showItem(ts2::ui::Screen& screen, int item, const Piece& piece, std::uint32_t shape);
    void showStock(ts2::ui::Screen& screen);
    bool itemClicked(ts2::ui::Screen& screen, int window);
    void addToCart(ts2::ui::Screen& screen);
    void removeFromCart(ts2::ui::Screen& screen);

    int modalBefore_ = -1;
    std::uint32_t script_ = 0;
    std::vector<Piece> cartPicks_;
    std::array<GameScrollBar, 2> bars_;  // the rack's and the cart's
    std::vector<int> items_;
    std::map<std::array<std::uint32_t, 4>, std::optional<ts2::tga::Pixels>> pictures_;  // by the piece's key
    std::string itemsText_, totalText_;
    ts2::tga::Pixels stockFill_, stockGradient_;
    float turn_ = 0;
    std::optional<int> turnFrom_;
    bool turned_ = false;
};

} // namespace app
