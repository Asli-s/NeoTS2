#include "game.hpp"

#include "game_shared.hpp"
#include "cursors.hpp"
#include "first_load.hpp"
#include "lot_life.hpp"
#include "neighborhood.hpp"
#include "neighborhood_ui.hpp"
#include "orbit.hpp"
#include "sim_clothes.hpp"

#include "content/cameras.hpp"
#include "content/install.hpp"
#include "content/lot.hpp"
#include "content/neighborhood.hpp"
#include "content/save_writer.hpp"
#include "content/story_album.hpp"
#include "content/ui_text.hpp"
#include "content/user_props.hpp"
#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/neighborhood_id.hpp"
#include "platform/platform.hpp"
#include "scene/builder.hpp"
#include "sim/empty_lot.hpp"
#include "sim/household_combine.hpp"
#include "sim/house_move.hpp"
#include "sim/lot_bulldoze.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pf = ts2::platform;

namespace app {

namespace {

constexpr std::string_view kVisitedNeighborhoods = "visitedNeighborhoods";
// The neighborhood loading screen. Its video's sweep starts at frame 101.
constexpr std::uint32_t kLoadingText = 0x00840010, kMakingText = 0x00CD0013, kHoodVideo = 0x8DA3ADEB;  // string ids, leakcheck: ok
constexpr std::size_t kHoodVideoSweep = 101;
constexpr std::uint32_t kUniversityType = 2, kVacationType = 5;
constexpr std::uint32_t kPngType = 0x856DDBAC, kGenericPicture = 0xCCC30155;

std::optional<ts2::nhoodid::NeighborhoodId> identityInFile(const std::filesystem::path& file) {
    try {
        ts2::dbpf::Package package{file};
        for (const auto& e : package.entries()) {
            if (e.key.type == ts2::nhoodid::kType) {
                return ts2::nhoodid::parse(package.read(e));
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("neighborhood: its kind can't be read for the loading screen: ") + ex.what());
    }
    return std::nullopt;
}

} // namespace

void Game::openNeighborhood(std::optional<CollegePick> college) {
    if (building_.valid()) {
        return;
    }
    leaveTileNames();
    // Saved here for now, as when the game writes them is not known yet.
    if (inNeighborhood_) {
        endLotSaves();
        saveDecorations();
    }
    const auto folder = hoods_[chosen_].folder;
    openHood_ = chosen_;
    openName_ = college ? college->name : hoods_[chosen_].name;
    openFolder_ = folder;
    const auto package = college ? college->package : ts2::content::neighborhoodPackage(folder);
    if (package != openPackage_) {
        dropCardTexts();
    }
    openPackage_ = package;
    ts2::diag::step("opening neighborhood " + ts2::diag::utf8(openPackage_.filename()));
    // The loading screen goes first, as closing it makes the window under it modal again.
    loadingScreen_.close(screen_);
    screen_.hideDialog(preview_);
    if (chooserOpen()) {
        closeChooser();
    } else {
        screen_.setModal(-1);
    }
    hoodLoadStarted_ = ts2::platform::ticksNs();
    building_ = startNeighborhoodBuild(openPackage_);
    showNeighborhoodLoading();
}

void Game::showNeighborhoodLoading() {
    std::uint32_t icon = app::neighborhoodIcon(1, 0, false);
    if (openPackage_ != ts2::content::neighborhoodPackage(openFolder_)) {
        if (const auto identity = identityInFile(openPackage_)) {
            icon = app::neighborhoodIcon(identity->type, identity->pack, false);
        }
    }
    loadingScreen_.open(screen_, uiWidth_, uiHeight_, {kHoodVideo, icon, data_.text(kNeighborhoodText, kLoadingText), openName_, kHoodVideoSweep},
                        hoodLoadStarted_);
}

void Game::openSubHoodChooser(std::uint32_t type) {
    if (chosen_ >= hoods_.size()) {
        return;
    }
    std::vector<app::SubHoodChooser::Item> items;
    for (const auto& c : app::subNeighborhoods(hoods_[chosen_].folder, type)) {
        items.push_back({c.name, c.description, readImage(c.picture), std::filesystem::path(c.picture).replace_extension(".package")});
    }
    subHoods_.open(screen_, data_, preview_, hoods_[chosen_].name, std::move(items), type);
}

void Game::subHoodAnswer(const app::SubHoodChooser::Answer& answer) {
    using Kind = app::SubHoodChooser::Answer::Kind;
    if (answer.kind == Kind::Closed) {
        subHoods_.close(screen_);
    } else if (answer.kind == Kind::Play && chosen_ < hoods_.size()) {
        const auto& item = subHoods_.item(answer.played);
        CollegePick college{item.package, item.name};
        subHoods_.close(screen_);
        leavePreviewDescription();
        if (inLot_) {
            screen_.hideDialog(preview_);
            screen_.setModal(-1);
            closeChooser();
            leaveToCollege_ = std::move(college);
            askToLeave(chosen_);
        } else {
            openNeighborhood(std::move(college));
        }
    }
}

// Opens a college. What the game saves or asks here is not known yet.
void Game::openCollege(const std::filesystem::path& package, const std::string& name) {
    if (building_.valid() || hoodRefreshing_.valid() || inLot_ || !inNeighborhood_) {
        return;
    }
    colleges_.close(screen_);
    endLotSaves();
    saveDecorations();
    openName_ = name;
    if (package != openPackage_) {
        dropCardTexts();
    }
    openPackage_ = package;
    ts2::diag::step("opening college " + ts2::diag::utf8(package.filename()));
    hoodLoadStarted_ = ts2::platform::ticksNs();
    building_ = startNeighborhoodBuild(openPackage_);
    showNeighborhoodLoading();
}

app::FirstLoadTexts Game::firstLoadTexts() {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kPackTitles = 1;  // a string id, leakcheck: ok
    app::FirstLoadTexts texts;
    for (std::uint32_t pack = 0; pack < 32; ++pack) {
        texts.packTitles.push_back(data_.text(kUiText, kPackTitles << 16 | (pack + 1)));
    }
    for (const std::uint16_t table : kNameTables) {
        texts.names[table] = data_.texts(kLiveText, table);
        texts.languageNames[table] = data_.languageTexts(kLiveText, table);
    }
    return texts;
}

std::future<Game::Built> Game::startNeighborhoodBuild(const std::filesystem::path& hoodPackage, bool entering) {
    apartmentsToFree_ &= !entering;
    if (entering) {
        // Entering can write the main neighborhood.
        waitForHoodCamera();
    }
    const std::filesystem::path folder = hoodPackage.parent_path();
    const ts2::scene::ImposterFolders imposters{hoodHighImposters() ? imposterCache(folder, liveHoodPonds(realisticSea_, realisticPonds_)) : std::filesystem::path{},
                                               redrawnImposters(folder)};
    std::set<std::uint32_t> drawnBefore = unsavedPictureFamilies(folder);
    return std::async(std::launch::async, [assets = assets_, install = install_, folder, hoodPackage, user = options_.user, seed = options_.seed,
                                                lock = options_.lock, firstLoadTexts = firstLoadTexts(), drawnBefore = std::move(drawnBefore),
                                                imposters, poolStyleSea = realisticSea_, poolStylePonds = realisticPonds_, realisticSky = realisticSky_,
                                                smoothLotSkirts = options_.smoothLotSkirts, entering,
                                                &renderer = renderer_] {
        assets.get()->setRealisticSky(realisticSky);
        ts2::scene::SceneBuilder builder(*assets.get());
        builder.setPoolStyleSea(poolStyleSea);
        builder.setPoolStylePonds(poolStylePonds);
        builder.setSmoothLotSkirts(smoothLotSkirts);
        Built b;
        b.welcomePack = app::setUpFirstLoad(install, user, folder, lock, *assets.get(), firstLoadTexts, seed.value_or(0));
        app::moveStoryAlbums(user, hoodPackage, lock);
        if (entering) {
            app::runHoodObjects(install, hoodPackage, lock, seed);
            app::clearEmptyApartments(hoodPackage, lock);
        }
        // Read apart, so missing family pictures are built at the same time.
        b.panel = app::NeighborhoodUi::read(hoodPackage, user, install);
        if (lock) {
            auto missing = app::NeighborhoodUi::householdsWithoutPictures(b.panel);
            std::erase_if(missing, [&](std::uint32_t family) { return drawnBefore.contains(family); });
            b.pictures = app::startFamilyPictureWorker(install, folder, std::move(missing));
        }
        b.effects = std::make_unique<ts2::content::EffectsFiles>(install);
        auto& effects = *b.effects;
        b.stats = app::buildNeighborhood(builder, install, hoodPackage, effects, seed, &b.times, imposters);
        app::addPlumbobs(builder, effects, folder, b.stats, b.plumbobs);
        b.scene = std::move(builder.scene());
        app::neighborhoodCamera(b.camera, install, b.stats, user);
        b.freeRig = ts2::content::findCamera(install, "CameraManNH", user);
        b.realisticSea = poolStyleSea;
        b.realisticPonds = poolStylePonds;
        if (const auto* file = effects.all()) {
            b.drift = ts2::scene::HoodDrift::load(*file, static_cast<std::uint32_t>(ts2::platform::ticksNs()));
            if (!b.drift) {
                ts2::diag::warning("the neighborhood camera won't drift: the effects file has no usable nhoodcam effect");
            }
        }
        b.id = app::neighborhoodId(hoodPackage);
        // The story album opens on a first visit (see openFirstStoryAlbum).
        const std::string visitName = ts2::diag::utf8(hoodPackage.stem());
        const auto visited = ts2::content::readUserStringSet(user, kVisitedNeighborhoods);
        if (b.id && std::find(visited.begin(), visited.end(), visitName) == visited.end()) {
            b.storyAlbum = ts2::content::readStoryAlbum(folder, *b.id);
        }
        {
            ts2::diag::Timer timer("neighborhood: make texture levels");
            ts2::scene::makeBlockLevels(b.scene);
        }
        b.gpu = renderer.prepare(b.scene);
        return b;
    });
}

void Game::showNeighborhood(Built built) {
    // The effects player reads the last neighborhood's effects file, so it goes first.
    endHoodFlight();
    dropHoodFade();
    hoodEffectPlayer_.reset();
    freeImposterBaker();
    forgetDecorating();
    hood_ = std::move(built);
    hoodSquares_.reset();
    keepUnsavedHoodPictures();
    hoodPictures_.reset();
    tenantPortraits_.reset();
    // Showing the same neighborhood again keeps the last one.
    if (hood_.id && static_cast<std::int16_t>(*hood_.id) != currentHoodId_) {
        lastHoodId_ = currentHoodId_;
        currentHoodId_ = static_cast<std::int16_t>(*hood_.id);
    }
    // Nothing else uses the assets now, so the last neighborhood's warnings can go.
    assets_.get()->warnings.clear();
    ts2::diag::info(std::format("neighborhood {} x {} tiles, {} lots, {} plants, {} decorations, {} of {} lot imposter objects, built in {:.1f} s",
                                hood_.stats.width, hood_.stats.height, hood_.stats.imposters, hood_.stats.plantsShown,
                                hood_.stats.decorationsShown, hood_.stats.imposterObjectsShown, hood_.stats.imposterObjects,
                                secondsSince(hoodLoadStarted_)));
    renderer_.upload(std::move(hood_.gpu));
    renderer_.setImposterLight(hood_.times.now().imposters);
    highlightedLot_ = 0;
    renderer_.show(hoodShown());
    startHoodEffects();
    skinCatalogs_.latest(assets_);
    hoodShownAt_ = ts2::platform::ticksNs();
    orbit_ = hood_.camera;
    hoodDrift_ = lotUi_.cameraOptions().flag(app::CameraOptionsPanel::kDrift, true) ? hood_.drift : std::nullopt;
    hoodFreeRig_ = std::move(hood_.freeRig);
    // Coming back from a lot keeps the saved camera angles, another neighborhood starts without any.
    if (hoodAnglesOf_ != openPackage_) {
        hoodAngles_ = {};
        hoodFreeAngles_ = {};
        hoodAnglesOf_ = openPackage_;
    }
    hoodSea_ = hood_.realisticSea;
    hoodPonds_ = hood_.realisticPonds;
    const bool subNeighborhood = openPackage_ != ts2::content::neighborhoodPackage(openFolder_);
    hoodUi_.open(openFolder_, openName_, std::move(hood_.panel), subNeighborhood && openHood_ < hoods_.size() ? hoods_[openHood_].name : std::string{});
    hoodUi_.cameraOptions().takeSettings(lotUi_.cameraOptions());
    hoodUi_.gameTips().takeTips(lotUi_.gameTips());
    hoodUi_.credits().takeCredits(lotUi_.credits());
    startFamilyPictures(std::move(hood_.pictures));
    startTenantPortraits();
    if (options_.bin == "families") {
        hoodUi_.showBin(app::NeighborhoodUi::Bin::Families);
        drawMissingBinPictures();
    } else if (options_.bin == "lots") {
        hoodUi_.showBin(app::NeighborhoodUi::Bin::Lots);
    } else if (options_.bin == "decorations") {
        hoodUi_.showBin(app::NeighborhoodUi::Bin::Decorations);
    } else if (options_.bin == "options") {
        hoodUi_.showOptions(true);
    } else if (options_.bin == "gameoptions") {
        hoodUi_.showOptions(true);
        hoodUi_.gameOptions().show(true);
    } else if (options_.bin == "audiooptions") {
        waitForAudioIndex();
        hoodUi_.showOptions(true);
        hoodUi_.audioOptions().show(true);
    } else if (options_.bin == "credits") {
        hoodUi_.showOptions(true);
        hoodUi_.credits().show(true);
    } else if (options_.bin == "gametips") {
        hoodUi_.showOptions(true);
        hoodUi_.gameTips().show(true);
    } else if (options_.bin == "cameraoptions") {
        hoodUi_.showOptions(true);
        hoodUi_.cameraOptions().show(true);
    } else if (options_.bin == "graphicsoptions") {
        hoodUi_.showOptions(true);
        hoodUi_.graphicsOptions().show(true);

    }
    screen_.hideDialog(menu_);
    screen_.hideDialog(preview_);
    screen_.setModal(-1);
    dropVideos();
    if (options_.bin == "chooser") {
        showChooser();
    } else if (options_.bin == "quit") {
        openQuitBox();
    }
    renderer_.setClearColor(0, 0, 0);
    inNeighborhood_ = true;
    if (audio_ && options_.shot.empty()) {
        audio_->endMenuMusic();
        audio_->enterMusic(ts2::audio::Music::Neighborhood);
    }
    startImposterBaker(hoodHighImposters());
    if (std::exchange(hoodFromLot_, false) || !startHoodFlight()) {
        openFirstVisitWindows();
    }
    if (options_.createSim) {
        enterCreateSim();
    } else if (options_.lot > 0) {
        enterLot(static_cast<std::uint32_t>(options_.lot));
    } else if (options_.clickX >= 0) {
        const auto id = lotAt(orbit_.camera(), width_, height_, static_cast<float>(options_.clickX), static_cast<float>(options_.clickY),
                              hood_.stats.lotFootprints);
        ts2::diag::step(std::format("clicked lot {}", id));
        if (id) {
            enterLot(id);
        }
    } else if (options_.cardX >= 0) {
        const auto id = lotAt(orbit_.camera(), width_, height_, static_cast<float>(options_.cardX), static_cast<float>(options_.cardY),
                              hood_.stats.lotFootprints);
        if (hoodUi_.showsEmptyLotMessage(id)) {
            showEmptyLotMessage(id);
        } else if (hoodUi_.clickable(id)) {
            showLotCard(id);
        }
    }
}

// University's Welcome dialog waits until a college is open, and Bon Voyage has none. A neighborhood
// reached on a trip shows no story album and isn't noted as visited, so the album opens on a later
// visit. On the way to a lot no window opens, as the lot would open under it. A pack's Welcome dialog
// then waits for the next neighborhood.
void Game::openFirstVisitWindows() {
    constexpr std::uint32_t kUniversityPack = 1, kBonVoyagePack = 10;
    constexpr std::int32_t kCollegeType = 2;
    if (hood_.welcomePack != 0) {
        packJustInstalled_ = hood_.welcomePack;
    }
    if (travelTo_ || arrival() != nullptr) {
        hood_.storyAlbum.reset();
    }
    if (travelTo_) {
        openFirstStoryAlbum();
        return;
    }
    std::uint32_t welcomePack = std::exchange(packJustInstalled_, 0);
    if (welcomePack == kUniversityPack && hoodUi_.hoodType() != kCollegeType) {
        packJustInstalled_ = welcomePack;
        welcomePack = 0;
    }
    if (welcomePack == kBonVoyagePack) {
        welcomePack = 0;
    }
    hoodUi_.hideAll(true);
    welcome_.open(screen_, uiWidth_, uiHeight_, welcomePack);
    if (!welcome_.isOpen()) {
        openFirstStoryAlbum();
    }
}

// The visit is noted in userProps.xml's visitedNeighborhoods.
void Game::openFirstStoryAlbum() {
    if (auto pages = std::exchange(hood_.storyAlbum, std::nullopt)) {
        if (options_.lock != nullptr) {
            ts2::content::saveToUserStringSet(options_.user, kVisitedNeighborhoods, ts2::diag::utf8(openPackage_.stem()));
        }
        storyAlbum_.open(screen_, uiWidth_, uiHeight_, openName_, std::move(*pages));
    }
    if (storyAlbum_.isOpen()) {
        hoodUi_.setStoryOpen(true);
    } else if (!chooserOpen()) {
        hoodUi_.hideAll(false);
    }
}

// The chooser over a neighborhood or lot: no backdrop, with Close and Quit. Picking a neighborhood
// from a lot leaves the lot first.
void Game::showChooser() {
    endCameraDrag();
    screen_.setVisible(screen_.find(menu_, kBackdrop), false);
    screen_.setVisible(screen_.find(menu_, kStartButtons), false);
    screen_.setVisible(screen_.find(menu_, kNeighborhoodButtons), true);
    if (inLot_) {
        lotUi_.hideForFreeCamera(true);
    } else {
        hoodUi_.hideAll(true);
        hoodUi_.showTag(0, 0, 0);
    }
    orbit_.keysOn = false;
    cursors_.show(app::Cursors::kArrow);
    screen_.setVisible(menu_, true);
    if (videos_.empty()) {
        readVideos();
        videosComing_ = true;
    }
    // Whether the game's plumbob starts over here is not known yet.
    playPlumbob();
    screen_.raise(menu_);
    screen_.raise(preview_);  // the preview a tile opens stays over the chooser
    screen_.setModal(menu_);
}

void Game::closeChooser() {
    clickedTile_.reset();  // a tile clicked just before has no preview to open now
    leaveTileNames();
    screen_.hideDialog(menu_);
    screen_.setModal(-1);
    if (inLot_) {
        lotUi_.hideForFreeCamera(false);
    } else {
        hoodUi_.hideAll(false);
    }
    orbit_.keysOn = true;
}

// A second click soon after enters a lot that can be played, else the lot's card opens once the wait ends.
// With no bin open, a lot nobody lives on shows a message instead.
void Game::lotClicked(float x, float y) {
    const auto id = lotAt(orbit_.camera(), width_, height_, x, y, hood_.stats.lotFootprints);
    if (hoodUi_.movingFamily() != nullptr) {
        moveInClicked(id);
        return;
    }
    if (id != 0 && arrivalLotRefused(id)) {
        clickedLot_ = 0;
        hoodUi_.hideCard();
        return;
    }
    if (!hoodUi_.clickable(id)) {
        clickedLot_ = 0;
        hoodUi_.hideCard();
        return;
    }
    if (!arrival_ && hoodUi_.showsEmptyLotMessage(id)) {
        clickedLot_ = 0;
        showEmptyLotMessage(id);
        return;
    }
    const std::uint64_t now = ts2::platform::ticksNs();
    const auto& lived = hoodUi_.occupiedLots();
    const auto* card = hoodUi_.card(id);
    const bool away = !arrival_ && card != nullptr && card->visiting;
    if (clickedLot_ == id && !away && now - clickedAt_ <= kDoubleClickNs &&
        (arrival_ || hoodUi_.enterableEmpty(id) || std::find(lived.begin(), lived.end(), id) != lived.end())) {
        clickedLot_ = 0;
        hoodUi_.hideCard();
        enterLot(id);
        return;
    }
    clickedLot_ = id;
    clickedAt_ = now;
}

const Game::Arrival* Game::arrival() {
    // The trip's neighborhood isn't shown yet.
    if (building_.valid() || hoodShownNext_) {
        return nullptr;
    }
    if (arrival_ && arrival_->neighborhood != currentHoodId_) {
        arrival_.reset();
    }
    return arrival_ ? &*arrival_ : nullptr;
}

// Says why a trip can't go on to a lot. False when it can, and with no trip.
bool Game::arrivalLotRefused(std::uint32_t lot) {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kVisitCommunity = 0x00870001;  // string ids, leakcheck: ok
    constexpr std::uint32_t kHomeTaken = 0x02580010, kHotelTaken = 0x02580011, kPickLodging = 0x02580012, kLotTaken = 0x00D20005;  // string ids, leakcheck: ok
    constexpr std::uint32_t kOkButton = 2;
    const Arrival* here = arrival();
    const auto* card = hoodUi_.card(lot);
    if (here == nullptr || card == nullptr) {
        return false;
    }
    const bool fits = std::ranges::find(here->choice.lots, static_cast<std::int32_t>(lot)) != here->choice.lots.end();
    if (fits && !card->visited) {
        return false;
    }
    std::string text;
    if (!here->choice.lodging) {
        text = fits ? data_.text(kNeighborhoodText, kLotTaken) : data_.text(kUiText, kVisitCommunity);
    } else {
        text = data_.text(kUiText, !fits ? kPickLodging : card->lotType == ts2::sim::lot_type::kHotel ? kHotelTaken : kHomeTaken);
    }
    endCameraDrag();
    hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, text, {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
    return true;
}

void Game::showEmptyLotMessage(std::uint32_t lot) {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001;  // a string id, leakcheck: ok
    constexpr std::uint32_t kForSaleIcon = 0xA9601494, kCommunityIcon = 0xA9601493, kOkButton = 2;
    const auto* card = hoodUi_.card(lot);
    if (card == nullptr) {
        return;
    }
    const auto message = ts2::sim::emptyLotMessage({card->lotType, card->owned, hoodUi_.hoodType()});
    endCameraDrag();
    const auto picture = data_.image(kImages, message.communityPicture ? kCommunityIcon : kForSaleIcon);
    hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, data_.text(kNeighborhoodText, message.text), {{kOkButton, data_.text(kUiText, kOkText)}},
                      picture ? &*picture : nullptr);
}

namespace {

std::string withValue(std::string text, const std::string& value) {
    if (const auto at = text.find("%s"); at != std::string::npos) {
        text.replace(at, 2, value);
    }
    return text;
}

constexpr std::uint32_t kBulldozeAskText = 0x0083001B;    // "Are you sure you want to bulldoze the lot: %s?", leakcheck: ok
constexpr std::uint32_t kBulldozeFamilyText = 0x0083001E; // "You must first move the %s family from this lot...", leakcheck: ok
constexpr std::uint32_t kBulldozeStudentsText = 0x00C90012;  // "You must first move the %s household ... into the Students Bin", leakcheck: ok
constexpr std::uint32_t kBulldozeAwayText = 0x00D20011;      // "The %s household is currently visiting %s. ...", leakcheck: ok
constexpr std::uint32_t kBulldozeVisitedText = 0x00D20003;   // "A household is currently visiting this lot.", leakcheck: ok
constexpr std::uint32_t kBulldozeTenantsText = 0x00DF0007; // "You must remove all tenants from this lot...", leakcheck: ok
constexpr std::uint32_t kBulldozeIcon = 0xCCC30315;

} // namespace

// Refuses a lot with a household, a visiting one or tenants, else asks first.
void Game::bulldozeClicked(std::uint32_t lot) {
    const auto where = std::find_if(hood_.stats.lotFootprints.begin(), hood_.stats.lotFootprints.end(),
                                    [&](const ts2::scene::LotFootprint& f) { return f.id == lot; });
    if (lot == 0 || where == hood_.stats.lotFootprints.end()) {
        return;
    }
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
    constexpr std::uint32_t kOkButton = 2;
    endCameraDrag();
    const auto picture = data_.image(kImages, kBulldozeIcon);
    const auto* card = hoodUi_.card(lot);
    const auto& lived = hoodUi_.occupiedLots();
    if (std::find(lived.begin(), lived.end(), lot) != lived.end()) {
        const std::string name = card ? card->name : std::string{};
        const bool away = card != nullptr && card->visiting && !card->visiting->empty();
        const std::string text = away ? ts2::content::formatted(data_.text(kNeighborhoodText, kBulldozeAwayText), {name, *card->visiting})
                                      : withValue(data_.text(kNeighborhoodText, hoodUi_.collegeOpen() ? kBulldozeStudentsText : kBulldozeFamilyText), name);
        hoodMessage_.open(screen_, uiWidth_, uiHeight_, away ? gameName() : std::string{}, text, {{kOkButton, data_.text(kUiText, kOkText)}},
                          picture && !away ? &*picture : nullptr);
        return;
    }
    if (card != nullptr && card->visited) {
        hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, data_.text(kNeighborhoodText, kBulldozeVisitedText), {{kOkButton, data_.text(kUiText, kOkText)}},
                          picture ? &*picture : nullptr);
        return;
    }
    if (where->apartments && !where->apartments->empty()) {
        hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, data_.text(kNeighborhoodText, kBulldozeTenantsText), {{kOkButton, data_.text(kUiText, kOkText)}},
                          picture ? &*picture : nullptr);
        return;
    }
    bulldozeLot_ = lot;
    bulldozeAsk_.open(screen_, uiWidth_, uiHeight_, {}, withValue(data_.text(kNeighborhoodText, kBulldozeAskText), card ? card->address : std::string{}),
                      {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}}, picture ? &*picture : nullptr);
}

