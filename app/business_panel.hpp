#pragma once

#include "badge_list.hpp"
#include "formats/business.hpp"
#include "formats/tga.hpp"
#include "meter_bar.hpp"
#include "popup_fade.hpp"
#include "ui/screen.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// Open for Business's panel in the screen's top right corner, shown while an owned business is played:
// a strip of tabs that each open a page (business information, cash flow, employees, customer
// loyalty and the build tools) and, beside the collapse button, the business's rank, value or profit.
class BusinessPanel {
public:
    enum class Page { None, Info, CashFlow, Employees, Customers, BuildTools };

    // Loads the panel, hidden. Without Open for Business there is no panel, and nothing here does anything.
    void attach(ts2::ui::Screen& screen);
    // Uses the panel in another window, `window` of its script, which has no strip to collapse and no build
    // tools. It opens on the information page, and a page always is open.
    void attachIn(ts2::ui::Screen& screen, int window);
    // Takes away what is outside the panel. Call it before its window is removed.
    void detach();
    int window() const { return panel_; }
    void show(bool visible);
    bool shown() const { return shown_; }
    // The page open, none while the panel is collapsed or hidden.
    Page page() const;

    // Handles a click on the panel. Returns whether it was on the panel.
    bool clicked(int window);
    // Does what a click on tab `tab` (1 to 5) does: opens its page, or closes it when it is open.
    void tabKey(int tab);
    // Whether the build tools can be opened. Their page closes when they can't.
    void enableBuildTools(bool enabled);
    // Opens or closes the strip of tabs, and the open page with it.
    void toggleExpanded();
    // The neighbor whose card `window` is the frame of, while that Sim is on the lot.
    std::optional<std::int16_t> cardSim(int window) const;
    // The neighbor on the lot whose card was clicked, taken once.
    std::optional<std::int16_t> takeClicked() { return std::exchange(clicked_, std::nullopt); }
    // Whether the business perks button was clicked, taken once.
    bool takePerksClicked() { return std::exchange(perksClicked_, false); }
    // The build tools: the price level things are marked for sale at (1 to 7), and whether Buy and Build
    // mode buy at wholesale.
    int priceLevel() const { return priceLevel_; }
    bool wholesale() const { return wholesale_; }
    // Whether the For Sale tool's button was clicked, taken once.
    bool takeForSaleClicked() { return std::exchange(forSaleClicked_, false); }
    // Whether the wholesale button was clicked, taken once.
    bool takeWholesaleClicked() { return std::exchange(wholesaleClicked_, false); }
    // Shows the build tools' page, with the For Sale tool in use or not and how much more than it paid,
    // in percent, the business asks at the level picked.
    void showBuildTools(bool forSaleTool, std::int32_t percentOver);
    // Puts wholesale buying off, as opening and closing the page does.
    void endWholesale() { wholesale_ = false; }
    void mouseAt(int x, int y);
    // Moves the loyalty popup on. Call it every frame.
    void tick();

    // The text beside the collapse button. A click on it goes on to the next of the three.
    void showSummary(std::int32_t rank, std::int32_t value, std::int32_t profit);

    struct Info {
        std::int32_t rank = 0, highestRank = 0, value = 0;
        // The loyalty stars the customers have and those the next rank needs, none when the script
        // that counts them couldn't run.
        std::optional<std::pair<std::int16_t, std::int16_t>> stars;
        ts2::business::Review review = ts2::business::Review::None;
        bool operator==(const Info&) const = default;
    };
    void showInfo(const Info& info);
    void showCashFlow(const ts2::business::Business& business);

    // A customer's or employee's card.
    struct Card {
        std::int16_t neighbor = 0;
        bool onLot = false, tracked = false;
        std::int32_t stars = 0;  // a customer's loyalty stars, below 0 for bad ones
        bool operator==(const Card&) const = default;
    };
    // What a card's Sim is called and looks like. The picture is null while it loads.
    struct Looks {
        std::function<std::string(std::int16_t neighbor)> name;
        std::function<const ts2::tga::Pixels*(std::int16_t neighbor)> picture;
    };
    void showCustomers(std::vector<Card> cards, const Looks& looks);
    void showEmployees(std::vector<Card> cards, const Looks& looks);

