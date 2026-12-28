#include "create_sim_window.hpp"

#include "names.hpp"
#include "scene/catalog_bins.hpp"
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
constexpr std::uint32_t kHousehold = 0x0C327D9F, kTurnArea = 0x4D097B6D, kWizardPane = 0xACB7BA47;
// The first page. Its marker window's bottom left corner goes on the window's own page anchor.
constexpr std::uint32_t kFirstPage = 0xCB980E81, kPersonalityPage = 0xCB980E83, kCosmeticsPage = 0xCB980E85, kClothesPage = 0xCB980E84, kHairPage = 0xCB980E82, kHeadBinPage = 0xCB980E88, kPageMarker = 0xAAAA, kPageAnchor = 0x2D050914;
// The tabs that are done, counted from 0.
constexpr std::uint32_t kFirstPageTab = 0, kHeadBinTab = 1, kHairTab = 2, kCosmeticsTab = 3, kClothesTab = 4, kPersonalityTab = 5;
// The biography's window beside the first page, and the page's narrower background while it is closed.
constexpr std::uint32_t kBiographyWindow = 0x4CD0FDD9, kBiographyBox = 1, kPlainBackground = 0xAD06600A;
constexpr std::size_t kBiographyLetters = 1000;  // the script's maxtext
constexpr DescriptionBox::BarPictures kBiographyBar{0xA9600375, 0xA9600370};
constexpr std::uint32_t kRandom = 0xAC3405DF, kSimBin = 0x8D014F8D, kBiography = 0x8CB7C11F, kFirstName = 0x8C6B1EB9, kLastName = 0x4E9701ED,
                        kGenders = 0xEC6B1C03, kCollegeGenders = 0x2E9702F2, kAges = 0xAC6B1BC5, kCustomSkins = 0x2CB70004,
                        kCustomSkinsGlow = 0x2D1259E3, kThin = 0x2C720000, kFat = 0x2C720001;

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

void showVersion(ts2::ui::Screen& screen, int parent, std::uint32_t id, int index) {
    int n = 0;
    for (const int c : screen.children(parent)) {
        if (screen.id(c) == id) {
            screen.setVisible(c, n++ == index);
        }
    }
}

} // namespace

void CreateSimWindow::open(ts2::ui::Screen& screen, int width, int height, bool college, bool pets, bool pleasure,
                           const ts2::content::WantDefinitions* wants) {
    close(screen);
    root_ = screen.load(kScripts, kWindow, 0, 0);
    if (root_ < 0) {
        return;
    }
    scriptSize_ = {screen.width(root_), std::max(1, screen.height(root_))};
    screen.move(root_, 0, height - scriptSize_[1]);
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
    // The script has an empty window of the same id before the one with the controls.
    for (const int c : screen.children(root_)) {
        if (screen.id(c) == kControls && !screen.children(c).empty()) {
            controls_ = c;
        }
    }
    sides_.attach(screen, root_, controls_);
    // The pane's two pictures don't blend, so the see-through slash between Cancel and Accept
    // shows the scene.
    for (const int c : screen.children(screen.find(controls_, kWizardPane))) {
        screen.setCovers(c, true);
    }
    pet_.attach(screen, root_);
    page_ = loadPage(screen, kFirstPage);
    openFirstPage(screen);
    loadSkinBin(screen);
    personalityPage_ = loadPage(screen, kPersonalityPage);
    personality_.attach(screen, personalityPage_, pleasure, wants);
    fit(screen, width, height);
    const int tabs = screen.find(controls_, kTabs);
    for (std::uint32_t i = 0; i < kTabCount; ++i) {
        screen.setEnabled(screen.find(tabs, kFirstTab + i), true);
    }
    openTab(screen, kFirstPageTab);
    faceEvents_.clear();  // the pages were only loaded, not shown
    bar_.attach(screen, root_, college, pets);
    openNames(screen);
    showHousehold(screen);
}