void Game::answerBulldoze(bool yes) {
    bulldozeAsk_.close(screen_);
    if (!yes) {
        bulldozeLot_ = 0;
        return;
    }
    bulldozingPopup_.open(screen_, uiWidth_, uiHeight_);
    bulldozeFrames_ = app::SavingPopup::kSteps;
}

void Game::runShownCombine() {
    if (combineFrames_ == 0 || --combineFrames_ > 0) {
        return;
    }
    const std::uint32_t moving = std::exchange(combineMoving_, 0), lot = std::exchange(combineLot_, 0);
    std::string problem;
    try {
        if (options_.lock == nullptr) {
            throw std::runtime_error("the save folder is not held by this game");
        }
        saveDecorations();
        // The households live in the main neighborhood's package, also when a college or downtown is open.
        const auto hoodFile = ts2::content::neighborhoodPackage(openFolder_);
        // Read in a scope of its own, so the file is closed before the writer replaces it.
        const std::vector<std::uint8_t> hoodBytes = [&] {
            std::ifstream in(hoodFile, std::ios::binary);
            return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }();
        if (hoodBytes.empty()) {
            throw std::runtime_error("the neighborhood's package could not be read");
        }
        ts2::dbpf::PackageImage hood = ts2::dbpf::readImage(hoodBytes);
        const auto catalog = skinCatalogs_.latest(assets_).outfits;
        const auto characters = hoodUi_.characterFiles();
        const ts2::sim::JoiningClothes clothes{
            [&](const std::vector<std::uint32_t>& guids) { return app::clothesOf(characters.get(), guids, catalog.get()); },
            app::guidCountDraws()(1), app::productsIn(catalog.get())};
        if (const std::string why = ts2::sim::combineHouseholds(hood, moving, lot, clothes); !why.empty()) {
            throw std::runtime_error(why);
        }
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(hoodFile, ts2::dbpf::writeImage(hood), ts2::content::SaveTarget::Replace);
        // The joined household gets a new family picture, drawn when the neighborhood is read again.
        if (auto pictures = app::withoutFamilyPictures(openFolder_, {moving, lot})) {
            writer.add(pictures->first, std::move(pictures->second), ts2::content::SaveTarget::Replace);
        }
        writer.commit();
        forgetUnsavedFamilyPictures({moving, lot});
        ts2::diag::info(std::format("combined household {} into household {}", moving, lot));
    } catch (const std::exception& ex) {
        problem = ex.what();
    }
    if (!problem.empty()) {
        ts2::diag::error("the households could not be combined: " + problem);
    }
    refreshNeighborhood();
    if (!hoodRefreshing_.valid()) {
        combiningPopup_.close(screen_);
    }
}

