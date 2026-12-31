#include "build_panel.hpp"

#include <algorithm>
#include <array>
#include <charconv>

namespace app {

namespace {

// The strip: the categories' background, its stretching middle and end cap. A category with no
// buttons of its own (Garage, Architecture) shows the no subsort background instead, which runs on
// into its catalog. Each has a twin shown while buying at wholesale. The collections' backgrounds
// aren't shown yet.
constexpr std::uint32_t kArt[] = {0xB1, 0xF1}, kNoSubsortArt[] = {0xB2, 0xF2}, kMiddle[] = {0xB4, 0xF4}, kEndCap[] = {0xB5, 0xF5};
constexpr std::uint32_t kOtherArt[] = {0x000000B3, 0x000000F3};
// The sort container, its category buttons and each category's own buttons (button N010 of each
// goes back). The categories: wall tool, foundations, doors and windows, flooring, wall coverings,
// stairs, terrain, garden center, roofs, miscellaneous, garage and architecture.
constexpr std::uint32_t kSorts = 0x000000A8, kCategories = 0x0000A000;
constexpr std::array<std::uint32_t, 12> kCategoryButtons{0xA100, 0xA200, 0xA300, 0xA400, 0xA500, 0xA600,
                                                         0xA700, 0xA800, 0xA900, 0xAA00, 0xAB00, 0xAC00};
constexpr std::array<std::uint32_t, 12> kCategoryPanels{0xB100, 0xB200, 0xB300, 0xB400, 0xB500, 0xB600,
                                                        0xB700, 0xB800, 0xB900, 0xBA00, 0xBB00, 0xBC00};
constexpr std::uint32_t kBackButton = 0x10;
// The Build Tools button lies over the left of each back button, and goes back to the categories too.
constexpr std::uint32_t kBuildToolsButton = 0x000000A6;
constexpr std::uint32_t kHalfWalls = 0x0000B130;
constexpr std::uint32_t kFences = 0x0000BA50;
constexpr std::uint32_t kAwnings = 0x0000BAA0;
constexpr std::uint32_t kColumns = 0x0000BA20;
constexpr std::uint32_t kGreenhouse = 0x0000B860;
constexpr std::uint32_t kRoofTypes = 0x0000B920;
// Terrain's Flatten Lot button. The roof angle's panel has the same id.
constexpr std::uint32_t kFlattenLot = 0x000000AD;
// Terrain's brush size buttons and the strip that holds them.
constexpr std::uint32_t kBrushSizePanel = 0x0000B750;
constexpr std::array<std::uint32_t, 3> kBrushSizes{0xB751, 0xB752, 0xB753};
constexpr std::uint32_t kCatalog = 0xAD502BBF;
// The Auto Roof and roof angle panels, shown only with their tools.
constexpr std::uint32_t kAutoRoofOptions = 0x000000AC, kRoofAngleOptions = 0x000000AD;
// The Auto Roof panel's buttons and the scene::AutoRoof each builds, 0 for Remove Roofs, and its
// Preserve Existing Roofs switch.
constexpr std::pair<std::uint32_t, std::uint32_t> kAutoRoofButtons[] = {{0xC100, 1}, {0xC200, 2}, {0xC500, 3}, {0xC600, 4}, {0xC700, 5}, {0xC300, 0}};
constexpr std::uint32_t kKeepRoofs = 0x0000C400;
// The roof angle panel's slider and number, and the slider's pictures.
constexpr std::uint32_t kAngleSlider = 0x00001008, kAngleNumber = 0x00002002;
constexpr std::uint32_t kSliderImages = 0x499DB772, kSliderTrack = 0xE9261550, kSliderThumb = 0xE9261555;

// A catalog button and the build type and subsort bits it lists (subsort 0: any). A button can list
// several, one after another. Covering buttons list the walls or floors of a subsort by name
// (none: all of them).
struct Filter {
    std::uint16_t type, subsort;
};
enum class Kind {
    Objects, Walls, Floors, Tools, HalfWalls, Fences, Greenhouse, Pools, Fireplaces, Staircases, Platforms, Awnings, Roofs, Dormers, RoofPatterns, AutoRoof, RoofAngle, Elevation, Water, GroundPaints
};
struct CatalogButton {
    std::uint32_t button;  // 0: the category itself, which has no buttons but lists on opening
    std::size_t category;
    std::array<Filter, 5> filters;
    int count;
    Kind kind = Kind::Objects;
    const char* subsort = nullptr;
};
constexpr CatalogButton kCatalogButtons[] = {
    // Walls & Rooms lists the wall tool's own catalog entries (see setTools), 1/2 Walls the half walls.
    {BuildPanel::kWallsAndRoomsButton, 0, {}, 0, Kind::Tools},
    {kHalfWalls, 0, {}, 0, Kind::HalfWalls},
    // Foundations & Decks has no buttons of its own and lists the platform tool's kinds (see setPlatforms).
    {0, 1, {}, 0, Kind::Platforms},
    // Flooring: stone, brick, wood, carpet, tile, linoleum, poured, other and all.
    {0xB420, 3, {}, 0, Kind::Floors, "stone"},
    {0xB430, 3, {}, 0, Kind::Floors, "brick"},
    {0xB440, 3, {}, 0, Kind::Floors, "wood"},
    {0xB450, 3, {}, 0, Kind::Floors, "carpet"},
    {0xB460, 3, {}, 0, Kind::Floors, "tile"},
    {0xB470, 3, {}, 0, Kind::Floors, "lino"},
    {0xB480, 3, {}, 0, Kind::Floors, "poured"},
    {0xB490, 3, {}, 0, Kind::Floors, "other"},
    {0xB4A0, 3, {}, 0, Kind::Floors, nullptr},
    // Wall coverings: brick, masonry, siding, poured, paint, wallpaper, tile, paneling, other and all.
    {0xB520, 4, {}, 0, Kind::Walls, "brick"},
    {0xB530, 4, {}, 0, Kind::Walls, "masonry"},
    {0xB540, 4, {}, 0, Kind::Walls, "siding"},
    {0xB550, 4, {}, 0, Kind::Walls, "poured"},
    {0xB560, 4, {}, 0, Kind::Walls, "paint"},
    {0xB570, 4, {}, 0, Kind::Walls, "wallpaper"},
    {0xB580, 4, {}, 0, Kind::Walls, "tile"},
    {0xB590, 4, {}, 0, Kind::Walls, "paneling"},
    {0xB5A1, 4, {}, 0, Kind::Walls, "other"},
    {0xB5A0, 4, {}, 0, Kind::Walls, nullptr},
    // Doors and windows: doors, two-story windows, one-story windows, arches, multi-story doors and
    // arches, and all of them in that order.
    {0xB320, 2, {{{8, 0x01}}}, 1},
    {0xB330, 2, {{{8, 0x02}}}, 1},
    {0xB340, 2, {{{8, 0x04}}}, 1},
    {0xB350, 2, {{{8, 0x10}}}, 1},
    {0xB370, 2, {{{8, 0x100}}}, 1},
    {0xB360, 2, {{{8, 0x01}, {8, 0x02}, {8, 0x04}, {8, 0x10}, {8, 0x100}}}, 5},
    // Stairs: the stair objects and the catalog scripts' staircases (see setStaircases).
    {0xB630, 5, {{{1, 0x20}}}, 1},
    {0xB640, 5, {}, 0, Kind::Staircases},
    // Terrain: Elevation, Grass (the terrain paints) and Water.
    {0xB720, 6, {}, 0, Kind::Elevation},
    {0xB730, 6, {}, 0, Kind::GroundPaints},
    {0xB740, 6, {}, 0, Kind::Water},
    // Garden center: trees, shrubs, flowers, greenhouse items (orchard trees, the sunlamp and such, then
    // the walls and roofs of setGreenhouse) and all.
    {0xB820, 7, {{{4, 0x01}}}, 1},
    {0xB830, 7, {{{4, 0x02}}}, 1},
    {0xB840, 7, {{{4, 0x04}}}, 1},
    {kGreenhouse, 7, {{{4, 0x10}}}, 1, Kind::Greenhouse},
    {0xB850, 7, {{{4, 0}}}, 1},
    // Roofs. Auto Roof and the roof angle have a panel and no catalog.
    {kRoofTypes, 8, {}, 0, Kind::Roofs},
    {0xB930, 8, {}, 0, Kind::RoofPatterns},
    {0xB940, 8, {}, 0, Kind::Dormers},
    {0xB950, 8, {}, 0, Kind::AutoRoof},
    {0xB960, 8, {}, 0, Kind::RoofAngle},
    // Miscellaneous. Pools list the kinds of pool to dig before the objects.
    {0xBA20, 9, {{{1, 0x08}}}, 1},
    {0xBA30, 9, {}, 0, Kind::Fireplaces},
    {0xBA40, 9, {{{1, 0x40}}}, 1, Kind::Pools},
    {kFences, 9, {}, 0, Kind::Fences},
    {0xBA60, 9, {{{8, 0x08}}}, 1},
    {0xBA70, 9, {{{1, 0x100}}}, 1},
    {0xBA80, 9, {{{1, 0x200}}}, 1},
    {0xBA90, 9, {{{1, 0x800}}}, 1},
    {kAwnings, 9, {}, 0, Kind::Awnings},
    // Garage and architecture list as they open.
    {0, 10, {{{1, 0x400}}}, 1},
    {0, 11, {{{1, 0x1000}}}, 1},
};

const CatalogButton* findButton(std::size_t category, std::uint32_t button) {
    for (const auto& b : kCatalogButtons) {
        if (b.category == category && b.button == button) {
            return &b;
        }
    }
    return nullptr;
}

} // namespace

void BuildPanel::attach(ts2::ui::Screen& screen, int root) {
    screen_ = &screen;
    root_ = root;
    if (root < 0) {
        return;
    }
    auto& s = screen;
    sorts_ = s.find(root, kSorts);
    categories_ = s.find(sorts_, kCategories);
    for (const std::uint32_t id : kCategoryPanels) {
        subPanels_.push_back(s.find(sorts_, id));
    }
    // The Build Tools button and the back buttons it lies over look like one icon and act as one.
    constexpr int kBackGroup = 1;
    s.setButtonGroup(s.find(root, kBuildToolsButton), kBackGroup);
    for (std::size_t i = 0; i < kCategoryPanels.size(); ++i) {
        s.setButtonGroup(s.find(subPanels_[i], kCategoryPanels[i] | kBackButton), kBackGroup);
    }
    chosen_.assign(kCategoryPanels.size(), 0);
    // Until a button is picked, a category lists its first catalog button.
    for (const auto& b : kCatalogButtons) {
        if (b.button != 0 && chosen_[b.category] == 0) {
            chosen_[b.category] = b.button;
        }
    }
    for (const std::uint32_t id : kMiddle) {
        s.setTiled(s.find(root, id), true);
    }
    for (const std::uint32_t id : kOtherArt) {
        s.setVisible(s.find(root, id), false);
    }
    autoRoofPanel_ = s.find(root, kAutoRoofOptions);
    s.setVisible(autoRoofPanel_, false);
    grid_.attach(screen, s.find(root, kCatalog));
    attachRoofAngle();
}

bool BuildPanel::autoRoofClicked(int window) {
    auto& s = *screen_;
    if (autoRoofPanel_ < 0 || s.parent(window) != autoRoofPanel_) {
        return false;
    }
    const std::uint32_t id = s.id(window);
    if (id == kKeepRoofs) {
        s.setChecked(window, !s.checked(window));
        return true;
    }
    for (const auto& [button, kind] : kAutoRoofButtons) {
        if (id == button) {
            autoRoofPicked_ = {kind, s.checked(s.find(autoRoofPanel_, kKeepRoofs))};
        }
    }
    return true;
}

void BuildPanel::attachRoofAngle() {
    auto& s = *screen_;
    // Terrain's Flatten Lot button has the same id, so only the root's own windows count.
    const auto& parts = s.children(root_);
    const auto found = std::ranges::find(parts, kRoofAngleOptions, [&](int w) { return s.id(w); });
    anglePanel_ = found != parts.end() ? *found : -1;
    if (anglePanel_ < 0) {
        return;
    }
    s.setVisible(anglePanel_, false);
    if (angleBar_.attach(s, s.find(anglePanel_, kAngleSlider), kSliderImages, kSliderTrack, kSliderThumb, true)) {
        constexpr int kFirstAngle = 45;
        angleBar_.set(s, kMostRoofAngle - kLeastRoofAngle + 1, 1, kFirstAngle - kLeastRoofAngle);
    }
    angleShown_ = 0;
    constexpr std::size_t kDigits = 2;
    angleBox_.attach(s, s.find(anglePanel_, kAngleNumber), kDigits, true);
    showRoofAngle();
}

DescriptionBox* BuildPanel::angleBox() {
    return screen_ != nullptr && root_ >= 0 && screen_->visible(root_) && listing_ == Listing::RoofAngle && anglePanel_ >= 0 ? &angleBox_ : nullptr;
}

void BuildPanel::angleTyped(bool enter) {
    std::string digits = angleBox_.text();
    std::erase_if(digits, [](char c) { return c < '0' || c > '9'; });
    if (digits != angleBox_.text()) {
        angleBox_.replaceText(*screen_, digits);
    }
    if (enter && !digits.empty()) {
        int angle = 0;
        std::from_chars(digits.data(), digits.data() + digits.size(), angle);
        angleBar_.set(*screen_, kMostRoofAngle - kLeastRoofAngle + 1, 1, std::clamp(angle, kLeastRoofAngle, kMostRoofAngle) - kLeastRoofAngle);
        angleShown_ = 0;
        showRoofAngle();
    }
}

void BuildPanel::showRoofAngle() {
    if (angleShown_ != roofAngle()) {
        angleShown_ = roofAngle();
        angleBox_.replaceText(*screen_, std::to_string(angleShown_));
    }
}

void BuildPanel::mouseAt(int x, int y) {
    grid_.mouseAt(x, y);
    if (screen_ != nullptr && anglePanel_ >= 0) {
        angleBar_.mouseMove(*screen_, x, y);
        showRoofAngle();
    }
}

void BuildPanel::mouseButton(int x, int y, bool down) {
    grid_.mouseButton(x, y, down);
    if (screen_ == nullptr || anglePanel_ < 0) {
        return;
    }
    if (down) {
        angleBar_.mouseDown(*screen_, x, y, ts2::platform::ticksNs() / 1'000'000);
    } else {
        angleBar_.mouseUp(*screen_, x, y);
    }
    showRoofAngle();
}

void BuildPanel::tick() {
    grid_.tick();
    if (angleBox_.focused() && angleBox() == nullptr) {
        angleBox_.unfocus(*screen_);
    }
    if (screen_ != nullptr && anglePanel_ >= 0 && angleBar_.tick(*screen_, ts2::platform::ticksNs() / 1'000'000)) {
        showRoofAngle();
    }
}

void BuildPanel::setWholesale(bool wholesale) {
    wholesale_ = wholesale;
    grid_.setWholesale(wholesale);
}

void BuildPanel::setLimits(bool dorm, bool apartment, bool building) {
    const std::array<bool, 3> limits{dorm, apartment, building};
    if (limits == limits_) {
        return;
    }
    limits_ = limits;
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

bool BuildPanel::categoryAllowed(std::size_t category) const {
    const auto [dorm, apartment, building] = limits_;
    switch (kCategoryButtons[category]) {
    case 0xA100:
    case 0xA200:
    case 0xA300:
    case 0xA600:
    case 0xA900:
    case 0xAB00:
    case 0xAC00: return !dorm && !apartment && !building;
    case 0xA700: return !apartment;
    case 0xAA00: return !dorm;
    default: return true;
    }
}

// Miscellaneous' buttons: fences, gates and elevators go in apartment buildings and apartments,
// fireplaces, pools, connecting arches and awnings only in apartments.
bool BuildPanel::buttonAllowed(std::uint32_t button) const {
    const auto [dorm, apartment, building] = limits_;
    switch (button) {
    case kFences:
    case 0xBA60:
    case 0xBA90: return !apartment && !building;
    case kFireplacesButton:
    case 0xBA40:
    case 0xBA80:
    case 0xBAA0: return !apartment;
    default: return true;
    }
}

void BuildPanel::setCatalog(std::vector<Entry> entries) {
    entries_ = std::move(entries);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::setCoverings(std::vector<CoveringEntry> coverings) {
    coverings_ = std::move(coverings);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::removeItems(const std::set<std::uint32_t>& guids) {
    std::erase_if(entries_, [&](const Entry& e) { return guids.contains(e.guid); });
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::open() {
    if (screen_ != nullptr && root_ >= 0) {
        category_ = -1;
        catalogClosed_ = false;
        grid_.closeDescription();
        layout();
    }
}

void BuildPanel::showCovering(std::uint32_t guid, bool wall) {
    if (screen_ == nullptr || root_ < 0) {
        return;
    }
    const auto covering = std::find_if(coverings_.begin(), coverings_.end(), [&](const auto& c) { return c.guid == guid && c.wall == wall; });
    const int category = wall ? kWallCoveringCategory : kFloorCategory;
    const Kind kind = wall ? Kind::Walls : Kind::Floors;
    // The covering's own sub-category, else All.
    std::uint32_t button = 0, all = 0;
    for (const auto& b : kCatalogButtons) {
        if (b.category != static_cast<std::size_t>(category) || b.kind != kind) {
            continue;
        }
        if (b.subsort == nullptr) {
            all = b.button;
        } else if (button == 0 && covering != coverings_.end() && covering->subsort == b.subsort) {
            button = b.button;
        }
    }
    category_ = category;
    chosen_[static_cast<std::size_t>(category)] = button != 0 ? button : all;
    grid_.closeDescription();
    layout();
    grid_.showItem(guid);
}

void BuildPanel::showFence(std::uint32_t guid) {
    if (screen_ == nullptr || root_ < 0) {
        return;
    }
    const bool glass = std::ranges::find(greenhouse_, guid) != greenhouse_.end();
    category_ = glass ? kGardenCategory : kMiscCategory;
    chosen_[static_cast<std::size_t>(category_)] = glass ? kGreenhouse : kFences;
    grid_.closeDescription();
    layout();
    grid_.showItem(guid);
    wallPicked_ = true;
}

void BuildPanel::showAwning(std::uint32_t id) {
    if (screen_ == nullptr || root_ < 0) {
        return;
    }
    category_ = kMiscCategory;
    chosen_[kMiscCategory] = kAwnings;
    grid_.closeDescription();
    layout();
    grid_.showItem(id);
}

bool BuildPanel::showItem(std::uint32_t guid) {
    if (screen_ == nullptr || root_ < 0) {
        return false;
    }
    if (std::find(fireplaces_.begin(), fireplaces_.end(), guid) != fireplaces_.end()) {
        category_ = kMiscCategory;
        chosen_[kMiscCategory] = kFireplacesButton;
        grid_.closeDescription();
        layout();
        grid_.showItem(guid);
        return true;
    }
    if (std::find(staircases_.begin(), staircases_.end(), guid) != staircases_.end()) {
        category_ = kStairsCategory;
        chosen_[kStairsCategory] = kStaircasesButton;
        grid_.closeDescription();
        layout();
        grid_.showItem(guid);
        return true;
    }
    const auto entry = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.guid == guid; });
    if (entry == entries_.end()) {
        return false;
    }
    for (const auto& b : kCatalogButtons) {
        for (int f = 0; f < b.count; ++f) {
            const Filter filter = b.filters[static_cast<std::size_t>(f)];
            if ((entry->types & filter.type) != 0 && (filter.subsort == 0 || (entry->subsort & filter.subsort) != 0)) {
                category_ = static_cast<int>(b.category);
                chosen_[b.category] = b.button;
                grid_.closeDescription();
                layout();
                grid_.showItem(guid);
                return true;
            }
        }
    }
    return false;
}

bool BuildPanel::clicked(int window) {
    if (screen_ == nullptr || root_ < 0) {
        return false;
    }
    // The grid's description popup is a window of its own, outside the panel.
    if (grid_.clicked(window)) {
        return true;
    }
    auto& s = *screen_;
    bool inside = false;
    for (int w = window; w >= 0 && !inside; w = s.parent(w)) {
        inside = w == root_;
    }
    if (!inside) {
        return false;
    }
    grid_.closeDescription();
    const std::uint32_t id = s.id(window);
    const int parent = s.parent(window);
    if (autoRoofClicked(window)) {
        return true;
    }
    if (id == kBuildToolsButton && parent == root_) {
        category_ = -1;
        layout();
        return true;
    }
    for (std::size_t i = 0; i < kCategoryButtons.size(); ++i) {
        if (id == kCategoryButtons[i] && parent == categories_) {
            category_ = static_cast<int>(i);
            catalogClosed_ = false;
            // The wall tool's category starts the wall tool at once, as Miscellaneous does on Fences.
            wallPicked_ = category_ == kWallCategory || fencesOpen();
            layout();
            pickOpening();
            roofOptionOpened_ = listing_ == Listing::RoofPatterns || listing_ == Listing::AutoRoof || listing_ == Listing::RoofAngle;
            return true;
        }
    }
    // Terrain's brush sizes, small to large.
    if (id >= kBrushSizes[0] && id <= kBrushSizes[2] && s.id(parent) == kBrushSizePanel) {
        brushSizePicked_ = static_cast<int>(id - kBrushSizes[0]);
        setBrushSize(*brushSizePicked_);
        return true;
    }
    if (category_ >= 0 && parent == subPanels_[static_cast<std::size_t>(category_)]) {
        const auto category = static_cast<std::size_t>(category_);
        if (category_ == kTerrainCategory && id == kFlattenLot) {
            flattenPicked_ = true;
            catalogClosed_ = true;
            layout();
            return true;
        }
        if (category_ == kStairsCategory && id == kRailingsButton) {
            railingsPicked_ = true;
            return true;
        }
        const bool back = (id & 0xFF) == kBackButton;
        const bool picked = !back && findButton(category, id) != nullptr;
        if (back) {
            category_ = -1;
        } else if (picked) {
            chosen_[category] = id;
            catalogClosed_ = false;
            wallPicked_ = id == kWallsAndRoomsButton || id == kHalfWalls || id == kFences;
        }
        layout();
        if (picked) {
            pickOpening();
            roofOptionOpened_ = listing_ == Listing::RoofPatterns || listing_ == Listing::AutoRoof || listing_ == Listing::RoofAngle;
        }
    }
    return true;
}

void BuildPanel::pickOpening() {
    // The roof types open on their fifth, every other catalog on its first item.
    constexpr std::size_t kBeforeFirstRoof = 4;
    const bool roofs = category_ >= 0 && chosen_[static_cast<std::size_t>(category_)] == kRoofTypes;
    grid_.pickFirst(roofs ? kBeforeFirstRoof : 0);
}

void BuildPanel::setBrushSize(int size) {
    if (screen_ == nullptr || root_ < 0) {
        return;
    }
    auto& s = *screen_;
    const int panel = s.find(root_, kBrushSizePanel);
    for (std::size_t i = 0; i < kBrushSizes.size(); ++i) {
        s.setChecked(s.find(panel, kBrushSizes[i]), static_cast<int>(i) == size);
    }
}

void BuildPanel::setHalfWalls(std::vector<std::uint32_t> guids) {
    halfWalls_ = std::move(guids);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::setFences(std::vector<std::uint32_t> guids) {
    fences_ = std::move(guids);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::setGreenhouse(std::vector<std::uint32_t> items) {
    greenhouse_ = std::move(items);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::setPools(std::vector<std::uint32_t> items) {
    pools_ = std::move(items);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

bool BuildPanel::fencesOpen() const {
    if (category_ != kMiscCategory) {
        return false;
    }
    const auto* listing = findButton(kMiscCategory, chosen_[kMiscCategory]);
    return listing != nullptr && listing->kind == Kind::Fences;
}

void BuildPanel::setFireplaces(std::vector<std::uint32_t> mantles) {
    fireplaces_ = std::move(mantles);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

bool BuildPanel::staircaseListOpen() const {
    if (category_ != kStairsCategory) {
        return false;
    }
    const auto* listing = findButton(kStairsCategory, chosen_[kStairsCategory]);
    return listing != nullptr && listing->kind == Kind::Staircases;
}

void BuildPanel::setStaircases(std::vector<std::uint32_t> topSteps) {
    staircases_ = std::move(topSteps);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::setPlatforms(std::vector<std::uint32_t> platforms) {
    platforms_ = std::move(platforms);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::setAwnings(std::vector<std::uint32_t> awnings) {
    awnings_ = std::move(awnings);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::setRoofs(std::vector<std::uint32_t> roofs, std::vector<std::uint32_t> dormers) {
    roofs_ = std::move(roofs);
    dormers_ = std::move(dormers);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::setRoofPatterns(std::vector<std::uint32_t> guids) {
    roofPatterns_ = std::move(guids);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::setElevation(std::vector<std::uint32_t> tools) {
    elevation_ = std::move(tools);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::setWater(std::vector<std::uint32_t> tools) {
    water_ = std::move(tools);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::setGroundPaints(std::vector<std::uint32_t> paints) {
    groundPaints_ = std::move(paints);
    if (screen_ != nullptr && root_ >= 0) {
        layout();
    }
}

void BuildPanel::setTools(std::vector<std::uint32_t> tools) {
    tools_ = std::move(tools);
    if (screen_ != nullptr && root_ >= 0 && listing_ == Listing::Tools) {
        layout();
    }
}

void BuildPanel::setWallTool(bool on) {
    if (screen_ != nullptr && (category_ == kWallCategory || fencesOpen())) {
        const auto category = static_cast<std::size_t>(category_);
        screen_->setChecked(screen_->find(subPanels_[category], chosen_[category]), on);
    }
}

void BuildPanel::setRailingTool(bool on) {
    if (screen_ != nullptr && category_ == kStairsCategory) {
        const int panel = subPanels_[kStairsCategory];
        screen_->setChecked(screen_->find(panel, kRailingsButton), on);
        screen_->setChecked(screen_->find(panel, chosen_[kStairsCategory]), !on);
    }
}

// Laid out as the Buy panel's strip: the sort container takes the shown buttons' width, the middle
// stretches from the art to its right edge, and the catalog starts there or the end cap closes it.
void BuildPanel::layout() {
    auto& s = *screen_;
    if (category_ >= 0 && !categoryAllowed(static_cast<std::size_t>(category_))) {
        category_ = -1;
    }
    if (category_ == kMiscCategory && !buttonAllowed(chosen_[kMiscCategory])) {
        chosen_[kMiscCategory] = kColumns;
    }
    for (std::size_t i = 0; i < kCategoryButtons.size(); ++i) {
        s.setEnabled(s.find(categories_, kCategoryButtons[i]), categoryAllowed(i));
    }
    s.setVisible(categories_, category_ < 0);
    s.setChecked(s.find(root_, kBuildToolsButton), category_ < 0);
    for (std::size_t i = 0; i < subPanels_.size(); ++i) {
        s.setVisible(subPanels_[i], static_cast<int>(i) == category_);
    }
    const int shown = category_ < 0 ? categories_ : subPanels_[static_cast<std::size_t>(category_)];
    if (shown >= 0 && sorts_ >= 0) {
        s.resize(sorts_, s.x(shown) + s.width(shown), s.height(sorts_));
    }
    // The catalog of the chosen button, the category's own for those without buttons.
    const CatalogButton* listing = nullptr;
    if (category_ >= 0) {
        const auto category = static_cast<std::size_t>(category_);
        const bool closed = catalogClosed_ && category_ == kTerrainCategory;
        listing = closed ? nullptr : findButton(category, chosen_[category]);
        if (listing == nullptr) {
            listing = findButton(category, 0);
        }
        s.setVisible(s.find(root_, kBrushSizePanel), !closed);
        const int panel = subPanels_[category];
        if (category_ == kWallCategory) {
            s.setEnabled(s.find(panel, kHalfWalls), !halfWalls_.empty());
        }
        if (category_ == kMiscCategory) {
            for (const std::uint32_t button : {kFireplacesButton, 0xBA40u, 0xBA60u, 0xBA80u, 0xBA90u, 0xBAA0u}) {
                s.setEnabled(s.find(panel, button), buttonAllowed(button));
            }
            s.setEnabled(s.find(panel, kFences), !fences_.empty() && buttonAllowed(kFences));
        }
        for (const auto& b : kCatalogButtons) {
            if (b.category == category && b.button != 0) {
                s.setChecked(s.find(panel, b.button), listing == &b);
            }
        }
    }
    std::vector<std::uint32_t> listed;
    const bool objects = listing == nullptr || listing->kind == Kind::Objects || listing->kind == Kind::Fireplaces ||
                         listing->kind == Kind::Staircases;
    listing_ = objects                                              ? Listing::Objects
               : listing->kind == Kind::Walls                       ? Listing::Walls
               : listing->kind == Kind::Tools                       ? Listing::Tools
               : listing->kind == Kind::HalfWalls                   ? Listing::HalfWalls
               : listing->kind == Kind::Fences                      ? Listing::Fences
               : listing->kind == Kind::Greenhouse                  ? Listing::Greenhouse
               : listing->kind == Kind::Pools                       ? Listing::Pools
               : listing->kind == Kind::Platforms                   ? Listing::Platforms
               : listing->kind == Kind::Awnings                     ? Listing::Awnings
               : listing->kind == Kind::Roofs                       ? Listing::Roofs
               : listing->kind == Kind::Dormers                     ? Listing::Roofs
               : listing->kind == Kind::RoofPatterns                ? Listing::RoofPatterns
               : listing->kind == Kind::AutoRoof                    ? Listing::AutoRoof
               : listing->kind == Kind::RoofAngle                   ? Listing::RoofAngle
               : listing->kind == Kind::Elevation                   ? Listing::Elevation
               : listing->kind == Kind::Water                       ? Listing::Water
               : listing->kind == Kind::GroundPaints                ? Listing::GroundPaints
                                                                    : Listing::Floors;
    if (listing != nullptr && listing->kind == Kind::Tools) {
        listed = tools_;
    } else if (listing != nullptr && listing->kind == Kind::HalfWalls) {
        listed = halfWalls_;
    } else if (listing != nullptr && listing->kind == Kind::Fences) {
        listed = fences_;
    } else if (listing != nullptr && listing->kind == Kind::Pools) {
        listed = pools_;
    } else if (listing != nullptr && listing->kind == Kind::Platforms) {
        listed = platforms_;
    } else if (listing != nullptr && listing->kind == Kind::Awnings) {
        listed = awnings_;
    } else if (listing != nullptr && listing->kind == Kind::Roofs) {
        listed = roofs_;
    } else if (listing != nullptr && listing->kind == Kind::Dormers) {
        listed = dormers_;
    } else if (listing != nullptr && listing->kind == Kind::RoofPatterns) {
        listed = roofPatterns_;
    } else if (listing != nullptr && listing->kind == Kind::Elevation) {
        listed = elevation_;
    } else if (listing != nullptr && listing->kind == Kind::Water) {
        listed = water_;
    } else if (listing != nullptr && listing->kind == Kind::GroundPaints) {
        listed = groundPaints_;
    } else if (listing != nullptr && listing->kind == Kind::Fireplaces) {
        listed = fireplaces_;
    } else if (listing != nullptr && listing->kind == Kind::Staircases) {
        listed = staircases_;
    } else if (listing != nullptr && listing->kind != Kind::Objects && listing->kind != Kind::Greenhouse) {
        for (const auto& c : coverings_) {
            if (c.wall == (listing->kind == Kind::Walls) && (listing->subsort == nullptr || c.subsort == listing->subsort)) {
                listed.push_back(c.guid);
            }
        }
    }
    if (listing != nullptr) {
        for (int f = 0; f < listing->count; ++f) {
            const Filter filter = listing->filters[static_cast<std::size_t>(f)];
            for (const auto& e : entries_) {
                if ((e.types & filter.type) != 0 && (filter.subsort == 0 || (e.subsort & filter.subsort) != 0)) {
                    listed.push_back(e.guid);
                }
            }
        }
    }
    if (listing != nullptr && listing->kind == Kind::Greenhouse && !limits_[1] && !limits_[2]) {
        listed.insert(listed.end(), greenhouse_.begin(), greenhouse_.end());
    }
    const bool noSubsort = listing != nullptr && listing->button == 0;
    const std::size_t look = wholesale_ ? 1 : 0;
    s.setVisible(s.find(root_, kArt[look]), !noSubsort);
    s.setVisible(s.find(root_, kNoSubsortArt[look]), noSubsort);
    for (const std::uint32_t id : {kArt[1 - look], kNoSubsortArt[1 - look], kMiddle[1 - look], kEndCap[1 - look]}) {
        s.setVisible(s.find(root_, id), false);
    }
    grid_.setJoined(noSubsort);
    const int art = s.find(root_, noSubsort ? kNoSubsortArt[look] : kArt[look]), middle = s.find(root_, kMiddle[look]), endCap = s.find(root_, kEndCap[look]);
    const int right = s.x(sorts_) + s.width(sorts_);
    s.move(middle, s.x(art) + s.width(art), s.y(middle));
    const bool middleShown = right > s.x(middle);
    s.setVisible(middle, middleShown);
    if (middleShown) {
        s.resize(middle, right - s.x(middle), s.height(middle));
    }
    s.move(endCap, middleShown ? s.x(middle) + s.width(middle) : s.x(middle), s.y(endCap));
    const int options = listing_ == Listing::AutoRoof ? autoRoofPanel_ : listing_ == Listing::RoofAngle ? anglePanel_ : -1;
    const bool catalogShown = listing != nullptr && options < 0;
    for (const int panel : {autoRoofPanel_, anglePanel_}) {
        if (panel >= 0) {
            s.setVisible(panel, panel == options);
            s.move(panel, right, s.y(panel));
        }
    }
    const int catalog = grid_.window();
    s.move(catalog, right, s.y(catalog));
    s.setVisible(catalog, catalogShown);
    grid_.setItems(std::move(listed), listing == nullptr ? 0 : static_cast<std::uint64_t>(listing->category) << 32 | listing->button);
    if (catalogShown) {
        grid_.fit();
    }
    s.setVisible(endCap, !catalogShown && options < 0);
    const int last = catalogShown ? catalog : options >= 0 ? options : endCap;
    s.resize(root_, s.x(last) + s.width(last), s.height(root_));
}

} // namespace app
