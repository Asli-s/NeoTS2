#include "create_pet_pages.hpp"

#include "scene/catalog_bins.hpp"
#include "zodiac_wheel.hpp"

#include <cstddef>
#include <cstdint>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kControls = 0xD136A1C7, kPages = 0xCCB7BD6A, kPageMarker = 0xAAAA, kPageAnchor = 0x2D050914;
constexpr std::uint32_t kWizardPane = 0xACB7BA47, kWholeName = 0x2CB7B3D6, kAccept = 0xEC6B2109, kCancel = 0xED012A1C, kUndo = 0x91DF373E,
                        kRedo = 0x91DF3747;
constexpr std::uint32_t kTabs = 0x4C6B1D69, kFirstTab = 0x8C6B0000;
constexpr std::uint32_t kFirstPage = 0xFEEDCA01, kRandom = 0xAC3405DF, kName = 0x8C6B1EB9, kNameBox = 1;
constexpr std::uint32_t kBreedPage = 0xFEEDCA02, kBreedItem = 0xFEED0E55, kBreedShape = 0xFEEDCC94, kBreedName = 0xD1A12D1F;
constexpr std::uint32_t kSaveBreed = 0x71800713, kRemoveBreed = 0x71800827, kPackageBreed = 0xB500;
constexpr std::size_t kBreedNameLetters = 36;
constexpr std::uint32_t kBodyPage = 0xFEEDCA06;
constexpr std::size_t kFirstPageTab = 0, kBreedTab = 1, kCollarTab = 3, kCoatTab = 4, kBodyTab = 5, kPersonalityTab = 6;
constexpr std::uint32_t kCollarPage = 0xFEEDCA04, kCoatPage = 0xFEEDCA05, kCollarSubtype = 5, kDeleteCollar = 0x2CFD6FDC;
constexpr std::uint32_t kCoatBinPage = 0xFEEDCA03, kOpenCoatBin = 0xB1AED266, kCoatItem = 0xFEEDCACF, kCoatBinOk = 0x4C6CA66D, kCoatBinCancel = 0x2C6CA64E,
                        kSaveCoat = 0x11882C33, kRemoveCoat = 0x71882CA5;
constexpr std::uint32_t kPersonalityPage = 0xFEEDCA07, kTraitRows = 0xA1000, kFirstTraitRow = 0x1000, kFirstTraitButton = 0xA;
constexpr std::array kTraitChoices{ts2::sim::PetTrait::First, ts2::sim::PetTrait::Middle, ts2::sim::PetTrait::Second};
constexpr std::uint32_t kBiography = 0x8CB7C11F, kBiographyWindow = 0x4CD0FDD9, kBiographyBox = 1, kPlainBackground = 0xAD06600A;
constexpr std::size_t kBiographyLetters = 1000;
constexpr DescriptionBox::BarPictures kBiographyBar{0xA9600375, 0xA9600370};

constexpr int kLargeDog = 1, kSmallDog = 2, kCat = 3;
constexpr int kDogs = -1;

struct PetButton {
    std::uint32_t id;
    CreatePetPages::Action action;
    int value;
    int species;
};
using Action = CreatePetPages::Action;
constexpr std::array<PetButton, 9> kButtons{{{0x31371000, Action::Gender, 0, 0},
                                             {0x31371001, Action::Gender, 1, 0},
                                             {0x31372000, Action::Age, 3, kDogs},
                                             {0x31372001, Action::Age, 4, kDogs},
                                             {0x31372002, Action::Age, 3, kCat},
                                             {0x31372003, Action::Age, 4, kCat},
                                             {0x31374000, Action::Size, kSmallDog, kDogs},
                                             {0x31374001, Action::Size, kLargeDog, kDogs},
                                             {0x31374002, Action::Size, kCat, kCat}}};

int valueOf(const ts2::sim::MadePet& pet, Action action) {
    return action == Action::Gender ? pet.gender : action == Action::Age ? pet.age : pet.species;
}

} // namespace