void Game::changeFundsInNeighborhood(const ts2::sim::FundsChange& change) {
    // Loading and making neighborhoods read and write the same package.
    if (!inNeighborhood_ || options_.lock == nullptr || loadingScene() || collegeMaking_.valid()) {
        return;
    }
    try {
        // The households live in the main neighborhood's package, also when a college or downtown is open.
        const auto file = ts2::content::neighborhoodPackage(openFolder_);
        saveDecorations();
        ts2::dbpf::PackageImage package = readPackage(file);
        if (!ts2::sim::changeFamilyFunds(package, ts2::content::loadNeighborhood(file), change)) {
            return;
        }
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(file, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
        writer.commit();
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the household's funds could not be changed: ") + ex.what());
        return;
    }
    refreshNeighborhood();
}

std::vector<app::CollegeDialogs::College> Game::chooserColleges(std::uint32_t type) {
    std::vector<app::CollegeDialogs::College> colleges;
    for (const auto& c : app::subNeighborhoods(openFolder_, type)) {
        colleges.push_back({c.name, c.description, readImage(c.picture), std::filesystem::path(c.picture).replace_extension(".package")});
    }
    return colleges;
}

// Create a College: Play makes the colleges one by one, then opens the last.
void Game::collegeClicked(int window) {
    collegeAnswer(colleges_.clicked(screen_, window));
}

void Game::openCollegeChooser(std::uint32_t type) {
    if (inLot_) {
        endCameraDrag();
        lotUi_.hideForFreeCamera(true);
        orbit_.keysOn = false;
        cursors_.show(app::Cursors::kArrow);
    } else {
        hoodUi_.hideCard();
        hoodUi_.showBin(app::NeighborhoodUi::Bin::None);
        hoodUi_.showOptions(false);
    }
    // The title names the main neighborhood, in a college too. Quit can't be pressed on a lot.
    if (!colleges_.openChooser(screen_, data_, uiWidth_, uiHeight_, mainHoodName(), chooserColleges(type), !inLot_, type)) {
        closeCollegeChooser();
    }
}

void Game::closeCollegeChooser() {
    colleges_.close(screen_);
    if (inLot_) {
        lotUi_.hideForFreeCamera(false);
        orbit_.keysOn = true;
    }
}

void Game::openSeasonChooser() {
    std::optional<ts2::nhoodid::NeighborhoodId> identity;
    try {
        identity = ts2::content::neighborhoodIdentity(openPackage_);
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("neighborhood: its seasons can't be read: ") + ex.what());
    }
    if (!identity) {
        return;
    }
    app::SeasonChooser::Seasons seasons{};
    std::copy(identity->seasons.begin(), identity->seasons.end(), seasons.begin());
    if (unsavedSeasons_ && unsavedSeasons_->package == openPackage_) {
        seasons = unsavedSeasons_->seasons;
    }
    hoodUi_.hideCard();
    hoodUi_.showBin(app::NeighborhoodUi::Bin::None);
    hoodUi_.showOptions(false);
    if (!seasonChooser_.open(screen_, uiWidth_, uiHeight_, seasons)) {
        ts2::diag::warning("neighborhood: the Season Chooser can't open");
    }
}