bool CreateSimWindow::fit(ts2::ui::Screen& screen, int width, int height) {
    if (root_ < 0) {
        return false;
    }
    const auto [scriptWidth, scriptHeight] = scriptSize_;
    screen.move(root_, 0, height - scriptHeight);
    int shift = std::max(0, sides_.gameLeft(screen) * (height - scriptHeight) / scriptHeight);
    // A small screen can be tall and narrow, where the pages must not leave it.
    if (ts2::content::UiData::isSmall(scriptWidth, scriptHeight)) {
        shift = std::min(shift, std::max(0, width - scriptWidth));
    }
    const bool rebuilt = width != fitSize_[0] || height != fitSize_[1];
    if (rebuilt) {
        fitSize_ = {width, height};
        sides_.move(screen, 0);
        widenPages(screen, width - shift);
    }
    sides_.move(screen, shift);
    pet_.fit(screen, shift);
    return rebuilt;
}

// The pages that list things are loaded again and widened, so their grids lay out afresh. `width`
// is the screen's right edge before fit moves the pages.
void CreateSimWindow::widenPages(ts2::ui::Screen& screen, int width) {
    constexpr int kRightMargin = 16;
    const auto room = [&](int window) { return std::max(0, width - kRightMargin - screen.position(window)[0] - screen.width(window)); };
    std::array<bool, 5> shown{};
    std::array<int*, 5> pages{&cosmeticsPage_, &clothesPage_, &hairPage_, &headBinPage_, &simBinPage_};
    for (std::size_t i = 0; i < pages.size(); ++i) {
        shown[i] = *pages[i] >= 0 && screen.visible(*pages[i]);
    }
    cosmetics_.detach();
    clothes_.detach();
    hair_.detach();
    headBin_.detach();
    simBin_.detach();
    widening_.undo(screen);
    for (int* page : pages) {
        if (*page >= 0) {
            screen.remove(*page);
        }
    }
    if (const int holder = screen.find(controls_, kPages); holder >= 0) {
        const int by = room(holder);
        for (const int window : {root_, controls_}) {
            widening_.grow(screen, window, by);
        }
        widening_.widenPage(screen, holder, by, {page_, personalityPage_});
    }
    cosmeticsPage_ = loadPage(screen, kCosmeticsPage);
    clothesPage_ = loadPage(screen, kClothesPage);
    hairPage_ = loadPage(screen, kHairPage);
    headBinPage_ = loadPage(screen, kHeadBinPage);
    loadSimBin(screen);
    for (const int* page : pages) {
        if (*page >= 0) {
            widening_.widenPage(screen, *page, room(*page));
        }
    }
    cosmetics_.attach(screen, cosmeticsPage_);
    clothes_.attach(screen, clothesPage_);
    hair_.attach(screen, hairPage_);
    headBin_.attach(screen, headBinPage_);
    simBin_.attach(screen, simBinPage_, {4, 8, 0xCB980E54, 0xCA2B0260});
    strip(StripPage::Clothes).attach(screen, clothesPage_, ts2::scene::kClothingKind);
    strip(StripPage::Heads).attach(screen, headBinPage_, ts2::scene::kGameSimKind);
    strip(StripPage::Sims).attach(screen, simBinPage_, ts2::scene::kGameSimKind);
    for (std::size_t i = 0; i < pages.size(); ++i) {
        screen.setVisible(*pages[i], shown[i]);
    }
    if (shown[0]) { cosmetics_.open(screen); }
    if (shown[1]) { clothes_.open(screen); }
    if (shown[2]) { hair_.open(screen); }
    if (shown[3]) { headBin_.open(screen); }
    if (shown[4]) { simBin_.open(screen); }
}

// The Sim bin sits on the window itself, its top left on the Sim bin anchor.
void CreateSimWindow::loadSimBin(ts2::ui::Screen& screen) {
    constexpr std::uint32_t kSimBinPage = 0xCB980E86, kSimBinAnchor = 0x2D016E9F;
    const int anchor = screen.find(root_, kSimBinAnchor);
    simBinPage_ = anchor >= 0 ? screen.load(kScripts, kSimBinPage, 0, 0, root_) : -1;
    if (simBinPage_ < 0) {
        return;
    }
    if (const int marker = screen.find(simBinPage_, kPageMarker); marker >= 0) {
        const auto from = screen.position(marker), to = screen.position(anchor);
        screen.move(simBinPage_, to[0] - from[0], to[1] - from[1]);
    }
    screen.setVisible(simBinPage_, false);
}

