#include "business_panel.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <cstdlib>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772, kLiveText = 0x7F96C284;
constexpr std::uint32_t kPanelScript = 0xABBA8000, kEmployeeScript = 0xABBA8004, kCustomerScript = 0xABBA8005, kLoyaltyPopup = 0xABBA8006;

// The tab strip, the collapse and perks buttons, and the holder of the rank, value and profit buttons.
constexpr std::uint32_t kTabs = 0xA001, kCollapse = 0xA005, kPerks = 0xA006, kSummary = 0x308D6B6D, kFirstSummary = 0xA002;
constexpr std::uint32_t kSummaries = 3;
// A tab's button and page are these ids plus its number from 1.
constexpr std::uint32_t kTabButton = 0xAB00, kTabPage = 0xAC00;
constexpr int kBuildTab = 5;

// Business information. A rank's name is the rank names' line rank + 6.
constexpr std::uint32_t kRank = 0x20AA, kRankName = 0x60AA, kValue = 0x30AA, kStars = 0x40AA, kStarsNeeded = 0x50AA, kHighestReached = 0xA0AA;
constexpr std::uint32_t kPositiveReview = 0x70AA, kNegativeReview = 0x80AA;
constexpr std::uint32_t kRankNames = 0xD9;
constexpr std::int32_t kFirstRankName = 6;

// Cash flow: each day's bar and the button over it with its tip, the ends of the scale and the total.
constexpr std::uint32_t kDayBar = 0x1000, kDayTip = 0x3000, kBarFill = 3;
constexpr std::uint32_t kDayPicture = 0xABBA8117, kTodayPicture = 0xABBA8110, kDayGradient = 0xABBA8105;
constexpr std::uint32_t kMost = 0x908D7A77, kLeast = 0x908D7A83, kToDate = 0x10B3, kProfitConstants = 0x70AAA852;
constexpr std::uint32_t kDayTipText = 0xDB << 16 | 0x21;

// A list's cards, the buttons that turn its pages and its constants.
constexpr std::uint32_t kPrevious = 0x1004, kNext = 0x1005, kCards = 0x1006, kGridConstants = 0x3000;
constexpr int kMostColumns = 8, kMostRows = 4;  // no more cards than this from a broken script
// A card: the portrait, the frames for a Sim off and on the lot, the mark of one on it, the tracking
// star, and a customer's loyalty. Its bad stars have the ids 1 to 5, its good ones the same over 0xF000.
constexpr std::uint32_t kPortrait = 0xA3, kAwayFrame = 0xA4, kHereFrame = 0xA5, kHereMark = 0xB0, kTrackedStar = 0xFF, kLoyalty = 0xA6;
constexpr std::uint32_t kGoodStars = 0xF000, kMostStars = 5;

constexpr std::uint32_t kNoCustomers = 0x100A, kNoEmployees = 0x709C6919, kEmployeeList = 0xACAD;
// The parts of the employees page about the one picked (information, skills, badges) and their buttons.
constexpr std::array<std::uint32_t, 3> kEmployeeParts{0x309C5AD6, 0x4BDEFF00, 0xAE};
constexpr std::array<std::uint32_t, 3> kEmployeeButtons{0x506E0939, 0x506E0940, 0x506E0941};
constexpr std::uint32_t kName = 0xFF0000A1, kWage = 0xFF0000A2, kTitle = 0xFF0000A3, kAssignment = 0xFF0000A5;
constexpr std::uint32_t kWageLevels = 0xDC, kMaleAssignments = 0xDE, kFemaleAssignments = 0xE3;
constexpr std::int32_t kMiddleWageLine = 9;  // the line of wage level 0
constexpr std::uint32_t kSkillRow = 0x4BDEFF00, kSkillFill = 3, kSkillPicture = 0xAB201945;
constexpr int kSkillSteps = 10;
constexpr std::uint32_t kNoBadges = 0x1009, kBadgeScript = 0xABBA4004;

// The build tools: the For Sale tool, wholesale buying, and the price levels with each one's button,
// face and name by its number from 1. The names and the buttons sit in holders, as other windows of the
// page have the same ids.
constexpr std::uint32_t kForSaleButton = 0xCC607037, kWholesaleButton = 0xCC607038;
constexpr std::uint32_t kPriceButtons = 0xA0, kPriceFaces = 0xB0, kPriceNames = 0xC0;
constexpr std::uint32_t kAboveCost = 0x10CE2216, kBelowCost = 0x10CE2217;
constexpr int kPriceLevels = 7;