void Game::seasonChooserClicked(int window) {
    const auto answer = seasonChooser_.clicked(screen_, window);
    using Kind = app::SeasonChooser::Answer::Kind;
    if (answer.kind == Kind::Cancel) {
        seasonChooser_.close(screen_);
    } else if (answer.kind == Kind::Ok) {
        seasonChooser_.close(screen_);
        unsavedSeasons_ = UnsavedSeasons{openPackage_, answer.seasons};
    }
}

void Game::collegeAnswer(const app::CollegeDialogs::Answer& answer) {
    using Kind = app::CollegeDialogs::Answer::Kind;
    if (answer.kind == Kind::Closed) {
        closeCollegeChooser();
    } else if (answer.kind == Kind::Quit) {
        colleges_.close(screen_);
        openQuitBox();
    } else if (answer.kind == Kind::Create) {
        std::vector<app::CollegeDialogs::Template> templates;
        for (const auto& t : app::neighborhoodTemplates(install_, openFolder_, colleges_.type())) {
            templates.push_back({t.id, t.name, t.description, readImage(t.picture)});
        }
        // With every template used, only the vacation dialog shows (with its all-used message). The
        // others go straight to Create Custom.
        if (templates.empty() && colleges_.type() != kVacationType) {
            openNewNeighborhood(colleges_.type());
            return;
        }
        constexpr std::uint32_t kBonVoyage = 0x400;
        const bool addAll = (colleges_.type() == kUniversityType || colleges_.type() == kVacationType) &&
                            (ts2::content::installedPacksMask(ts2::content::inGameOrder(ts2::content::findProducts(install_))) & kBonVoyage) != 0;
        colleges_.openCreate(screen_, data_, uiWidth_, uiHeight_, std::move(templates), addAll, mainHoodName());
    } else if (answer.kind == Kind::Play && !answer.college.empty() && !collegeMaking_.valid()) {
        if (!inLot_) {
            openCollege(answer.college, answer.collegeName);
            return;
        }
        closeCollegeChooser();
        if (answer.college == openPackage_) {
            askToLeave(std::nullopt);
        } else {
            leaveToCollege_ = CollegePick{answer.college, answer.collegeName};
            askToLeave(openHood_);
        }
    } else if (answer.kind == Kind::Delete && !inLot_ && !collegeMaking_.valid()) {
        askToDeletePlace(answer);
    } else if (answer.kind == Kind::Make && !answer.templates.empty() && !collegeMaking_.valid()) {
        makingType_ = colleges_.type();
        closeCollegeChooser();
        askForColleges(answer.templates);
    } else if (answer.kind == Kind::Custom && !collegeMaking_.valid()) {
        openNewNeighborhood(answer.customType);
    }
}

