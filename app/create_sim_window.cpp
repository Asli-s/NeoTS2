#include "create_sim_window.hpp"

#include "names.hpp"
#include "scene/outfit_catalog.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kWindow = 0xCB980E50, kPuck = 0x6CB7EA1A;
constexpr std::uint32_t kAccept = 0x122, kCancel = 0x105, kCreateFamily = 0xCCB70000, kCreateStudents = 0xCCB70003,
                        kRelationships = 0xCCB70001, kOptions = 0xCCB70002;
constexpr std::uint32_t kNameFrame = 0x6C6AE0BD, kNameBox = 1, kWholeName = 0x2CB7B3D6;
constexpr std::uint32_t kZoomIn = 0x2D486AC2, kZoomOut = 0x2D486ACD, kTurnLeft = 0x2CAFB772, kTurnRight = 0x4CAFB7AA;
constexpr std::uint32_t kControls = 0x8C6B1CA2, kPages = 0xCCB7BD6A, kTabs = 0x4C6B1D69, kFirstTab = 0x8C6B0000, kTabCount = 6,
                        kAcceptSim = 0xEC6B2109, kCancelSim = 0xED012A1C, kUndo = 0x8D24D87A, kRedo = 0x8D24D88D;
constexpr std::uint32_t kHousehold = 0x0C327D9F, kTurnArea = 0x4D097B6D;
// A page's marker window goes on the window's page anchor by its bottom left corner.
constexpr std::uint32_t kFirstPage = 0xCB980E81, kPersonalityPage = 0xCB980E83, kPageMarker = 0xAAAA, kPageAnchor = 0x2D050914;
constexpr std::uint32_t kFirstPageTab = 0, kPersonalityTab = 5;
constexpr std::uint32_t kBiographyWindow = 0x4CD0FDD9, kBiographyBox = 1, kPlainBackground = 0xAD06600A;
constexpr std::size_t kBiographyLetters = 1000;
constexpr DescriptionBox::BarPictures kBiographyBar{0xA9600375, 0xA9600370};
constexpr std::uint32_t kRandom = 0xAC3405DF, kSimBin = 0x8D014F8D, kBiography = 0x8CB7C11F, kFirstName = 0x8C6B1EB9, kLastName = 0x4E9701ED,
                        kGenders = 0xEC6B1C03, kCollegeGenders = 0x2E9702F2, kAges = 0xAC6B1BC5, kCustomSkins = 0x2CB70004,
                        kCustomSkinsGlow = 0x2D1259E3, kThin = 0x2C720000, kFat = 0x2C720001;

// In the household's bar the tile that adds a Sim comes first.
constexpr std::uint32_t kBar = 0x4BDEFFAB, kBarAnchor = 0x4BDEFFAC, kBarTile = 0xCB980E56, kBarTop = 1, kBarMiddle = 2, kBarBottom = 3;
constexpr std::uint32_t kSelectTile = 4, kAddTile = 5, kNewSimMenu = 0x2DE6B57C, kNewHuman = 0xCDE6B91F;

struct FlagButton {
    std::uint32_t id, flag;
};
constexpr std::array<FlagButton, 5> kAgeButtons{{{0x200, 1}, {0x201, 2}, {0x202, 4}, {0x203, 8}, {0x204, 0x10}}};
constexpr std::array<FlagButton, 4> kGenderButtons{{{0x400, 2}, {0x401, 1}, {0x402, 2}, {0x403, 1}}};  // a family's, then a college's
struct SkinButton {
    std::uint32_t id;
    const char* tone;
};
constexpr std::array<SkinButton, 4> kSkinButtons{{{0x2CB70000, "00000001-0000-0000-0000-000000000000"},
                                                  {0x2CB70001, "00000002-0000-0000-0000-000000000000"},
                                                  {0x2CB70002, "00000003-0000-0000-0000-000000000000"},
                                                  {0x2CB70003, "00000004-0000-0000-0000-000000000000"}}};
constexpr int kScriptHeight = 768;

void showVersion(ts2::ui::Screen& screen, int parent, std::uint32_t id, int index) {
    int n = 0;
    for (const int c : screen.children(parent)) {
        if (screen.id(c) == id) {
            screen.setVisible(c, n++ == index);
        }
    }
}

} // namespace