// The loyalty popup hangs from the panel's anchor by the middle of its top.
constexpr std::uint32_t kPopupAnchor = 0x709C1E6E, kPopupTop = 0xAAAA;
constexpr auto kPopupDelay = std::chrono::milliseconds(500);

// The picture a card's script puts in the portrait's place.
ts2::tga::Pixels portraitShape(ts2::ui::Screen& screen, std::uint32_t cardScript) {
    const auto script = screen.data().script(kScripts, cardScript);
    if (!script || script->empty()) {
        return {};
    }
    const auto& children = script->front().children;
    const auto portrait = std::ranges::find_if(children, [](const ts2::ui::Window& w) { return w.number("id") == kPortrait; });
    const auto image = portrait != children.end() ? portrait->list("image") : std::vector<std::int64_t>{};
    if (image.size() < 2) {
        return {};
    }
    return screen.data()
        .image(static_cast<std::uint32_t>(image[image.size() - 2]), static_cast<std::uint32_t>(image.back()))
        .value_or(ts2::tga::Pixels{});
}

} // namespace

std::string BusinessPanel::liveText(std::uint32_t table, std::int32_t line) const {
    return line > 0 && line < 0x10000 ? screen_->data().text(kLiveText, table << 16 | static_cast<std::uint32_t>(line)) : std::string();
}

void BusinessPanel::attach(ts2::ui::Screen& screen) {
    screen_ = &screen;
    panel_ = screen.load(kScripts, kPanelScript, 0, 0);
    if (panel_ < 0) {
        return;
    }
    screen.setVisible(panel_, false);
    setUp();
}

void BusinessPanel::attachIn(ts2::ui::Screen& screen, int window) {
    screen_ = &screen;
    panel_ = window;
    if (panel_ < 0) {
        return;
    }
    inWindow_ = true;
    page_ = Page::Info;
    screen.setVisible(panel_, false);
    setUp();
}

void BusinessPanel::detach() {
    if (popup_ >= 0) {
        screen_->remove(popup_);
        popup_ = -1;
    }
}

void BusinessPanel::setUp() {
    auto& screen = *screen_;
    for (std::uint32_t i = 0; i < kSummaries; ++i) {
        summaryFormats_[i] = screen.text(screen.find(part(kSummary), kFirstSummary + i));
    }
    const auto format = [&](std::uint32_t id) {
        const int window = part(id);
        return window >= 0 ? screen.text(window) : std::string();
    };
    rankFormat_ = format(kRank);
    rankNameFormat_ = format(kRankName);
    valueFormat_ = format(kValue);
    starsFormat_ = format(kStars);
    neededFormat_ = format(kStarsNeeded);
    wageFormat_ = format(kWage);
    assignmentFormat_ = format(kAssignment);
    noBadgesFormat_ = format(kNoBadges);
    aboveFormat_ = format(kAboveCost);
    belowFormat_ = format(kBelowCost);

    const int cashFlow = part(kTabPage + static_cast<std::uint32_t>(Page::CashFlow));
    for (std::uint32_t day = 0; day < days_.size(); ++day) {
        days_[day].fill = screen.find(screen.find(cashFlow, kDayBar + day), kBarFill);
        days_[day].picture = screen.data().image(kImages, day == 0 ? kTodayPicture : kDayPicture).value_or(ts2::tga::Pixels{});
    }
    dayGradient_ = screen.data().image(kImages, kDayGradient).value_or(ts2::tga::Pixels{});
    profitStep_ = ts2::ui::Screen::constantOf(screen.childTexts(part(kProfitConstants)), "kProfitRangeStep", 1);

    attachGrid(customers_, part(kTabPage + static_cast<std::uint32_t>(Page::Customers)), kCustomerScript);
    attachGrid(employees_, part(kEmployeeList), kEmployeeScript);
    for (std::size_t i = 0; i < skills_.size(); ++i) {
        skills_[i] = MeterBar(screen, screen.find(part(kSkillRow + kSkills[i]), kSkillFill), kSkillPicture, false);
    }
    badges_.attach(screen, part(kEmployeeParts[2]), kBadgeScript);
    showPage();
}