void Game::askForColleges(const std::vector<std::string>& ids) {
    if (!inLot_) {
        makeColleges(ids);
        return;
    }
    collegesAfterLot_ = ids;
    askToLeave(std::nullopt, true);
}

void Game::makeColleges(const std::vector<std::string>& ids) {
    collegeFolder_ = openFolder_;
    collegesToMake_.clear();
    const auto templates = app::neighborhoodTemplates(install_, openFolder_, makingType_);
    for (const auto& id : ids) {
        const auto t = std::find_if(templates.begin(), templates.end(), [&](const auto& t) { return t.id == id; });
        collegesToMake_.push_back({id, t != templates.end() ? t->name : id.empty() && customOrder_ ? customOrder_->name : std::string{}});
    }
    madeCollege_.reset();
    makeNextCollege();
}

void Game::showNeighborhoodMaking(const std::string& name, std::uint32_t type) {
    constexpr std::uint32_t kSuburbType = 4;
    constexpr std::int32_t kSuburbPack = 3;
    const std::uint32_t icon = app::neighborhoodIcon(static_cast<std::int32_t>(type), type == kSuburbType ? kSuburbPack : 0, true);
    loadingScreen_.open(screen_, uiWidth_, uiHeight_, {kHoodVideo, icon, data_.text(kNeighborhoodText, kMakingText), name, kHoodVideoSweep},
                        ts2::platform::ticksNs());
}