void CreateSimWindow::open(ts2::ui::Screen& screen, int height, bool college, bool pets, bool pleasure,
                           const ts2::content::WantDefinitions* wants) {
    close(screen);
    root_ = screen.load(kScripts, kWindow, 0, height - kScriptHeight);
    if (root_ < 0) {
        return;
    }
    college_ = college;
    const int puck = puck_ = screen.find(root_, kPuck);
    if (puck < 0) {
        return;
    }
    // These come twice, a family's first and then a college household's.
    for (const std::uint32_t id : {kAccept, kCancel, kRelationships}) {
        showVersion(screen, puck, id, college ? 1 : 0);
    }
    showVersion(screen, screen.find(root_, kNameFrame), kNameBox, college ? 1 : 0);
    // Create Family's second version is the one with Pets. A college has Create New Students instead.
    showVersion(screen, puck, kCreateFamily, college ? -1 : pets ? 1 : 0);
    showVersion(screen, puck, kCreateStudents, college ? 0 : -1);
    for (const int c : screen.children(puck)) {
        const std::uint32_t id = screen.id(c);
        if (id == kAccept || id == kCreateFamily || id == kCreateStudents || id == kRelationships || id == kOptions) {
            screen.setEnabled(c, false);  // not done yet
        }
    }
    // The script has an empty window of the same id before the one with the controls.
    for (const int c : screen.children(root_)) {
        if (screen.id(c) == kControls && !screen.children(c).empty()) {
            controls_ = c;
        }
    }
    page_ = loadPage(screen, kFirstPage);
    openFirstPage(screen);
    personalityPage_ = loadPage(screen, kPersonalityPage);
    personality_.attach(screen, personalityPage_, pleasure, wants);
    const int tabs = screen.find(controls_, kTabs);
    for (std::uint32_t i = 0; i < kTabCount; ++i) {
        screen.setEnabled(screen.find(tabs, kFirstTab + i), i == kFirstPageTab || i == kPersonalityTab);  // the others aren't done yet
    }
    openTab(screen, kFirstPageTab);
    openBar(screen);
    openNames(screen);
    showHousehold(screen);
}

// -1 when the page or its marker is missing.
int CreateSimWindow::loadPage(ts2::ui::Screen& screen, std::uint32_t script) {
    const int pages = screen.find(controls_, kPages), anchor = screen.find(root_, kPageAnchor);
    const int page = pages >= 0 && anchor >= 0 ? screen.load(kScripts, script, 0, 0, pages) : -1;
    if (const int marker = screen.find(page, kPageMarker); marker >= 0) {
        const auto from = screen.position(marker), to = screen.position(anchor);
        screen.move(page, to[0] - from[0], to[1] + screen.height(anchor) - from[1] - screen.height(marker));
    }
    return page;
}

void CreateSimWindow::openFirstPage(ts2::ui::Screen& screen) {
    screen.setVisible(screen.find(page_, kAges), !college_);
    screen.setVisible(screen.find(page_, kGenders), !college_);
    screen.setVisible(screen.find(page_, kCollegeGenders), college_);
    screen.setVisible(screen.find(page_, kLastName), college_);
    for (const std::uint32_t id : {kSimBin, kThin, kFat, kCustomSkins}) {
        screen.setEnabled(screen.find(page_, id), false);  // not done yet
    }
    screen.setVisible(screen.find(page_, kCustomSkinsGlow), false);
}

void CreateSimWindow::openTab(ts2::ui::Screen& screen, std::uint32_t tab) {
    leaveNames(screen);
    const int tabs = screen.find(controls_, kTabs);
    for (std::uint32_t i = 0; i < kTabCount; ++i) {
        screen.setChecked(screen.find(tabs, kFirstTab + i), i == tab);
    }
    if (tab == kPersonalityTab && !screen.visible(personalityPage_)) {
        personality_.openHalf(CreateSimPersonality::Half::Aspiration);
    }
    screen.setVisible(page_, tab == kFirstPageTab);
    screen.setVisible(personalityPage_, tab == kPersonalityTab);
}