void CreatePetPages::attach(ts2::ui::Screen& screen, int root) {
    *this = {};
    pages_.fill(-1);
    controls_ = screen.find(root, kControls);
    if (controls_ < 0) {
        return;
    }
    sides_.attach(screen, root, controls_, false);
    for (const int c : screen.children(screen.find(controls_, kWizardPane))) {
        screen.setCovers(c, true);
    }
    loadFirstPage(screen, root);
    loadBreedPage(screen, root);
    loadCoatPages(screen, root);
    pages_[kBodyTab] = loadPage(screen, root, kBodyPage);
    body_.attach(screen, pages_[kBodyTab]);
    pages_[kPersonalityTab] = loadPage(screen, root, kPersonalityPage);
    pages_[kFirstPageTab] = page_;
    const int tabs = screen.find(controls_, kTabs);
    for (std::size_t i = 0; i < kTabCount; ++i) {
        screen.setEnabled(screen.find(tabs, kFirstTab + static_cast<std::uint32_t>(i)), pages_[i] >= 0);
    }
    openTab(screen, kFirstPageTab);
}

int CreatePetPages::loadPage(ts2::ui::Screen& screen, int root, std::uint32_t script) {
    const int pages = screen.find(controls_, kPages), anchor = screen.find(root, kPageAnchor);
    const int page = pages >= 0 && anchor >= 0 ? screen.load(kScripts, script, 0, 0, pages) : -1;
    if (const int marker = screen.find(page, kPageMarker); marker >= 0) {
        const auto from = screen.position(marker), to = screen.position(anchor);
        screen.move(page, to[0] - from[0], to[1] + screen.height(anchor) - from[1] - screen.height(marker));
    }
    return page;
}

void CreatePetPages::openTab(ts2::ui::Screen& screen, std::size_t tab) {
    const int tabs = screen.find(controls_, kTabs);
    const bool bodyWasOpen = body_.isOpen(screen);
    for (std::size_t i = 0; i < kTabCount; ++i) {
        screen.setChecked(screen.find(tabs, kFirstTab + static_cast<std::uint32_t>(i)), i == tab);
        screen.setVisible(pages_[i], i == tab);
    }
    name_.unfocus(screen);
    biography_.unfocus(screen);
    breeds_.leaveNames(screen);
    if (bodyWasOpen && tab != kBodyTab) {
        body_.leave();
    } else if (!bodyWasOpen && tab == kBodyTab) {
        body_.open(screen);
    }
    if (tab == kBreedTab) {
        breeds_.open(screen);
    } else if (tab == kCoatTab) {
        coat_.show(screen);
    } else if (tab == kCollarTab) {
        collars_.fill(screen, 0);
    }
}

void CreatePetPages::loadCoatPages(ts2::ui::Screen& screen, int root) {
    pages_[kCoatTab] = loadPage(screen, root, kCoatPage);
    coat_.attach(screen, pages_[kCoatTab]);
    pages_[kCollarTab] = loadPage(screen, root, kCollarPage);
    const std::vector<std::uint32_t> collarBins{1, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110};
    collars_.attach(screen, pages_[kCollarTab], std::array{OverlayRows::Kinds{kCollarPage, {kCollarSubtype}, collarBins}}, OverlayRows::kCreateSimBar);
    screen.setVisible(screen.find(pages_[kCollarTab], kDeleteCollar), false);
    coatBinPage_ = screen.load(kScripts, kCoatBinPage, 0, 0, root);
    if (coatBinPage_ < 0) {
        return;
    }
    screen.setVisible(coatBinPage_, false);
    CreateSimHeadBinDefaults bin;
    bin.columns = 2;
    bin.perPage = 6;
    bin.itemScript = kCoatItem;
    bin.itemShape = kBreedShape;
    bin.takesAgain = bin.drawsLater = true;
    coatBin_.attach(screen, coatBinPage_, bin);
    screen.setEnabled(screen.find(coatBinPage_, kRemoveCoat), false);
}