void Game::makeNextCollege() {
    const auto [id, name] = collegesToMake_.front();
    collegesToMake_.erase(collegesToMake_.begin());
    collegesBefore_.clear();
    for (const auto& c : app::subNeighborhoods(openFolder_, makingType_)) {
        collegesBefore_.push_back(c.picture);
    }
    showNeighborhoodMaking(name, makingType_);
    collegeMaking_ = std::async(std::launch::async, [assets = assets_, install = install_, user = options_.user, folder = openFolder_, lock = options_.lock,
                                                     texts = firstLoadTexts(), seed = options_.seed, type = makingType_, ids = std::vector<std::string>{id},
                                                     custom = id.empty() ? customOrder_ : std::nullopt,
                                                     picture = id.empty() ? data_.bytes(kPngType, kImages, kGenericPicture) : std::vector<std::uint8_t>{}] {
        if (custom) {
            return app::addCustomSubNeighborhood(install, user, folder, lock, *assets.get(), texts, seed.value_or(0), type, *custom, picture);
        }
        return app::addSubNeighborhoods(install, user, folder, lock, *assets.get(), texts, seed.value_or(0), type, ids);
    });
}

void Game::finishCollege() {
    if (!collegesAfterLot_.empty() && !inLot_ && !collegeMaking_.valid()) {
        // Waits for the neighborhood to be read again after the lot's save.
        if (inNeighborhood_ && !hoodSavedInLot_ && !householdsReading_.valid() && !hoodRefreshing_.valid()) {
            makeColleges(std::exchange(collegesAfterLot_, {}));
        } else {
            loadingScreen_.tick(screen_, ts2::platform::ticksNs());
        }
        return;
    }
    if (!collegeMaking_.valid()) {
        return;
    }
    if (collegeMaking_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        loadingScreen_.tick(screen_, ts2::platform::ticksNs());
        return;
    }
    const auto [problem, welcomePack] = collegeMaking_.get();
    if (welcomePack != 0) {
        packJustInstalled_ = welcomePack;
    }
    const bool here = inNeighborhood_ && collegeFolder_ == openFolder_;
    if (!problem.empty() || !here) {
        if (!problem.empty()) {
            ts2::diag::error("the sub-neighborhood could not be made: " + problem);
        }
        collegesToMake_.clear();
        loadingScreen_.close(screen_);
        madeCollege_.reset();
        lotAfterColleges_.reset();
        if (here) {
            hoodUi_.showSubNeighborhoodChoosers(openFolder_);
        }
        return;
    }
    for (const auto& c : app::subNeighborhoods(openFolder_, makingType_)) {
        if (std::find(collegesBefore_.begin(), collegesBefore_.end(), c.picture) == collegesBefore_.end()) {
            madeCollege_ = {std::filesystem::path(c.picture).replace_extension(".package"), c.name};
        }
    }
    if (!collegesToMake_.empty()) {
        makeNextCollege();
        return;
    }
    hoodUi_.showSubNeighborhoodChoosers(openFolder_);
    loadingScreen_.close(screen_);
    // Colleges made from a lot are not entered. The player goes back to the lot.
    if (lotAfterColleges_) {
        madeCollege_.reset();
        travelTo_ = lotAfterColleges_;
        return;
    }
    if (madeCollege_) {
        const auto [package, name] = *std::exchange(madeCollege_, std::nullopt);
        openCollege(package, name);
    }
}