// An empty biography takes the keyboard as it opens.
void CreateSimWindow::showBiography(ts2::ui::Screen& screen, bool shown) {
    screen.setChecked(screen.find(page_, kBiography), shown);
    screen.setVisible(screen.find(page_, kBiographyWindow), shown);
    screen.setVisible(screen.find(page_, kPlainBackground), !shown);
    biography_.unfocus(screen);
    if (shown && biography_.name().empty()) {
        biography_.focus(screen);
    }
}

void CreateSimWindow::showProblem(ts2::ui::Screen& screen, ts2::sim::MadeSimProblem problem) {
    using ts2::sim::MadeSimProblem;
    switch (problem) {
    case MadeSimProblem::None: return;
    case MadeSimProblem::Aspiration:
    case MadeSimProblem::Points:
        openTab(screen, kPersonalityTab);
        personality_.openHalf(CreateSimPersonality::Half::Aspiration);
        return;
    case MadeSimProblem::TurnOns:
        openTab(screen, kPersonalityTab);
        personality_.openHalf(CreateSimPersonality::Half::TurnOns);
        return;
    case MadeSimProblem::FirstName:
    case MadeSimProblem::FirstNameLetters:
        openTab(screen, kFirstPageTab);
        firstName_.focus(screen);
        return;
    case MadeSimProblem::LastName:
    case MadeSimProblem::LastNameLetters:
        openTab(screen, kFirstPageTab);
        lastName_.focus(screen);
        return;
    }
}

void CreateSimWindow::openNames(ts2::ui::Screen& screen) {
    for (const auto& [names, id] : {std::pair{&firstName_, kFirstName}, std::pair{&lastName_, kLastName}}) {
        const int frame = screen.find(page_, id);
        names->attach(screen, frame, screen.find(frame, kNameBox));
    }
    // The household's box comes twice, a family's and a college household's.
    const int frame = screen.find(root_, kNameFrame);
    int box = -1;
    for (const int c : frame >= 0 ? screen.children(frame) : std::vector<int>{}) {
        if (screen.id(c) == kNameBox && screen.visible(c)) {
            box = c;
        }
    }
    familyName_.attach(screen, frame, box);
    biography_.attachBiography(screen, screen.find(screen.find(page_, kBiographyWindow), kBiographyBox), kBiographyLetters, kBiographyBar);
}

void CreateSimWindow::showWholeName(ts2::ui::Screen& screen) {
    screen.setText(screen.find(controls_, kWholeName), fullName(firstName(), lastName()));
}

bool CreateSimWindow::nameEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    const bool left = e.button == ts2::platform::MouseButton::Left;
    if (e.type == Type::MouseDown && left) {
        if (screen.buttonAt(x, y)) {
            return false;
        }
        NameBox* pressed = nullptr;
        for (NameBox* box : names()) {
            if (box->under(screen, x, y)) {
                pressed = box;
            } else {
                box->unfocus(screen);
            }
        }
        if (pressed != nullptr) {
            pressed->mouseDown(screen, x, y, ts2::platform::ticksNs() / 1'000'000, e.shift);
            showWholeName(screen);
        }
        return pressed != nullptr;
    }
    for (NameBox* box : names()) {
        if (e.type == Type::MouseWheel && box->under(screen, x, y)) {
            return box->wheel(screen, x, y, static_cast<int>(std::lround(e.wheel * 120)));
        }
        if (e.type == Type::MouseMotion && box->holdsMouse()) {
            box->mouseMove(screen, x, y);
            return true;
        }
        if (e.type == Type::MouseUp && left && box->holdsMouse()) {
            box->mouseUp(screen, x, y);
            return true;
        }
        if (box->focused() && (e.type == Type::Text || e.type == Type::KeyDown)) {
            if (e.type == Type::Text) {
                box->type(screen, e.text);
            } else {
                box->key(screen, e.key, e.shift, e.ctrl);
            }
            showWholeName(screen);
            return true;
        }
    }
    return false;
}

void CreateSimWindow::leaveNames(ts2::ui::Screen& screen) {
    for (NameBox* box : names()) {
        box->unfocus(screen);
    }
}

void CreateSimWindow::tick(ts2::ui::Screen& screen) {
    for (NameBox* box : names()) {
        box->tick(screen, ts2::platform::ticksNs() / 1'000'000);
    }
    personality_.tick();
}