    // The employee picked, the first one listed until another is.
    std::optional<std::int16_t> employee() const;
    // The person data of each skill shown: cooking, mechanical, charisma, body, logic, creativity, cleaning.
    static constexpr std::array<std::uint16_t, 7> kSkills{0x0A, 0x0C, 0x0B, 0x11, 0x12, 0x0F, 0x09};
    struct Employee {
        std::string name, title;
        std::int32_t wage = 0, wageLevel = 0;
        std::int16_t assignment = 0;  // person data 0xC6, 0 for none
        bool male = false;
        std::array<std::int16_t, kSkills.size()> skills{};
        std::vector<ts2::sim::TalentBadge> badges;
    };
    void showEmployee(const Employee& employee, const BadgeList::Picture& badgePicture);
    // Draws every card afresh next time, as another neighborhood's Sims can have the same neighbor ids.
    void forgetSims();

private:
    void setUp();
    // A page of cards at a time, laid out in the columns and rows its script gives.
    struct Grid {
        int window = -1;
        struct Tile {
            int window = -1;
            std::optional<Card> shown;
            bool picture = false;  // whether the Sim's picture is on it
        };
        std::vector<Tile> tiles;
        std::vector<Card> cards;
        std::size_t page = 0;
        ts2::tga::Pixels shape;  // the shape portraits are cut to
    };
    void attachGrid(Grid& grid, int window, std::uint32_t cardScript);
    void showGrid(Grid& grid, const Looks& looks);
    bool turned(Grid& grid, int window);
    const Card* cardAt(const Grid& grid, int window) const;

    void showPage();
    void showEmployeeParts();
    void showPopup(bool shown);
    int part(std::uint32_t id) const { return screen_->find(panel_, id); }
    std::string liveText(std::uint32_t table, std::int32_t line) const;

    ts2::ui::Screen* screen_ = nullptr;
    int panel_ = -1;
    bool shown_ = false, expanded_ = true;
    bool inWindow_ = false;  // see attachIn
    Page page_ = Page::None;
    std::size_t summary_ = 0;  // 0 rank, 1 value, 2 profit
    // The panel's texts as its script has them, with a %s for what they show.
    std::array<std::string, 3> summaryFormats_;
    std::string rankFormat_, rankNameFormat_, valueFormat_, starsFormat_, neededFormat_;
    std::string wageFormat_, assignmentFormat_, noBadgesFormat_;
    std::optional<Info> info_;
    std::optional<ts2::business::Business> cashFlow_;
    struct DayBar {
        int fill = -1, column = -1;
        ts2::tga::Pixels picture;
    };
    std::array<DayBar, ts2::business::kPanelDays> days_;
    ts2::tga::Pixels dayGradient_;
    std::int32_t profitStep_ = 1;
    Grid customers_, employees_;
    std::optional<std::int16_t> clicked_;
    bool perksClicked_ = false;
    bool buildTools_ = false;  // see enableBuildTools
    int priceLevel_ = 4;  // average
    bool wholesale_ = false, forSaleClicked_ = false, wholesaleClicked_ = false;
    std::string aboveFormat_, belowFormat_;
    std::int16_t employee_ = 0;
    std::size_t employeeTab_ = 0;  // 0 information, 1 skills, 2 badges
    std::array<MeterBar, kSkills.size()> skills_;
    BadgeList badges_;
    // The popup that explains loyalty while the mouse rests on a customer's stars.
    int popup_ = -1;
    PopupFade popupFade_;
    int hovered_ = -1;  // the stars under the mouse
    std::chrono::steady_clock::time_point hoveredSince_;
};

} // namespace app