void Game::runShownBulldoze() {
    runShownCombine();
    runShownMoveOut();
    runShownMoveHouse();
    bulldozingPopup_.tick(screen_);
    if (bulldozeFrames_ == 0 || --bulldozeFrames_ > 0) {
        return;
    }
    const std::uint32_t lot = bulldozeLot_;
    bulldozeLot_ = 0;
    std::string problem;
    try {
        if (options_.lock == nullptr) {
            throw std::runtime_error("the save folder is not held by this game");
        }
        const auto readFile = [](const std::filesystem::path& path) {
            std::ifstream in(path, std::ios::binary);
            return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        };
        // Decorations are written first, so reading the neighborhood again keeps them.
        saveDecorations();
        const auto hoodFile = openPackage_;
        const std::vector<std::uint8_t> hoodBytes = readFile(hoodFile);
        if (hoodBytes.empty()) {
            throw std::runtime_error("the neighborhood's package could not be read");
        }
        ts2::dbpf::PackageImage hood = ts2::dbpf::readImage(hoodBytes);
        ts2::content::SaveWriter writer(*options_.lock);
        // The main neighborhood's package lists the graves and the households, and may not be the one
        // that places the lot.
        const auto mainFile = ts2::content::neighborhoodPackage(openFolder_);
        const bool subHood = hoodFile != mainFile;
        ts2::dbpf::PackageImage mainImage = subHood ? ts2::dbpf::readImage(readFile(mainFile)) : ts2::dbpf::PackageImage{};
        bool mainChanged = false;
        if (const auto* card = hoodUi_.card(lot); card != nullptr && card->ownedValue) {
            const auto id = static_cast<std::int32_t>(lot);
            std::string unread;
            if (const auto placed = ts2::sim::readMoveHood(hood, unread); placed && placed->lots.contains(id)) {
                mainChanged = ts2::sim::payLotOwner(subHood ? mainImage : hood, placed->lots.at(id), isVacationPlace(hoodFile), *card->ownedValue);
            }
        }
        if (const std::string why = ts2::sim::removePlacedLot(hood, static_cast<std::int16_t>(lot)); !why.empty()) {
            throw std::runtime_error(why);
        }
        const auto lotFile = openFolder_ / "Lots" /
                             (openFolder_.filename().u8string() + u8"_Lot" + std::u8string(reinterpret_cast<const char8_t*>(std::to_string(lot).c_str())) + u8".package");
        const bool hasFile = std::filesystem::exists(lotFile);
        // A broken lot can still be bulldozed, with only its listed graves saved.
        std::optional<ts2::content::Lot> saved;
        try {
            if (hasFile) {
                saved = ts2::content::loadLot(lotFile);
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::format("lot {} could not be read for graves: {}", lot, ex.what()));
        }
        const auto graves = ts2::sim::moveGraves(subHood ? mainImage : hood, ts2::content::loadNeighborhood(mainFile), static_cast<std::int16_t>(lot),
                                                 saved ? &*saved : nullptr);
        if (!graves) {
            throw std::runtime_error("the neighborhood's list of graves could not be read");
        }
        if (subHood && (mainChanged || *graves > 0)) {
            writer.add(mainFile, ts2::dbpf::writeImage(mainImage), ts2::content::SaveTarget::Replace);
        }
        putHoodCamera(hood);
        writer.add(hoodFile, ts2::dbpf::writeImage(hood), ts2::content::SaveTarget::Replace);
        if (hasFile) {
            writer.remove(lotFile);
        }
        writer.commit();
        ts2::diag::info(std::format("bulldozed lot {}, {} graves moved", lot, *graves));
    } catch (const std::exception& ex) {
        problem = ex.what();
    }
    if (!problem.empty()) {
        bulldozingPopup_.close(screen_);
        ts2::diag::error("the lot could not be bulldozed: " + problem);
        return;
    }
    hoodUi_.hideCard();
    // The lot goes at once, the box only once the neighborhood is read again.
    bulldozedLot_ = lot;
    renderer_.setImpostersLeftOut({lot});
    showHoodInstances();
    refreshNeighborhood();
    if (!hoodRefreshing_.valid()) {
        bulldozingPopup_.close(screen_);
    }
}

void Game::placePlumbobs(std::uint64_t now) {
    if (hood_.plumbobs.empty()) {
        return;
    }
    const auto camera = viewCamera();
    const auto forward = ts2::render::normalize(ts2::render::sub(camera.target, camera.eye));
    // Looking straight down, y stands in for up.
    const auto side = ts2::render::cross(forward, {0, 0, 1});
    const auto right = ts2::render::normalize(ts2::render::dot(side, side) > 1e-8f ? side : ts2::render::cross(forward, {0, 1, 0}));
    const auto up = ts2::render::cross(right, forward);
    plumbobPlaces_.clear();
    hood_.plumbobs.place(static_cast<double>(now - hoodShownAt_) / 1e9, right, up, plumbobPlaces_);
    for (const auto& [instance, place] : plumbobPlaces_) {
        renderer_.setPlace(instance, place);
    }
}

void Game::showLotTag() {
    if (neighborhoodCovered()) {
        return;
    }
    float x = 0, y = 0;
    pf::mousePosition(x, y);
    if (options_.hoverX >= 0) {
        x = static_cast<float>(options_.hoverX);
        y = static_cast<float>(options_.hoverY);
    }
    std::uint32_t lot = 0;
    const auto [ux, uy] = toUi(x, y);
    const bool overPanels = screen_.over(ux, uy);
    const std::uint32_t under = overPanels ? 0 : lotAt(orbit_.camera(), width_, height_, x, y, hood_.stats.lotFootprints);
    if (!down_) {
        lot = under;
    }
    hoodUi_.showMovingFamily(!overPanels, ux, uy);
    finishLotPlacing();
    stepGroundEdits();
    finishPackagingLot();
    if (hoodUi_.tool() != app::NeighborhoodUi::Tool::MoveLot) {
        putLotBack();
    }
    if (hoodUi_.tool() != app::NeighborhoodUi::Tool::Decorate) {
        stopDecorating();
    }
    if (hoodUi_.tool() != app::NeighborhoodUi::Tool::PlaceLot) {
        stopPlacingLot();
    }
    if (hoodUi_.tool() == app::NeighborhoodUi::Tool::MoveLot) {
        highlightLot(0);
        showMoveLot(overPanels, under);
        hoodUi_.showTag(0, 0, 0);
        return;
    }
    if (hoodUi_.tool() == app::NeighborhoodUi::Tool::Decorate) {
        highlightLot(0);
        hoodCursor_ = !overPanels && decorating_.cursor != 0 ? decorating_.cursor : app::Cursors::kArrow;
        if (!dragFrom_ && !turnFrom_) {
            cursors_.show(hoodCursor_);
        }
        hoodUi_.showTag(0, 0, 0);
        return;
    }
    if (hoodUi_.tool() == app::NeighborhoodUi::Tool::PlaceLot) {
        highlightLot(0);
        hoodCursor_ = overPanels ? app::Cursors::kArrow : (placeLot_.cursor != 0 ? placeLot_.cursor : app::Cursors::kArrow);
        if (!dragFrom_ && !turnFrom_) {
            cursors_.show(hoodCursor_);
        }
        hoodUi_.showTag(0, 0, 0);
        return;
    }
    if (hoodUi_.tool() == app::NeighborhoodUi::Tool::MoveFamily) {
        showMoveFamily(overPanels, lot);
        return;
    }
    if (hoodUi_.tool() == app::NeighborhoodUi::Tool::MoveHouse) {
        showMoveHouse(overPanels, lot);
        return;
    }
    showRefusedLot(0);
    if (hoodUi_.tool() == app::NeighborhoodUi::Tool::Bulldoze) {
        hoodCursor_ = overPanels ? app::Cursors::kArrow : app::Cursors::kBulldoze;
        if (!dragFrom_ && !turnFrom_) {
            cursors_.show(hoodCursor_);
        }
        highlightLot(lot);
        hoodUi_.showTag(0, 0, 0);
        return;
    }
    // Every lot can be picked here, as no family is being moved in. An open card hides the
    // highlight.
    highlightLot(under != hoodUi_.cardLot() ? under : 0);
    const auto where = std::find_if(hood_.stats.lotFootprints.begin(), hood_.stats.lotFootprints.end(),
                                    [&](const ts2::scene::LotFootprint& f) { return f.id == lot; });
    hoodCursor_ = where == hood_.stats.lotFootprints.end() ? app::Cursors::kArrow : app::Cursors::kLiveObjectAvailable;
    if (!dragFrom_ && !turnFrom_) {
        cursors_.show(hoodCursor_);
    }
    if (where == hood_.stats.lotFootprints.end()) {
        hoodUi_.showTag(0, 0, 0);
        return;
    }
    const auto at = app::screenPoint(orbit_.camera(), width_, height_, {(where->x0 + where->x1) / 2, (where->y0 + where->y1) / 2, where->z - 2});
    const auto [tagX, tagY] = toUi(at[0], at[1]);
    hoodUi_.showTag(lot, tagX, tagY);
}