// Its bottom left corner stands on the script's marker, and it grows upwards.
void CreateSimWindow::openBar(ts2::ui::Screen& screen) {
    constexpr int kTileLeft = 2;
    bar_ = screen.find(root_, kBar);
    const int anchor = screen.find(root_, kBarAnchor);
    newSim_ = bar_ >= 0 ? screen.load(kScripts, kBarTile, 0, 0, bar_) : -1;
    if (newSim_ < 0 || anchor < 0) {
        screen.setVisible(bar_, false);
        bar_ = newSim_ = -1;
        return;
    }
    const int top = screen.find(bar_, kBarTop), middle = screen.find(bar_, kBarMiddle), bottom = screen.find(bar_, kBarBottom);
    const int topHeight = screen.height(top), tiles = screen.height(newSim_);
    const int height = topHeight + tiles + screen.height(bottom);
    screen.move(newSim_, kTileLeft, topHeight);
    screen.move(top, 0, 0);
    screen.move(middle, 0, topHeight);
    screen.resize(middle, screen.width(middle), tiles);
    screen.setTiled(middle, true);
    screen.move(bottom, 0, topHeight + tiles);
    screen.resize(bar_, std::max(screen.width(bar_), kTileLeft + screen.width(newSim_)), height);
    screen.move(bar_, screen.x(anchor), screen.y(anchor) - height);
    screen.raise(newSim_);
    for (const int c : screen.children(newSim_)) {
        if (screen.id(c) == kSelectTile) {
            screen.setVisible(c, false);
        }
    }
    const int menu = screen.find(newSim_, kNewSimMenu);
    screen.setVisible(menu, false);
    for (const int c : screen.children(menu)) {
        const std::uint32_t id = screen.id(c);
        if (id != 0 && id != kNewHuman) {
            screen.setEnabled(c, false);  // children and pets aren't done yet
        }
    }
}

void CreateSimWindow::toggleNewSimMenu(ts2::ui::Screen& screen) {
    const int menu = screen.find(newSim_, kNewSimMenu), tile = screen.find(newSim_, kAddTile);
    const bool open = menu >= 0 && !screen.visible(menu);
    screen.setVisible(menu, open);
    screen.setChecked(tile, open);
}

void CreateSimWindow::showHousehold(ts2::ui::Screen& screen) {
    showBiography(screen, false);
    openTab(screen, kFirstPageTab);
    screen.setVisible(bar_, true);
    screen.setVisible(controls_, false);
    screen.setVisible(screen.find(root_, kHousehold), true);
    enableTools(screen, false);
}

void CreateSimWindow::showSim(ts2::ui::Screen& screen, const Sim& sim) {
    screen.setVisible(controls_, true);
    screen.setVisible(screen.find(root_, kHousehold), false);
    if (newSim_ >= 0 && screen.visible(screen.find(newSim_, kNewSimMenu))) {
        toggleNewSimMenu(screen);
    }
    screen.setVisible(bar_, false);
    enableTools(screen, true);
    familyName_.unfocus(screen);
    firstName_.setName(screen, sim.firstName);
    lastName_.setName(screen, sim.lastName);
    biography_.setName(screen, sim.person.bio);
    constexpr std::uint32_t kToddler = 1, kChild = 2;
    personality_.show(sim.person, sim.age != kToddler && sim.age != kChild);
    showWholeName(screen);
    screen.setEnabled(screen.find(controls_, kUndo), sim.canUndo);
    screen.setEnabled(screen.find(controls_, kRedo), sim.canRedo);
    for (const auto& button : kAgeButtons) {
        screen.setChecked(screen.find(page_, button.id), button.flag == sim.age);
    }
    for (const auto& button : kGenderButtons) {
        screen.setChecked(screen.find(page_, button.id), button.flag == sim.gender);
    }
    bool custom = true;
    for (const auto& button : kSkinButtons) {
        const bool worn = ts2::scene::catalogGuid(sim.skin) == ts2::scene::catalogGuid(button.tone);
        screen.setChecked(screen.find(page_, button.id), worn);
        custom = custom && !worn;
    }
    screen.setChecked(screen.find(page_, kCustomSkins), custom);
}