void BusinessPanel::attachGrid(Grid& grid, int window, std::uint32_t cardScript) {
    auto& s = *screen_;
    grid = Grid{};
    grid.window = window;
    grid.shape = portraitShape(s, cardScript);
    const int area = s.find(window, kCards);
    const auto constants = s.childTexts(s.find(window, kGridConstants));
    const int columns = std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedColumns", 1), 1, kMostColumns);
    const int rows = std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedRows", 1), 1, kMostRows);
    for (int i = 0; i < columns * rows && area >= 0; ++i) {
        const int card = s.load(kScripts, cardScript, 0, 0, area);
        if (card < 0) {
            break;
        }
        s.move(card, i % columns * s.width(card), i / columns * s.height(card));
        s.setVisible(card, false);
        grid.tiles.push_back({card, std::nullopt, false});
    }
}

void BusinessPanel::show(bool visible) {
    if (panel_ < 0 || visible == shown_) {
        return;
    }
    shown_ = visible;
    screen_->setVisible(panel_, visible);
    showPopup(false);
}

BusinessPanel::Page BusinessPanel::page() const { return shown_ && expanded_ ? page_ : Page::None; }

void BusinessPanel::showPage() {
    auto& s = *screen_;
    s.setVisible(part(kTabs), expanded_);
    for (int tab = 1; tab <= kBuildTab; ++tab) {
        const bool open = expanded_ && tab == static_cast<int>(page_);
        s.setVisible(part(kTabPage + static_cast<std::uint32_t>(tab)), open);
        s.setChecked(part(kTabButton + static_cast<std::uint32_t>(tab)), open);
    }
    for (std::uint32_t i = 0; i < kSummaries; ++i) {
        s.setVisible(part(kFirstSummary + i), i == summary_);
    }
    showPopup(false);
}

void BusinessPanel::toggleExpanded() {
    if (!shown_) {
        return;
    }
    expanded_ = !expanded_;
    showPage();
    screen_->setChecked(part(kCollapse), expanded_);
}

void BusinessPanel::tabKey(int tab) {
    if (!shown_ || !expanded_ || tab < 1 || tab > kBuildTab || (tab == kBuildTab && !buildTools_)) {
        return;
    }
    const auto page = static_cast<Page>(tab);
    page_ = page_ == page && !inWindow_ ? Page::None : page;
    showPage();
}

void BusinessPanel::enableBuildTools(bool enabled) {
    if (panel_ < 0) {
        return;
    }
    buildTools_ = enabled;
    screen_->setEnabled(part(kTabButton + kBuildTab), enabled);
    if (!enabled && page_ == Page::BuildTools) {
        page_ = Page::None;
        showPage();
    }
}

void BusinessPanel::showBuildTools(bool forSaleTool, std::int32_t percentOver) {
    auto& s = *screen_;
    const int page = part(kTabPage + kBuildTab);
    s.setChecked(s.find(page, kForSaleButton), forSaleTool);
    s.setChecked(s.find(page, kWholesaleButton), wholesale_);
    const int buttons = s.find(page, kPriceButtons), faces = s.find(page, kPriceFaces), names = s.find(page, kPriceNames);
    for (int level = 1; level <= kPriceLevels; ++level) {
        const auto number = static_cast<std::uint32_t>(level);
        s.setChecked(s.find(buttons, kPriceButtons + number), level == priceLevel_);
        s.setVisible(s.find(faces, kPriceFaces + number), level == priceLevel_);
        s.setVisible(s.find(names, kPriceNames + number), level == priceLevel_);
    }
    const bool above = percentOver >= 0;
    const int text = s.find(page, above ? kAboveCost : kBelowCost);
    s.setText(text, ts2::content::formatted(above ? aboveFormat_ : belowFormat_, {std::to_string(std::abs(percentOver))}));
    s.setVisible(text, true);
    s.setVisible(s.find(page, above ? kBelowCost : kAboveCost), false);
}

bool BusinessPanel::turned(Grid& grid, int window) {
    const std::uint32_t id = screen_->id(window);
    if ((id != kPrevious && id != kNext) || screen_->parent(window) != grid.window) {
        return false;
    }
    if (id == kNext) {
        ++grid.page;
    } else if (grid.page > 0) {
        --grid.page;
    }
    return true;
}