void CreateSimWindow::loadSkinBin(ts2::ui::Screen& screen) {
    constexpr std::uint32_t kSkinBinPage = 0xCB980E92, kSkinBinAnchor = 0xEEE16E9F;
    const int anchor = screen.find(root_, kSkinBinAnchor);
    skinBinPage_ = anchor >= 0 ? screen.load(kScripts, kSkinBinPage, 0, 0, root_) : -1;
    if (skinBinPage_ < 0) {
        return;
    }
    if (const int marker = screen.find(skinBinPage_, kPageMarker); marker >= 0) {
        const auto from = screen.position(marker), to = screen.position(anchor);
        screen.move(skinBinPage_, to[0] - from[0], to[1] - from[1]);
    }
    screen.setVisible(skinBinPage_, false);
    skinBin_.attach(screen, skinBinPage_, {5, 10, 0xCB980E93, 0xCB002255, true});
}

void CreateSimWindow::closeSkinBin(ts2::ui::Screen& screen) {
    screen.setVisible(skinBinPage_, false);
    screen.setTakesMouse(controls_, true);
}

void CreateSimWindow::setCustomSkins(ts2::ui::Screen& screen, bool any) {
    screen.setEnabled(screen.find(page_, kCustomSkins), any);
}

std::optional<CreateSimWindow::StripPage> CreateSimWindow::openStripPage(const ts2::ui::Screen& screen) const {
    const int breeds = pet_.breedPage(screen);
    for (const auto& [page, window] : {std::pair{StripPage::Sims, simBinPage_}, {StripPage::Heads, headBinPage_}, {StripPage::Clothes, clothesPage_}, {StripPage::Breeds, breeds}}) {
        if (screen.visible(window)) {
            return page;
        }
    }
    return std::nullopt;
}

void CreateSimWindow::closeSimBin(ts2::ui::Screen& screen) {
    screen.setVisible(simBinPage_, false);
    screen.setTakesMouse(controls_, true);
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
    screen.setEnabled(screen.find(page_, kCustomSkins), false);
    screen.setVisible(screen.find(page_, kCustomSkinsGlow), false);
}