void CreatePetPages::setOverlays(ts2::ui::Screen& screen, PetCoatLayers::Source source, std::uint32_t species) {
    collars_.setSource(source.overlays, {}, {});
    coat_.setSource(screen, std::move(source), species);
}

std::vector<std::string> CreatePetPages::collars() const {
    return dashedGuids(collars_.worn());
}

void CreatePetPages::fit(ts2::ui::Screen& screen, int shift) {
    sides_.move(screen, shift);
    if (screen.visible(coatBinPage_)) {
        placeCoatBin(screen);
    }
}

void CreatePetPages::placeCoatBin(ts2::ui::Screen& screen) {
    const int page = pages_[kCoatTab], marker = screen.find(coatBinPage_, kPageMarker), pageMarker = screen.find(page, kPageMarker);
    if (marker >= 0 && pageMarker >= 0) {
        const auto from = screen.position(marker), to = screen.position(pageMarker);
        const auto at = screen.position(coatBinPage_), parent = screen.position(screen.parent(coatBinPage_));
        screen.move(coatBinPage_, at[0] - parent[0] + to[0] - from[0], at[1] - parent[1] + to[1] - from[1]);
    }
}

void CreatePetPages::openCoatBin(ts2::ui::Screen& screen) {
    if (coatBinPage_ < 0) {
        return;
    }
    placeCoatBin(screen);
    screen.setEnabled(screen.find(coatBinPage_, kCoatBinOk), false);
    screen.setEnabled(screen.find(coatBinPage_, kRemoveCoat), false);
    screen.setVisible(coatBinPage_, true);
    screen.setTakesMouse(controls_, false);
    coatBin_.open(screen);
}

void CreatePetPages::closeCoatBin(ts2::ui::Screen& screen) {
    screen.setVisible(coatBinPage_, false);
    screen.setTakesMouse(controls_, true);
}

std::optional<CreatePetPages::Click> CreatePetPages::clickedCoatBin(ts2::ui::Screen& screen, int window) {
    if (coatBinPage_ < 0 || !screen.visible(coatBinPage_)) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if ((id == kCoatBinOk || id == kCoatBinCancel) && screen.find(coatBinPage_, id) == window) {
        closeCoatBin(screen);
        return Click{Action::CoatBinDone, id == kCoatBinOk ? 1 : 0};
    }
    if (id == kSaveCoat || id == kRemoveCoat) {
        return Click{id == kSaveCoat ? Action::SaveCoat : Action::RemoveCoat};
    }
    const auto coat = coatBin_.clicked(screen, window);
    if (coat) {
        screen.setEnabled(screen.find(coatBinPage_, kCoatBinOk), true);
        return Click{Action::CoatBinPick, static_cast<int>(*coat)};
    }
    return Click{};
}

bool CreatePetPages::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (controls_ < 0 || !screen.visible(controls_)) {
        return false;
    }
    if (screen.visible(coatBinPage_)) {
        return coatBin_.mouseEvent(screen, e, x, y);
    }
    return breeds_.mouseEvent(screen, e, x, y) || body_.mouseEvent(screen, e, x, y) || coat_.mouseEvent(screen, e, x, y) || (screen.visible(pages_[kCollarTab]) && collars_.mouseEvent(screen, e, x, y));
}

void CreatePetPages::tick(ts2::ui::Screen& screen) {
    if (controls_ < 0 || !screen.visible(controls_)) {
        return;
    }
    breeds_.tick(screen);
    body_.tick(screen);
    coatBin_.tick(screen);
    collars_.tick(screen);
    coatChanged_ = coat_.tick(screen) || coatChanged_;
}