const BusinessPanel::Card* BusinessPanel::cardAt(const Grid& grid, int window) const {
    const std::uint32_t id = screen_->id(window);
    if (id != kAwayFrame && id != kHereFrame) {
        return nullptr;
    }
    const auto tile = std::ranges::find(grid.tiles, screen_->parent(window), &Grid::Tile::window);
    return tile != grid.tiles.end() && tile->shown ? &*tile->shown : nullptr;
}

std::optional<std::int16_t> BusinessPanel::cardSim(int window) const {
    if (!shown_) {
        return std::nullopt;
    }
    for (const Grid* grid : {&customers_, &employees_}) {
        if (const Card* card = cardAt(*grid, window); card != nullptr && card->onLot) {
            return card->neighbor;
        }
    }
    return std::nullopt;
}

bool BusinessPanel::clicked(int window) {
    if (!shown_) {
        return false;
    }
    auto& s = *screen_;
    int over = window;
    while (over >= 0 && over != panel_) {
        over = s.parent(over);
    }
    if (over < 0) {
        return false;
    }
    const std::uint32_t id = s.id(window);
    if (id == kCollapse) {
        toggleExpanded();
    } else if (id == kPerks) {
        perksClicked_ = true;
    } else if (id > kTabButton && id <= kTabButton + kBuildTab) {
        tabKey(static_cast<int>(id - kTabButton));
    } else if (id == kForSaleButton) {
        forSaleClicked_ = true;
    } else if (id == kWholesaleButton) {
        wholesale_ = !wholesale_;
        wholesaleClicked_ = true;
    } else if (id > kPriceButtons && id <= kPriceButtons + kPriceLevels && s.parent(window) == s.find(part(kTabPage + kBuildTab), kPriceButtons)) {
        priceLevel_ = static_cast<int>(id - kPriceButtons);
    } else if (id >= kFirstSummary && id < kFirstSummary + kSummaries) {
        summary_ = (summary_ + 1) % kSummaries;
        showPage();
    } else if (const auto button = std::ranges::find(kEmployeeButtons, id); button != kEmployeeButtons.end()) {
        employeeTab_ = static_cast<std::size_t>(button - kEmployeeButtons.begin());
    } else if (!turned(customers_, window) && !turned(employees_, window) && !badges_.clicked(window)) {
        if (const Card* card = cardAt(employees_, window)) {
            employee_ = card->neighbor;
        }
        if (const auto sim = cardSim(window)) {
            clicked_ = sim;
        }
    }
    return true;
}

void BusinessPanel::showSummary(std::int32_t rank, std::int32_t value, std::int32_t profit) {
    const std::string shown = summary_ == 0 ? ts2::content::groupedNumber(rank) : ts2::content::moneyText(summary_ == 1 ? value : profit);
    screen_->setText(part(kFirstSummary + static_cast<std::uint32_t>(summary_)), ts2::content::formatted(summaryFormats_[summary_], {shown}));
}

void BusinessPanel::showInfo(const Info& info) {
    if (info_ == info) {
        return;
    }
    info_ = info;
    auto& s = *screen_;
    const auto set = [&](std::uint32_t id, const std::string& format, const std::string& value) {
        s.setText(part(id), ts2::content::formatted(format, {value}));
    };
    set(kRank, rankFormat_, ts2::content::groupedNumber(info.rank));
    set(kRankName, rankNameFormat_, liveText(kRankNames, info.rank + kFirstRankName));
    set(kValue, valueFormat_, ts2::content::moneyText(info.value));
    if (info.stars) {
        set(kStars, starsFormat_, ts2::content::groupedNumber(info.stars->first));
        set(kStarsNeeded, neededFormat_, ts2::content::groupedNumber(info.stars->second));
    }
    s.setVisible(part(kStars), info.stars.has_value());
    s.setVisible(part(kStarsNeeded), info.stars.has_value() && info.rank != info.highestRank);
    s.setVisible(part(kHighestReached), info.rank == info.highestRank);
    s.setVisible(part(kPositiveReview), info.review == ts2::business::Review::Positive);
    s.setVisible(part(kNegativeReview), info.review == ts2::business::Review::Negative);
}