void CreateSimWindow::openTab(ts2::ui::Screen& screen, std::uint32_t tab) {
    leaveNames(screen);
    // The old face page hides before the new one shows.
    const bool faceShown = screen.visible(headBinPage_) || screen.visible(hairPage_) || screen.visible(cosmeticsPage_);
    const bool faceTab = tab == kHeadBinTab || tab == kHairTab || tab == kCosmeticsTab;
    const bool sameFacePage = (tab == kHeadBinTab && screen.visible(headBinPage_)) || (tab == kHairTab && screen.visible(hairPage_)) ||
                              (tab == kCosmeticsTab && screen.visible(cosmeticsPage_));
    if (faceShown && !sameFacePage) {
        faceEvents_.push_back({ts2::sim::CreateSimEvent::DoneEditFace});
    }
    if (faceTab && !sameFacePage) {
        faceEvents_.push_back({ts2::sim::CreateSimEvent::EditFace});
    }
    const int tabs = screen.find(controls_, kTabs);
    for (std::uint32_t i = 0; i < kTabCount; ++i) {
        screen.setChecked(screen.find(tabs, kFirstTab + i), i == tab);
    }
    if (tab == kPersonalityTab && !screen.visible(personalityPage_)) {
        personality_.openHalf(CreateSimPersonality::Half::Aspiration);
    }
    if (tab == kCosmeticsTab && !screen.visible(cosmeticsPage_)) {
        screen.setVisible(cosmeticsPage_, true);
        cosmetics_.open(screen);
    }
    if (tab == kHairTab && !screen.visible(hairPage_)) {
        screen.setVisible(hairPage_, true);
        hair_.open(screen);
    }
    if (tab != kHairTab && screen.visible(hairPage_) && hair_.leave(screen)) {
        outfitsLeft_ = true;
    }
    if (tab == kHeadBinTab && !screen.visible(headBinPage_)) {
        screen.setVisible(headBinPage_, true);
        strip(StripPage::Heads).showAll(screen);
        headBin_.open(screen);
    }
    if (tab != kClothesTab && screen.visible(clothesPage_)) {
        outfitsLeft_ = true;
    }
    if (tab != kCosmeticsTab && screen.visible(cosmeticsPage_)) {
        cosmetics_.leave();
        outfitsLeft_ = true;
    }
    if (tab == kClothesTab && !screen.visible(clothesPage_)) {
        screen.setVisible(clothesPage_, true);
        strip(StripPage::Clothes).showAll(screen);
        clothes_.open(screen);
    }
    screen.setVisible(page_, tab == kFirstPageTab);
    screen.setVisible(cosmeticsPage_, tab == kCosmeticsTab);
    screen.setVisible(clothesPage_, tab == kClothesTab);
    screen.setVisible(hairPage_, tab == kHairTab);
    screen.setVisible(headBinPage_, tab == kHeadBinTab);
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
    pet_.showName(screen);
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
    clothes_.tick(screen);
    cosmetics_.tick(screen);
    hair_.tick(screen);
    headBin_.tick(screen);
    simBin_.tick(screen);
    skinBin_.tick(screen);
    pet_.tick(screen);
}

void CreateSimWindow::showHousehold(ts2::ui::Screen& screen) {
    closeSimBin(screen);
    closeSkinBin(screen);
    showBiography(screen, false);
    openTab(screen, kFirstPageTab);
    screen.setVisible(controls_, false);
    pet_.hide(screen);
    setOptionsShown(screen, false);
    enableTools(screen, false);
}

void CreateSimWindow::showPet(ts2::ui::Screen& screen, const CreatePetPages::Shown& pet) {
    screen.setVisible(screen.find(root_, kHousehold), false);
    bar_.setVisible(screen, false);
    enableTools(screen, true);
    familyName_.unfocus(screen);
    pet_.show(screen, pet);
}

void CreateSimWindow::showSim(ts2::ui::Screen& screen, const Sim& sim) {
    screen.setVisible(controls_, true);
    screen.setVisible(screen.find(root_, kHousehold), false);
    bar_.setVisible(screen, false);
    for (const std::uint32_t id : {kRandom, kSimBin}) {
        screen.setVisible(screen.find(page_, id), !sim.inHousehold);
    }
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
    for (const auto [id, fat] : {std::pair{kThin, false}, std::pair{kFat, true}}) {
        const int button = screen.find(page_, id);
        screen.setChecked(button, fat == sim.fat);
        screen.setEnabled(button, sim.age != kToddler);
    }
    bool custom = true;
    for (const auto& button : kSkinButtons) {
        const bool worn = ts2::scene::catalogGuid(sim.skin) == ts2::scene::catalogGuid(button.tone);
        screen.setChecked(screen.find(page_, button.id), worn);
        custom = custom && !worn;
    }
    screen.setChecked(screen.find(page_, kCustomSkins), custom);
}

void CreateSimWindow::showMembers(ts2::ui::Screen& screen, const std::vector<CreateSimBar::Member>& members) {
    bar_.showMembers(screen, members);
    members_ = members.size();
    enableRelationships(screen);
}

void CreateSimWindow::enableRelationships(ts2::ui::Screen& screen) {
    for (const int c : screen.children(puck_)) {
        if (screen.id(c) == kRelationships) {
            screen.setEnabled(c, householdShown_ && members_ > 1);
        }
    }
}