void CreatePetPages::showPersonality(ts2::ui::Screen& screen, const ts2::sim::MadePet& pet) {
    traits_ = pet.traits;
    showZodiacWheel(screen, pages_[kPersonalityTab], pet.sign);
    const int rows = screen.find(pages_[kPersonalityTab], kTraitRows);
    for (int row = 0; row < ts2::sim::kPetTraits; ++row) {
        const int window = screen.find(rows, kFirstTraitRow + static_cast<std::uint32_t>(row));
        for (std::size_t i = 0; i < kTraitChoices.size(); ++i) {
            screen.setChecked(screen.find(window, kFirstTraitButton + static_cast<std::uint32_t>(i)),
                              ts2::sim::petTrait(pet.traits, row) == kTraitChoices[i]);
        }
    }
}

std::optional<CreatePetPages::Click> CreatePetPages::clickedPersonality(ts2::ui::Screen& screen, int window) {
    if (!screen.visible(pages_[kPersonalityTab])) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window), row = screen.id(screen.parent(window)) - kFirstTraitRow;
    if (const auto sign = zodiacWheelSign(id)) {
        return Click{Action::Sign, *sign};
    }
    const std::uint32_t choice = id - kFirstTraitButton;
    if (choice >= kTraitChoices.size() || row >= static_cast<std::uint32_t>(ts2::sim::kPetTraits)) {
        return Click{};
    }
    return Click{Action::Traits, ts2::sim::withPetTrait(traits_, static_cast<int>(row), kTraitChoices[choice])};
}

void CreatePetPages::loadBreedPage(ts2::ui::Screen& screen, int root) {
    constexpr std::uint32_t kUpload = 0xB600, kSaveLocked = 0x51DF8117;
    const int page = pages_[kBreedTab] = loadPage(screen, root, kBreedPage);
    if (page < 0) {
        return;
    }
    CreateSimHeadBinDefaults bin;
    bin.columns = 2;
    bin.perPage = 6;
    bin.itemScript = kBreedItem;
    bin.itemShape = kBreedShape;
    bin.itemName = kBreedName;
    bin.nameLetters = kBreedNameLetters;
    bin.takesAgain = bin.drawsLater = true;
    breeds_.attach(screen, page, bin);
    for (const std::uint32_t id : {kRemoveBreed, kPackageBreed, kUpload}) {
        screen.setEnabled(screen.find(page, id), false);
    }
    screen.setVisible(screen.find(page, kSaveLocked), false);
    strip_.attach(screen, page, ts2::scene::kBreedCollectionKind);
}

int CreatePetPages::breedPage(const ts2::ui::Screen& screen) const {
    const int page = pages_[kBreedTab];
    return controls_ >= 0 && screen.visible(controls_) && screen.visible(page) && !screen.visible(coatBinPage_) ? page : -1;
}

std::vector<NameBox*> CreatePetPages::boxes() {
    std::vector<NameBox*> all{&name_, &biography_};
    const auto breeds = breeds_.nameBoxes();
    all.insert(all.end(), breeds.begin(), breeds.end());
    return all;
}

void CreatePetPages::loadFirstPage(ts2::ui::Screen& screen, int root) {
    page_ = loadPage(screen, root, kFirstPage);
    if (page_ < 0) {
        return;
    }
    const int frame = screen.find(page_, kName);
    name_.attach(screen, frame, screen.find(frame, kNameBox));
    biography_.attachBiography(screen, screen.find(screen.find(page_, kBiographyWindow), kBiographyBox), kBiographyLetters, kBiographyBar);
}