void BusinessPanel::showCashFlow(const ts2::business::Business& business) {
    using Total = ts2::business::ProfitAndLoss::Total;
    if (cashFlow_ == business) {
        return;
    }
    cashFlow_ = business;
    auto& s = *screen_;
    const std::int32_t range = ts2::business::panelProfitRange(business, profitStep_);
    const std::string tipFormat = s.data().text(kLiveText, kDayTipText);
    for (std::uint32_t day = 0; day < days_.size(); ++day) {
        // A day from before the books start shows as one without a profit or a loss.
        const ts2::business::ProfitAndLoss* books = business.dayBefore(day);
        const std::int32_t profit = books != nullptr ? books->total(Total::Profit) : 0;
        DayBar& bar = days_[day];
        const int column = ts2::content::meterRow(profit, -range, range, static_cast<int>(dayGradient_.width));
        if (column != bar.column && bar.fill >= 0 && dayGradient_.width > 0) {
            bar.column = column;
            s.setImage(bar.fill, ts2::content::paintColumns(bar.picture, dayGradient_, column));
        }
        s.setTip(part(kDayTip + day),
                 books == nullptr ? std::string()
                                  : ts2::content::formatted(tipFormat, {ts2::content::moneyText(books->total(Total::Income)),
                                                                        ts2::content::moneyText(books->total(Total::Expenses)),
                                                                        ts2::content::moneyText(profit)}));
    }
    s.setText(part(kToDate), ts2::content::moneyText(business.total(Total::Profit)));
    s.setText(part(kMost), ts2::content::moneyText(range));
    s.setText(part(kLeast), ts2::content::moneyText(-std::int64_t{range}));
}

void BusinessPanel::forgetSims() {
    for (Grid* grid : {&customers_, &employees_}) {
        for (Grid::Tile& tile : grid->tiles) {
            tile.shown.reset();
            tile.picture = false;
        }
    }
    employee_ = 0;
}

void BusinessPanel::showGrid(Grid& grid, const Looks& looks) {
    auto& s = *screen_;
    const std::size_t size = std::max<std::size_t>(grid.tiles.size(), 1);
    grid.page = std::min(grid.page, grid.cards.empty() ? 0 : (grid.cards.size() - 1) / size);
    const std::size_t first = grid.page * size;
    for (std::size_t i = 0; i < grid.tiles.size(); ++i) {
        Grid::Tile& tile = grid.tiles[i];
        s.setVisible(tile.window, first + i < grid.cards.size());
        if (first + i >= grid.cards.size()) {
            tile.shown.reset();
            continue;
        }
        const Card& card = grid.cards[first + i];
        const auto window = [&](std::uint32_t id) { return s.find(tile.window, id); };
        const bool another = !tile.shown || tile.shown->neighbor != card.neighbor;
        tile.picture = tile.picture && !another;
        if (!tile.picture) {
            const ts2::tga::Pixels* picture = looks.picture(card.neighbor);
            tile.picture = picture != nullptr;
            s.setVisible(window(kPortrait), tile.picture);
            if (tile.picture) {
                s.setImage(window(kPortrait), grid.shape.width > 0 ? ts2::ui::cutToShape(*picture, grid.shape, s.uiSize()) : *picture);
            }
        }
        if (tile.shown == card) {
            continue;
        }
        if (another) {
            const std::string name = looks.name(card.neighbor);
            s.setTip(window(kAwayFrame), name);
            s.setTip(window(kHereFrame), name);
        }
        tile.shown = card;
        s.setVisible(window(kAwayFrame), !card.onLot);
        s.setVisible(window(kHereFrame), card.onLot);
        s.setVisible(window(kHereMark), card.onLot);
        s.setVisible(window(kTrackedStar), card.tracked);
        if (window(kLoyalty) >= 0) {
            const std::int64_t stars = std::abs(std::int64_t{card.stars});
            for (std::uint32_t star = 1; star <= kMostStars; ++star) {
                s.setVisible(window(star), star <= stars && card.stars < 0);
                s.setVisible(window(kGoodStars | star), star <= stars && card.stars > 0);
            }
        }
    }
    s.setVisible(s.find(grid.window, kPrevious), grid.page > 0);
    s.setVisible(s.find(grid.window, kNext), first + size < grid.cards.size());
}

void BusinessPanel::showCustomers(std::vector<Card> cards, const Looks& looks) {
    customers_.cards = std::move(cards);
    showGrid(customers_, looks);
    screen_->setVisible(part(kNoCustomers), customers_.cards.empty());
}