void CreateSimWindow::showRelationships(ts2::ui::Screen& screen, bool open) {
    for (const int c : screen.children(puck_)) {
        const std::uint32_t id = screen.id(c);
        if (id == kRelationships) {
            screen.setChecked(c, open);
        } else if (id == kCreateFamily || id == kCreateStudents) {
            screen.setChecked(c, !open);
        }
    }
}

void CreateSimWindow::setOptionsShown(ts2::ui::Screen& screen, bool shown) {
    optionsShown_ = shown;
    for (const int c : screen.children(puck_)) {
        if (const std::uint32_t id = screen.id(c); id == kCreateFamily || id == kCreateStudents) {
            screen.setChecked(c, !shown);
        } else if (id == kOptions) {
            screen.setChecked(c, shown);
        }
    }
    screen.setVisible(screen.find(root_, kHousehold), !shown);
    bar_.setVisible(screen, !shown);
}

// The accept button, Create Family and Options are on in the household view, also with no Sims.
void CreateSimWindow::enableTools(ts2::ui::Screen& screen, bool enabled) {
    householdShown_ = !enabled;
    enableRelationships(screen);
    for (const std::uint32_t id : {kZoomIn, kZoomOut, kTurnLeft, kTurnRight}) {
        screen.setEnabled(screen.find(puck_, id), enabled);
    }
    for (const int c : screen.children(puck_)) {
        if (const std::uint32_t id = screen.id(c); id == kAccept || id == kCreateFamily || id == kCreateStudents || id == kOptions) {
            screen.setEnabled(c, !enabled);
        }
    }
}