void CreatePetPages::show(ts2::ui::Screen& screen, const Shown& shown) {
    screen.setVisible(controls_, true);
    screen.setVisible(screen.find(page_, kRandom), !shown.inHousehold);
    name_.setName(screen, shown.pet.name);
    biography_.setName(screen, shown.pet.bio);
    showName(screen);
    coat_.setLook(shown.pet.look, !std::exchange(newPet_, false));
    if (screen.visible(pages_[kCoatTab])) {
        coat_.show(screen);
    }
    collars_.setWorn(catalogFamilies(ts2::sim::collars(shown.pet.look)));
    if (screen.visible(pages_[kCollarTab])) {
        collars_.fill(screen, 0);
    }
    body_.setSpecies(screen, shown.pet.species);
    showPersonality(screen, shown.pet);
    screen.setEnabled(screen.find(controls_, kUndo), shown.canUndo);
    screen.setEnabled(screen.find(controls_, kRedo), shown.canRedo);
    for (const std::uint32_t id : {kRemoveBreed, kPackageBreed}) {
        screen.setEnabled(screen.find(pages_[kBreedTab], id), shown.ownBreed);
    }
    screen.setEnabled(screen.find(coatBinPage_, kRemoveCoat), shown.ownCoat);
    for (const PetButton& button : kButtons) {
        const int window = screen.find(page_, button.id);
        const bool cat = shown.pet.species == kCat;
        screen.setVisible(window, button.species == 0 || (button.species == kCat) == cat);
        screen.setChecked(window, valueOf(shown.pet, button.action) == button.value);
    }
}

void CreatePetPages::hide(ts2::ui::Screen& screen) {
    showBiography(screen, false);
    closeCoatBin(screen);
    openTab(screen, kFirstPageTab);
    body_.forget();
    newPet_ = true;
    screen.setVisible(controls_, false);
}

void CreatePetPages::showName(ts2::ui::Screen& screen) {
    screen.setText(screen.find(controls_, kWholeName), name_.name());
}

void CreatePetPages::openName(ts2::ui::Screen& screen) {
    openTab(screen, kFirstPageTab);
    name_.focus(screen);
}

void CreatePetPages::showBiography(ts2::ui::Screen& screen, bool shown) {
    screen.setChecked(screen.find(page_, kBiography), shown);
    screen.setVisible(screen.find(page_, kBiographyWindow), shown);
    screen.setVisible(screen.find(page_, kPlainBackground), !shown);
    biography_.unfocus(screen);
    if (shown && biography_.name().empty()) {
        biography_.focus(screen);
    }
}

std::optional<CreatePetPages::Click> CreatePetPages::clicked(ts2::ui::Screen& screen, int window) {
    if (const auto click = clickedCoatBin(screen, window)) {
        return click;
    }
    int top = window;
    while (top >= 0 && top != controls_) {
        top = screen.parent(top);
    }
    if (controls_ < 0 || top < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    switch (id) {
    case kAccept: return Click{Action::Accept};
    case kCancel: return Click{Action::Cancel};
    case kUndo: return Click{Action::Undo};
    case kRedo: return Click{Action::Redo};
    case kRandom: return Click{Action::Random};
    case kBiography: showBiography(screen, !screen.visible(screen.find(page_, kBiographyWindow))); return Click{};
    default: break;
    }
    if (id >= kFirstTab && id - kFirstTab < kTabCount) {
        openTab(screen, id - kFirstTab);
        return Click{};
    }
    if (body_.clicked(screen, window)) {
        return Click{};
    }
    if (id == kSaveBreed || id == kRemoveBreed) {
        return Click{id == kSaveBreed ? Action::SaveBreed : Action::RemoveBreed};
    }
    if (id == kPackageBreed) {
        return Click{Action::PackageBreed};
    }
    if (const auto breed = breeds_.clicked(screen, window)) {
        return Click{Action::Breed, static_cast<int>(*breed)};
    }
    if (id == kOpenCoatBin) {
        openCoatBin(screen);
        return Click{Action::CoatBin};
    }
    if (screen.visible(pages_[kCoatTab])) {
        return coat_.clicked(screen, window) ? Click{Action::Coat} : Click{};
    }
    if (screen.visible(pages_[kCollarTab])) {
        return collars_.clicked(screen, window).value_or(false) ? Click{Action::Collar} : Click{};
    }
    if (const auto click = clickedPersonality(screen, window)) {
        return click;
    }
    for (const PetButton& button : kButtons) {
        if (button.id == id) {
            screen.setChecked(window, true);
            return Click{button.action, button.value};
        }
    }
    return Click{};
}

} // namespace app