void BusinessPanel::showEmployees(std::vector<Card> cards, const Looks& looks) {
    employees_.cards = std::move(cards);
    if (std::ranges::find(employees_.cards, employee_, &Card::neighbor) == employees_.cards.end()) {
        employee_ = employees_.cards.empty() ? std::int16_t{0} : employees_.cards.front().neighbor;
    }
    showGrid(employees_, looks);
    for (const Grid::Tile& tile : employees_.tiles) {
        for (const std::uint32_t frame : {kAwayFrame, kHereFrame}) {
            screen_->setChecked(screen_->find(tile.window, frame), tile.shown && tile.shown->neighbor == employee_);
        }
    }
    showEmployeeParts();
}

void BusinessPanel::showEmployeeParts() {
    const bool any = !employees_.cards.empty();
    screen_->setVisible(part(kNoEmployees), !any);
    for (std::size_t i = 0; i < kEmployeeParts.size(); ++i) {
        screen_->setVisible(part(kEmployeeButtons[i]), any);
        screen_->setChecked(part(kEmployeeButtons[i]), i == employeeTab_);
        screen_->setVisible(part(kEmployeeParts[i]), any && i == employeeTab_);
    }
}

std::optional<std::int16_t> BusinessPanel::employee() const {
    return employees_.cards.empty() ? std::nullopt : std::optional(employee_);
}

void BusinessPanel::showEmployee(const Employee& employee, const BadgeList::Picture& badgePicture) {
    auto& s = *screen_;
    s.setText(part(kName), employee.name);
    s.setText(part(kWage), ts2::content::formatted(wageFormat_, {ts2::content::moneyText(employee.wage),
                                                                 liveText(kWageLevels, employee.wageLevel + kMiddleWageLine)}));
    s.setText(part(kTitle), employee.title);
    const std::string assignment = liveText(employee.male ? kMaleAssignments : kFemaleAssignments, employee.assignment);
    s.setText(part(kAssignment), ts2::content::formatted(assignmentFormat_, {assignment}));
    for (std::size_t i = 0; i < skills_.size(); ++i) {
        skills_[i].show(employee.skills[i], kSkillSteps);
    }
    const int none = s.find(part(kEmployeeParts[2]), kNoBadges);
    s.setText(none, ts2::content::formatted(noBadgesFormat_, {employee.name}));
    s.setVisible(none, employee.badges.empty());
    badges_.show(employee.badges, badgePicture);
}

void BusinessPanel::mouseAt(int x, int y) {
    if (panel_ < 0) {
        return;
    }
    auto& s = *screen_;
    int over = -1;
    if (page() == Page::Customers) {
        for (int w = s.mouseWindow(x, y); w >= 0 && over < 0; w = s.parent(w)) {
            over = s.id(w) == kLoyalty ? w : -1;
        }
    }
    if (over != hovered_) {
        showPopup(false);
        hovered_ = over;
        hoveredSince_ = std::chrono::steady_clock::now();
    }
}

void BusinessPanel::showPopup(bool shown) {
    if (!shown) {
        hovered_ = -1;
        if (popup_ >= 0) {
            popupFade_.show(false);
        }
        return;
    }
    auto& s = *screen_;
    if (popup_ < 0) {
        // A window of its own over the whole screen, so the panel's area doesn't cut it off.
        popup_ = s.load(kScripts, kLoyaltyPopup, 0, 0);
        if (popup_ < 0) {
            return;
        }
        popupFade_.attachPopup(s, popup_);
        s.setPassive(popup_);
    }
    const int anchor = part(kPopupAnchor), top = s.find(popup_, kPopupTop);
    if (anchor < 0 || top < 0) {
        return;
    }
    const auto at = s.position(anchor);
    s.move(popup_, at[0] + s.width(anchor) / 2 - s.x(top), at[1] + s.height(anchor) - s.y(top));
    s.raise(popup_);
    popupFade_.show(true);
}

void BusinessPanel::tick() {
    if (panel_ < 0) {
        return;
    }
    if (hovered_ >= 0 && (popup_ < 0 || !popupFade_.shown()) && std::chrono::steady_clock::now() - hoveredSince_ >= kPopupDelay) {
        showPopup(true);
    }
    if (popup_ >= 0) {
        popupFade_.tick();
    }
}

} // namespace app