void CreateSimWindow::close(ts2::ui::Screen& screen) {
    optionsShown_ = false;
    leaveNames(screen);
    firstName_ = lastName_ = familyName_ = biography_ = {};
    personality_.close();
    cosmetics_.detach();
    clothes_.detach();
    hair_.detach();
    headBin_.detach();
    simBin_.detach();
    skinBin_.detach();
    faceEvents_.clear();
    widening_ = {};
    fitSize_ = {};
    sides_ = {};
    pet_ = {};
    bar_ = {};
    puck_ = controls_ = page_ = personalityPage_ = cosmeticsPage_ = clothesPage_ = hairPage_ = headBinPage_ = simBinPage_ = skinBinPage_ = -1;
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
    if (screen.parent(window) == puck_) {
        if (id == kCancel) {
            return {Action::CancelHousehold, 0, {}};
        }
        // Create Family and Create New Students close the options menu, and stay lit when clicked again.
        if (id == kCreateFamily || id == kCreateStudents) {
            screen.setChecked(window, true);
            return {optionsShown_ ? Action::Options : Action::None, 0, {}};
        }
        if (id == kAccept) {
            return {Action::AcceptHousehold, 0, {}};
        }
        if (id == kRelationships) {
            return {Action::Relationships, 0, {}};
        }
        if (id == kOptions) {
            return {Action::Options, 0, {}};
        }
    }
    const auto bar = bar_.clicked(screen, window);
    switch (const auto member = static_cast<std::uint32_t>(bar.member); bar.kind) {
    case CreateSimBar::Click::Kind::NewSim: return {Action::NewSim, 0, {}};
    case CreateSimBar::Click::Kind::MakeChild: return {Action::MakeChild, 0, {}};
    case CreateSimBar::Click::Kind::NewDog: return {Action::NewDog, 0, {}};
    case CreateSimBar::Click::Kind::NewCat: return {Action::NewCat, 0, {}};
    case CreateSimBar::Click::Kind::Edit: return {Action::EditMember, member, {}};
    case CreateSimBar::Click::Kind::Delete: return {Action::DeleteMember, member, {}};
    case CreateSimBar::Click::Kind::None: break;
    }
    if (const auto pet = pet_.clicked(screen, window)) {
        return {pet->action != CreatePetPages::Action::None ? Action::Pet : Action::None, 0, {}, {}, *pet};
    }
    switch (id) {
    case kAcceptSim: return {Action::AcceptSim, 0, {}};
    case kCancelSim: return {Action::CancelSim, 0, {}};
    case kBiography: showBiography(screen, !screen.visible(screen.find(page_, kBiographyWindow))); return {};
    case kUndo: return {Action::Undo, 0, {}};
    case kRedo: return {Action::Redo, 0, {}};
    case kRandom: return {Action::Random, 0, {}};
    default: break;
    }
    constexpr std::uint32_t kSkinBinAccept = 0x4C6CA66D, kSkinBinCancel = 0x2C6CA64E;
    if (id == kCustomSkins && screen.find(page_, kCustomSkins) == window) {
        // The flag is set when the panel opens, not on a second click while it shows.
        const bool opening = !screen.visible(skinBinPage_);
        if (opening) {
            screen.setVisible(skinBinPage_, true);
            screen.setTakesMouse(controls_, false);
            leaveNames(screen);
            skinBin_.open(screen);
        }
        return {Action::SkinBin, opening ? 1u : 0u, {}};
    }
    if (skinBinPage_ >= 0 && screen.visible(skinBinPage_)) {
        if ((id == kSkinBinAccept || id == kSkinBinCancel) && screen.find(skinBinPage_, id) == window) {
            closeSkinBin(screen);
            return {Action::SkinBinDone, id == kSkinBinAccept ? 1u : 0u, {}};
        }
        if (const auto skin = skinBin_.clicked(screen, window)) {
            return {Action::SkinBinPick, static_cast<std::uint32_t>(*skin), {}};
        }
    }
    // A second click while the Sim bin is open only lists it again.
    constexpr std::uint32_t kSimBinAccept = 0x4C6CA66D, kSimBinCancel = 0x2C6CA64E;
    if (id == kSimBin && screen.find(page_, kSimBin) == window) {
        if (!screen.visible(simBinPage_)) {
            screen.setEnabled(screen.find(simBinPage_, kSimBinAccept), false);
            screen.setVisible(simBinPage_, true);
            screen.setTakesMouse(controls_, false);
            leaveNames(screen);
            strip(StripPage::Sims).showAll(screen);
            simBin_.open(screen);
        }
        return {Action::SimBin, 0, {}};
    }
    if (simBinPage_ >= 0 && screen.visible(simBinPage_)) {
        if ((id == kSimBinAccept || id == kSimBinCancel) && screen.find(simBinPage_, id) == window) {
            closeSimBin(screen);
            return {Action::SimBinDone, id == kSimBinAccept ? 1u : 0u, {}};
        }
        if (const auto sim = simBin_.clicked(screen, window)) {
            screen.setEnabled(screen.find(simBinPage_, kSimBinAccept), true);
            return {Action::SimBinPick, static_cast<std::uint32_t>(*sim), {}};
        }
    }
    if (id >= kFirstTab && id < kFirstTab + kTabCount) {
        openTab(screen, id - kFirstTab);
        return {};
    }
    if (const auto head = headBin_.clicked(screen, window)) {
        return {Action::Head, static_cast<std::uint32_t>(*head), {}};
    }
    if (hair_.clicked(screen, window)) {
        return {Action::Hair, 0, {}};
    }
    const auto face = cosmetics_.clicked(screen, window);
    if (const auto view = cosmetics_.takeView()) {
        faceEvents_.push_back({*view == 0 ? ts2::sim::CreateSimEvent::EditFace : ts2::sim::CreateSimEvent::ViewJewelry, *view});
    }
    switch (face) {
    case CreateSimCosmetics::Change::Face: return {Action::Face, 0, {}};
    case CreateSimCosmetics::Change::Jewelry: return {Action::Jewelry, 1, {}};
    case CreateSimCosmetics::Change::Outfit: return {Action::Jewelry, 0, {}};
    case CreateSimCosmetics::Change::None: break;
    }
    if (const auto clothes = clothes_.clicked(screen, window); clothes.kind != CreateSimClothes::Click::Kind::None) {
        return {Action::Clothes, 0, {}, clothes};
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
    if (id == kThin || id == kFat) {
        return {Action::Fitness, id == kFat ? 1u : 0u, {}};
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