void CreateSimWindow::enableTools(ts2::ui::Screen& screen, bool enabled) {
    for (const std::uint32_t id : {kZoomIn, kZoomOut, kTurnLeft, kTurnRight}) {
        screen.setEnabled(screen.find(puck_, id), enabled);
    }
}

void CreateSimWindow::close(ts2::ui::Screen& screen) {
    leaveNames(screen);
    firstName_ = lastName_ = familyName_ = biography_ = {};
    personality_.close();
    puck_ = controls_ = page_ = personalityPage_ = bar_ = newSim_ = -1;
    if (const int root = std::exchange(root_, -1); root >= 0) {
        screen.remove(root);
    }
}

CreateSimWindow::Click CreateSimWindow::clicked(ts2::ui::Screen& screen, int window) {
    int top = window;
    while (top >= 0 && screen.parent(top) >= 0) {
        top = screen.parent(top);
    }
    if (root_ < 0 || window < 0 || top != root_) {
        return {};
    }
    const std::uint32_t id = screen.id(window);
    if (id == kCancel && screen.parent(window) == puck_) {
        return {Action::CancelHousehold, 0, {}};
    }
    if (newSim_ >= 0 && id == kAddTile && screen.parent(window) == newSim_) {
        // Students are all the same kind, so a college asks nothing.
        return {college_ ? Action::NewSim : Action::NewSimMenu, 0, {}};
    }
    switch (id) {
    case kNewHuman: return {Action::NewSim, 0, {}};
    case kAcceptSim: return {Action::AcceptSim, 0, {}};
    case kCancelSim: return {Action::CancelSim, 0, {}};
    case kBiography: showBiography(screen, !screen.visible(screen.find(page_, kBiographyWindow))); return {};
    case kUndo: return {Action::Undo, 0, {}};
    case kRedo: return {Action::Redo, 0, {}};
    case kRandom: return {Action::Random, 0, {}};
    default: break;
    }
    if (id >= kFirstTab && id < kFirstTab + kTabCount) {
        openTab(screen, id - kFirstTab);
        return {};
    }
    const auto personality = personality_.clicked(window);
    switch (const auto value = static_cast<std::uint32_t>(personality.value); personality.action) {
    case CreateSimPersonality::Action::Aspiration: return {Action::Aspiration, value, {}};
    case CreateSimPersonality::Action::Zodiac: return {Action::Zodiac, value, {}};
    case CreateSimPersonality::Action::TurnOnSlot: return {Action::TurnOnSlot, value, {}};
    case CreateSimPersonality::Action::None: break;
    }
    for (const auto& button : kAgeButtons) {
        if (button.id == id) {
            return {Action::Age, button.flag, {}};
        }
    }
    for (const auto& button : kGenderButtons) {
        if (button.id == id) {
            return {Action::Gender, button.flag, {}};
        }
    }
    for (const auto& button : kSkinButtons) {
        if (button.id == id) {
            return {Action::Skin, 0, button.tone};
        }
    }
    return {};
}

int CreateSimWindow::heldWay(const ts2::ui::Screen& screen, std::uint32_t one, std::uint32_t other) const {
    if (puck_ < 0) {
        return 0;
    }
    return screen.held(screen.find(puck_, one)) ? 1 : screen.held(screen.find(puck_, other)) ? -1 : 0;
}

int CreateSimWindow::turning(const ts2::ui::Screen& screen) const {
    return heldWay(screen, kTurnLeft, kTurnRight);
}

int CreateSimWindow::zooming(const ts2::ui::Screen& screen) const {
    return heldWay(screen, kZoomIn, kZoomOut);
}

bool CreateSimWindow::turnsAt(const ts2::ui::Screen& screen, int x, int y) const {
    const int area = root_ >= 0 ? screen.find(root_, kTurnArea) : -1;
    if (area < 0 || screen.modal() >= 0) {
        return false;
    }
    const auto [left, top] = screen.position(area);
    const int under = screen.mouseWindow(x, y);
    return (under < 0 || under == area || under == root_) && x >= left && x < left + screen.width(area) && y >= top &&
           y < top + screen.height(area);
}

} // namespace app