void Game::showLotCard(std::uint32_t lot, bool join) {
    if (neighborhoodCovered()) {
        return;
    }
    if (const auto ui = lotCentreOnUi(lot)) {
        drawMissingFamilyPicture(lot);
        hoodUi_.showCard(lot, (*ui)[0], (*ui)[1], join);
    }
}

std::optional<std::array<int, 2>> Game::lotCentreOnUi(std::uint32_t lot) const {
    const auto where = std::find_if(hood_.stats.lotFootprints.begin(), hood_.stats.lotFootprints.end(),
                                    [&](const ts2::scene::LotFootprint& f) { return f.id == lot; });
    if (where == hood_.stats.lotFootprints.end()) {
        return std::nullopt;
    }
    const auto at = app::screenPoint(orbit_.camera(), width_, height_, {(where->x0 + where->x1) / 2, (where->y0 + where->y1) / 2, where->z - 2});
    return toUi(at[0], at[1]);
}

void Game::freeEmptyApartments() {
    // The package has one writer at a time, and a lot being loaded has read it already.
    if (!apartmentsToFree_ || inLot_ || !inNeighborhood_ || travelTo_ || leavingFor_ || loadingScene() || hoodSceneInUse() || hoodRefreshing_.valid() ||
        neighborhoodCovered() || dialogOpen() || lotSaveRunning() || collegeMaking_.valid()) {
        return;
    }
    apartmentsToFree_ = false;
    waitForHoodCamera();
    if (app::clearEmptyApartments(openPackage_, options_.lock)) {
        refreshNeighborhood();
    }
}

void Game::refreshNeighborhood() {
    if (building_.valid() || hoodRefreshing_.valid() || !inNeighborhood_ || endingLotSaves_) {
        return;
    }
    // Saved first, or deleted decorations would come back from the package.
    saveDecorations();
    hoodRefreshPackage_ = openPackage_;
    hoodRefreshing_ = startNeighborhoodBuild(openPackage_, false);
}

void Game::showRefreshedNeighborhood(Built built) {
    if (!inNeighborhood_ || hoodRefreshPackage_ != openPackage_) {
        bulldozedLot_ = 0;
        renderer_.setImpostersLeftOut({});
        bulldozingPopup_.close(screen_);
        combiningPopup_.close(screen_);
        movingOutPopup_.close(screen_);
        movingHousePopup_.close(screen_);
        return;
    }
    // Read before the bulldoze, so it is read again.
    if (bulldozedLot_ != 0 && std::any_of(built.stats.lotFootprints.begin(), built.stats.lotFootprints.end(),
                                          [&](const ts2::scene::LotFootprint& f) { return f.id == bulldozedLot_; })) {
        refreshNeighborhood();
        return;
    }
    // Decorations changed meanwhile, so it is saved and built again.
    if (!decorating_.unsaved.empty()) {
        saveDecorations();
        refreshNeighborhood();
        return;
    }
    if (bulldozedLot_ != 0) {
        bulldozedLot_ = 0;
        renderer_.setImpostersLeftOut({});
        bulldozingPopup_.close(screen_);
    }
    combiningPopup_.close(screen_);
    movingOutPopup_.close(screen_);
    movingHousePopup_.close(screen_);
    moveHouseOver_ = {};
    endHoodFlight();
    dropHoodFade();
    hoodEffectPlayer_.reset();
    freeImposterBaker();
    const bool atNight = hood_.times.atNight;
    forgetDecorating();
    hood_.scene = std::move(built.scene);
    hoodPictures_.reset();
    hood_.stats = std::move(built.stats);
    hood_.plumbobs = std::move(built.plumbobs);
    hood_.times = std::move(built.times);
    hood_.effects = std::move(built.effects);
    hoodUi_.takeHouseholds(std::move(built.panel));
    startTenantPortraits();
    hoodSea_ = built.realisticSea;
    hoodPonds_ = built.realisticPonds;
    renderer_.upload(std::move(built.gpu));
    renderer_.setImposterLight(hood_.times.now().imposters);
    highlightedLot_ = 0;
    renderer_.show(hoodShown());
    if (hood_.times.atNight != atNight) {
        toggleNight();
    }
    startHoodEffects();
    startImposterBaker(hoodHighImposters());
    ts2::diag::info("neighborhood: built again");
    if (hoodWaterStale()) {
        refreshNeighborhood();
    }
}

void Game::applySeaWater() {
    if (inLot_ && skirtSource_ && skirtSource_->poolStyleSea != realisticSea_) {
        auto source = std::make_shared<SkirtSource>(*skirtSource_);
        source->poolStyleSea = realisticSea_;
        skirtSource_ = std::move(source);
        showMargin(lotViewOptions_.skirtMargin.value_or(skirtSource_->defaultMargin));
    }
    if (inNeighborhood_ && hoodWaterStale()) {
        refreshNeighborhood();
    }
}

void Game::openStoryAlbum() {
    if (!inNeighborhood_ || storyAlbum_.isOpen() || !hood_.id) {
        return;
    }
    finishSnapshot();
    storyAlbum_.open(screen_, uiWidth_, uiHeight_, openName_, ts2::content::readStoryAlbum(openPackage_.parent_path(), *hood_.id));
    hoodUi_.setStoryOpen(true);
}

} // namespace app
