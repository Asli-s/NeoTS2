#include "game.hpp"

#include "lot_life.hpp"
#include "portraits.hpp"

#include "content/object_thumbnails.hpp"
#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "formats/hash.hpp"
#include "platform/platform.hpp"
#include "scene/hair_swing.hpp"
#include "scene/portrait.hpp"
#include "sim/recolour_rows.hpp"
#include "sim/selection.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace pf = ts2::platform;

namespace app {

namespace {

// The game's cache of Create-A-Sim pictures. New ones are written once, as the dialog closes.
class CasPictureCache {
public:
    explicit CasPictureCache(std::filesystem::path file) : file_(std::move(file)), cache_(file_, ts2::content::ObjectThumbnails::kCasType) {}
    CasPictureCache(const CasPictureCache&) = delete;
    CasPictureCache& operator=(const CasPictureCache&) = delete;
    ~CasPictureCache() {
        if (!drawn_.empty()) {
            cache_ = ts2::content::ObjectThumbnails(std::filesystem::path{});  // closes the file before it is written
            ts2::content::storeThumbnails(file_, drawn_);
        }
    }
    // `high` is a clothing piece's instance, or the crc24 of a face overlay's picture name.
    std::optional<ts2::tga::Pixels> picture(std::uint32_t low, std::uint32_t high) {
        constexpr std::uint32_t kMaxSide = 256;
        for (const auto& [key, picture] : drawn_) {
            if (key.instance == low && key.instanceHigh == high) {
                return picture;
            }
        }
        return cache_.pictureAt(high, low, kMaxSide);
    }
    void add(std::uint32_t low, const ts2::tga::Pixels& picture, std::uint32_t high) {
        constexpr std::uint32_t kOwnGroup = 0xFFFFFFFF;
        drawn_.push_back({{ts2::content::ObjectThumbnails::kCasType, kOwnGroup, low, high}, picture});
    }

private:
    std::filesystem::path file_;
    ts2::content::ObjectThumbnails cache_;
    std::vector<std::pair<ts2::dbpf::ResourceKey, ts2::tga::Pixels>> drawn_;
};

std::shared_ptr<CasPictureCache> casPictureCache(const std::filesystem::path& neighborhood) {
    return std::make_shared<CasPictureCache>(neighborhood.parent_path().parent_path() / "Thumbnails" / "CASThumbnails.package");
}

template <typename Draw>
std::optional<ts2::tga::Pixels> keptPicture(CasPictureCache& cache, const std::string& name, Draw draw) {
    const std::uint32_t low = ts2::hash::crc32(name), high = ts2::hash::crc24(name);
    if (auto kept = cache.picture(low, high)) {
        return kept;
    }
    std::optional<ts2::tga::Pixels> picture = draw();
    if (picture) {
        cache.add(low, *picture, high);
    }
    return picture;
}

} // namespace

// The appearance editor (Dialog type 0x15). Pauses the game.
void Game::updateChangeAppearance() {
    auto& world = lotLife_->simulation().world();
    if (updateSurgery()) {
        return;
    }
    if (world.changeAppearanceAsked() == nullptr) {
        closeChangeAppearance();
        return;
    }
    if (changeAppearance_.isOpen() && changeAppearanceSim_ != world.changeAppearanceAsked()->asker) {
        closeChangeAppearance();
    }
    if (changeAppearance_.isOpen()) {
        changeAppearance_.update(screen_, appearanceShown_ && tickViewSim(appearanceShown_->sim));
        return;
    }
    if (changeAppearance_.open(screen_, uiWidth_, uiHeight_)) {
        changeAppearanceSim_ = world.changeAppearanceAsked()->asker;
        const auto offered = lotLife_->appearanceHairs(world.changeAppearanceAsked()->asker);
        auto shared = std::make_shared<const LotLife::AppearanceHairs>(offered);
        app::ChangeAppearanceDialog::HairSource source;
        source.hairsOf = [this, shared](const std::string& tone, bool custom, std::uint32_t category) {
            return lotLife_->appearanceHairs(*shared, tone, custom, category);
        };
        source.product = [this](const auto& hair) { return lotLife_->pieceMark(hair); };
        source.pictureOf = [this, age = offered.age, gender = offered.gender](const auto& hair) { return drawHairPicture(age, gender, hair); };
        source.toneOf = [this](const auto& hair) { return lotLife_->hairTone(hair); };
        source.outfitHair = [this, shared](const auto& hair, std::uint32_t category, const std::string& tone, bool customTones) {
            return lotLife_->outfitHair(*shared, hair, category, tone, customTones);
        };
        source.hasOutfit = outfitsWithClothes(offered);
        constexpr std::uint32_t kElder = 0x10;
        const bool elder = (offered.age & kElder) != 0;
        source.elder = elder;
        source.simView = [this, shared](const ts2::scene::AppearanceLook& look, unsigned width, unsigned height, float turn) {
            return drawSimView(*shared, look, width, height, turn);
        };
        app::OverlayRows::Source overlays = overlaySource(shared);
        changeAppearance_.setOverlays(screen_, std::move(overlays), lotLife_->appearanceWornOverlays(offered),
                                      lotLife_->facialHairTone(offered), elder);
        changeAppearance_.setJewelry(jewelrySource(shared), ts2::scene::jewelryLists(offered.data));
        changeAppearance_.setHairs(screen_, offered.tone, offered.slots, std::move(source));
        changeAppearance_.setTabs(screen_, lotLife_->appearanceTabs(offered));
        endCameraDrag();
        pausedBeforeChangeAppearance_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("Change Appearance: its UI script is missing, the look is left as it is");
        world.answerChangeAppearance(false);
    }
}

void Game::updatePlanOutfit() {
    updateBusinessOutfit();
    updateBuyClothes();
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.planOutfitAsked();
    const auto* suggested = asked == nullptr ? world.suggestOutfitAsked() : nullptr;
    if (asked == nullptr && suggested == nullptr) {
        closePlanOutfit();
        return;
    }
    const std::int16_t asker = asked != nullptr ? asked->asker : suggested->asker;
    if (planOutfit_.isOpen() && planOutfitSim_ != asker) {
        closePlanOutfit();
    }
    if (planOutfit_.isOpen()) {
        planOutfit_.update(screen_, planOutfitShown_ && tickViewSim(planOutfitShown_->sim));
        return;
    }
    if (!planOutfit_.open(screen_, uiWidth_, uiHeight_, suggested != nullptr)) {
        ts2::diag::warnOnce("Plan Outfit: its UI script is missing, the outfit is left as it is");
        if (suggested != nullptr) {
            world.answerSuggestOutfit(std::nullopt);
        } else {
            world.answerPlanOutfit(false);
        }
        return;
    }
    planOutfitSim_ = asker;
    const std::uint32_t category = asked != nullptr ? asked->category : suggested->choice.category;
    auto sim = std::make_shared<const LotLife::AppearanceHairs>(lotLife_->appearanceHairs(asker));
    const auto worn = [&](std::uint32_t part) -> std::optional<ts2::scenegraph::Link> {
        const auto it = sim->data.lists.find(category << 16 | part);
        return it != sim->data.lists.end() && !it->second.empty() ? std::optional(it->second.front()) : std::nullopt;
    };
    constexpr std::uint32_t kTop = 0x04, kBody = 0x08, kBottom = 0x10;
    app::PlanOutfitDialog::Source source;
    source.pictureOf = [pictures = clothingPictures(sim->age, sim->gender)](const ts2::scenegraph::Link& piece, bool) { return pictures(piece); };
    source.worn = ts2::scene::wornOutfit(sim->data, category);
    source.planned = [sim, category](const ts2::scene::OutfitPick& pick) { return ts2::scene::plannedOutfit(sim->data, category, pick); };
    source.simView = [this, sim](const auto& planned, unsigned width, unsigned height, float turn) {
        return drawPlanOutfitView(*sim, planned, width, height, turn);
    };
    planOutfit_.setRack(screen_, suggested != nullptr ? lotLife_->shopRack(*sim, category) : lotLife_->outfitRack(*sim, category), worn(kTop), worn(kBottom), worn(kBody), std::move(source));
    endCameraDrag();
    pausedBeforePlanOutfit_ = lotLife_->paused();
    lotLife_->setPaused(true);
}

void Game::answerPlanOutfit(bool ok) {
    if (lotLife_) {
        auto& world = lotLife_->simulation().world();
        const auto* asked = world.planOutfitAsked();
        if (const auto* suggested = asked == nullptr ? world.suggestOutfitAsked() : nullptr) {
            const bool picked = ok && planOutfit_.isOpen() && planOutfitSim_ == suggested->asker;
            world.answerSuggestOutfit(picked ? std::optional(planOutfit_.picked()) : std::nullopt);
            closePlanOutfit();
            return;
        }
        bool changed = false;
        if (ok && asked != nullptr && planOutfit_.isOpen() && planOutfitSim_ == asked->asker) {
            changed = lotLife_->wearPlannedOutfit(asked->asker, asked->category, planOutfit_.planned());
            if (changed) {
                portraitRedraw_ = asked->asker;
                portraitFromData_ = true;
            }
        }
        // An OK that changed nothing is a Cancel.
        world.answerPlanOutfit(ok && changed);
    }
    closePlanOutfit();
}

void Game::closePlanOutfit() {
    if (planOutfit_.turning()) {
        pf::showCursor();
    }
    if (lotLife_ && pausedBeforePlanOutfit_) {
        lotLife_->setPaused(*pausedBeforePlanOutfit_);
    }
    pausedBeforePlanOutfit_.reset();
    planOutfitSim_.reset();
    dropPlanOutfitSim();
    planOutfit_.close(screen_);
}

Game::ViewSim Game::keepViewSim(ts2::scene::Actor actor) {
    renderer_.addMaterials(lot_);
    renderer_.addMeshes(lot_);
    // Hidden, so it never shows on the lot.
    const auto hide = [&](std::size_t instance) {
        lot_.instances[instance].hidden = true;
        renderer_.setInstance(lot_, instance);
    };
    for (const auto& s : actor.skinned) {
        hide(s.instance);
    }
    for (const auto& h : actor.held) {
        hide(h.instance);
    }
    return {std::move(actor), {}};
}

void Game::dropViewSim(const ViewSim& sim) {
    if (!lotLife_) {
        return;
    }
    lotLife_->removePictureSim(lot_, sim.actor);
    for (const auto& s : sim.actor.skinned) {
        renderer_.setInstance(lot_, s.instance);
    }
    for (const auto& h : sim.actor.held) {
        renderer_.setInstance(lot_, h.instance);
    }
}

// Real time, at most 100 ms a frame. Only drawn frames count.
bool Game::tickViewSim(ViewSim& sim) {
    constexpr std::uint64_t kLongestNs = 100'000'000;
    const std::uint64_t now = ts2::platform::ticksNs();
    sim.frame = static_cast<double>(std::min(now - viewSimTickedAt_, kLongestNs)) / 1e9;
    viewSimTickedAt_ = now;
    return ts2::scene::hairSwings(sim.hair.motion);
}

void Game::dropAppearanceSim() {
    if (appearanceShown_) {
        dropViewSim(appearanceShown_->sim);
    }
    appearanceShown_.reset();
}

void Game::dropPlanOutfitSim() {
    if (planOutfitShown_) {
        dropViewSim(planOutfitShown_->sim);
    }
    planOutfitShown_.reset();
}

void Game::dropPieHead() {
    if (pieHead_) {
        dropViewSim(pieHead_->sim);
    }
    pieHead_.reset();
}

void Game::updatePieHead() {
    const std::int16_t id = pieMenu_.isOpen() ? lotLife_->selected() : std::int16_t{0};
    if (pieHead_ && (pieHead_->id != id || pieHead_->page != pieMenu_.shownPages())) {
        dropPieHead();
    }
    if (id == 0) {
        return;
    }
    if (!pieHead_) {
        ts2::scene::PoseJoints wornJoints;
        auto actor = lotLife_->addPieHeadSim(lot_, id, wornJoints);
        const auto* sim = lotLife_->simulation().world().find(id);
        if (!actor || sim == nullptr) {
            return;
        }
        constexpr std::size_t kStage = 0x3A, kStateFlags = 0x54, kSpecies = 0xBA;
        constexpr int kZombieFlag = 1;
        // The menu script's kZombieTiltAngle.
        constexpr float kZombieLean = -0.25f;
        const int stage = sim->personData[kStage], flags = sim->personData[kStateFlags], species = sim->personData[kSpecies];
        pieHead_.emplace();
        pieHead_->sim = keepViewSim(std::move(*actor));
        for (const auto& [instance, joints] : wornJoints) {
            renderer_.setJoints(instance, joints);
        }
        pieHead_->id = id;
        pieHead_->page = pieMenu_.shownPages();
        pieHead_->pose = ts2::scene::pieHeadPose(stage, species);
        pieHead_->faces = ts2::scene::pieHeadFaces(stage, flags);
        pieHead_->kind = {species > 0, (flags & kZombieFlag) != 0 ? kZombieLean : 0.0f};
        viewSimTickedAt_ = ts2::platform::ticksNs();
    }
    auto& head = *pieHead_;
    tickViewSim(head.sim);
    auto& view = head.view;
    view.hair.seconds += std::exchange(head.sim.frame, 0);
    ts2::scene::turnPieHead(view.turn, pieMenu_.mouseFromHead(), view.hair.seconds * 1000);
    if (ts2::scene::pieFaceDone(view)) {
        const auto pick = std::uniform_int_distribution<std::size_t>(0, head.faces.size() - 1)(pieFaceRandom_);
        view.face = lotLife_->animations().bound(head.sim.actor.rig, std::string(head.faces[pick]));
        view.faceStart = view.hair.seconds;
    }
    ts2::diag::Timer timer("pie menu head");
    const auto pixels = [&](int units) { return static_cast<unsigned>(std::lround(static_cast<float>(units) * screen_.uiSize())); };
    using Menu = app::PieMenuUi;
    if (auto picture = app::drawPieHead(lot_, renderer_, lotLife_->animations(), head.sim.actor, head.pose, pixels(Menu::kHeadWidth),
                                        pixels(Menu::kHeadHeight), head.kind, view)) {
        pieMenu_.setHead(std::move(*picture));
    }
    renderer_.show(lotShown());
}

std::function<std::optional<ts2::tga::Pixels>(const ts2::scenegraph::Link& piece)> Game::clothingPictures(std::uint32_t age, std::uint32_t gender) {
    auto casPictures = casPictureCache(openFolder_);
    return [this, age, gender, casPictures](const ts2::scenegraph::Link& piece) -> std::optional<ts2::tga::Pixels> {
        if (!lotLife_) {
            return std::nullopt;
        }
        const std::string name = lotLife_->clothingPictureName(age, gender, piece);
        if (!name.empty()) {
            if (auto cached = casPictures->picture(ts2::hash::crc32(name), piece.instance)) {
                return cached;
            }
        }
        auto picture = drawClothingPicture(age, gender, piece);
        if (picture && !name.empty()) {
            casPictures->add(ts2::hash::crc32(name), *picture, piece.instance);
        }
        return picture;
    };
}

std::optional<ts2::tga::Pixels> Game::drawClothingPicture(std::uint32_t age, std::uint32_t gender, const ts2::scenegraph::Link& piece) {
    if (!lotLife_) {
        return std::nullopt;
    }
    const auto view = lotLife_->clothingPictureView(age, piece);
    const auto actor = view ? lotLife_->addClothingPictureSim(lot_, age, gender, piece) : std::nullopt;
    return actor ? drawCasPicture(age, *actor, *view,
                                  ts2::scene::clothingPicturePose(ts2::scene::pictureAge(age), lotLife_->pieceParts(piece)))
                 : std::nullopt;
}

std::optional<ts2::tga::Pixels> Game::drawPlanOutfitView(const LotLife::AppearanceHairs& sim,
                                                         const std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>& planned,
                                                         unsigned width, unsigned height, float turn) {
    if (!lotLife_) {
        return std::nullopt;
    }
    // Building the Sim is slow, so a turn reuses it.
    if (!planOutfitShown_ || planOutfitShown_->outfit != planned) {
        dropPlanOutfitSim();
        auto built = lotLife_->addPlanOutfitSim(lot_, sim, planned);
        if (!built) {
            return std::nullopt;
        }
        planOutfitShown_ = PlanOutfitShown{planned, keepViewSim(std::move(*built))};
    }
    auto& shown = planOutfitShown_->sim;
    shown.hair.seconds += std::exchange(shown.frame, 0);
    auto view = app::drawOutfitView(lot_, renderer_, lotLife_->animations(), shown.actor, ts2::scene::simViewPose(shown.actor.age), width,
                                    height, turn, shown.hair);
    renderer_.show(lotShown());
    return view;
}

std::optional<ts2::tga::Pixels> Game::drawHairPicture(std::uint32_t age, std::uint32_t gender, const ts2::scenegraph::Link& hair) {
    if (!lotLife_) {
        return std::nullopt;
    }
    const auto view = lotLife_->hairPictureView(age);
    const auto actor = view ? lotLife_->addHairPictureSim(lot_, age, gender, hair) : std::nullopt;
    return actor ? drawCasPicture(age, *actor, *view) : std::nullopt;
}

// A head is shown on the whole face, as makeup is.
std::optional<ts2::tga::Pixels> Game::drawHeadPicture(std::uint32_t age, const ts2::scene::MadeLook& look) {
    if (!lotLife_) {
        return std::nullopt;
    }
    const auto view = lotLife_->overlayPictureView(age, "face_fullFace_cropH");
    const auto actor = view ? lotLife_->addHeadPictureSim(lot_, age, look) : std::nullopt;
    return actor ? drawCasPicture(age, *actor, *view) : std::nullopt;
}

// Which camera the game draws the Sim bin's pictures with is not known yet.
std::optional<ts2::tga::Pixels> Game::drawWholeSimPicture(std::uint32_t age, const ts2::scene::MadeLook& look) {
    if (!lotLife_) {
        return std::nullopt;
    }
    const auto view = lotLife_->wholeSimPictureView(age);
    const auto actor = view ? lotLife_->addHeadPictureSim(lot_, age, look) : std::nullopt;
    return actor ? drawCasPicture(age, *actor, *view) : std::nullopt;
}

app::OverlayRows::Source Game::overlaySource(std::shared_ptr<const LotLife::AppearanceHairs> sim) {
    app::OverlayRows::Source overlays;
    overlays.overlaysOf = [this, sim](const std::vector<std::uint32_t>& subtypes, const std::vector<std::uint32_t>& bins,
                                      const std::string& hairTone) {
        std::vector<app::OverlayRows::Choice> choices;
        for (const auto& o : lotLife_->appearanceOverlays(*sim, hairTone, subtypes, bins)) {
            choices.push_back({o.family, o.product, o.icon, o.subtype, o.bin, o.mesh, o.downloaded});
        }
        return choices;
    };
    overlays.binOf = [this, sim](const std::string& family) { return lotLife_->overlayBin(*sim, family); };
    overlays.pictureOf = overlayPictures(sim->age, sim->gender);
    return overlays;
}

app::JewelryPage::Source Game::jewelrySource(std::shared_ptr<const LotLife::AppearanceHairs> sim) {
    app::JewelryPage::Source source;
    source.piecesOf = [this, sim](const std::vector<std::uint32_t>& bins, std::uint32_t category) {
        std::vector<app::JewelryPage::Piece> pieces;
        for (const auto& [o, key] : lotLife_->appearanceJewelry(*sim, bins, category)) {
            pieces.push_back({{o.family, o.product, o.icon, o.subtype, o.bin, o.mesh, o.downloaded}, key});
        }
        return pieces;
    };
    source.pictureOf = overlayPictures(sim->age, sim->gender);
    source.familyOf = [this](const ts2::scenegraph::Link& piece) { return lotLife_->overlayFamily(piece); };
    source.wear = [this](ts2::scene::JewelryLists& lists, std::uint32_t outfits, std::uint32_t bin,
                         const std::optional<ts2::scenegraph::Link>& piece) { lotLife_->wearJewelry(lists, outfits, bin, piece); };
    source.hasOutfit = outfitsWithClothes(*sim);
    return source;
}

std::array<bool, app::JewelryPage::kOutfitCount> Game::outfitsWithClothes(const LotLife::AppearanceHairs& sim) {
    constexpr std::uint32_t kEveryday = 0x01, kTop = 0x04, kBody = 0x08, kBottom = 0x10;
    std::array<bool, app::JewelryPage::kOutfitCount> has{};
    for (std::size_t i = 0; i < has.size(); ++i) {
        const std::uint32_t category = app::JewelryPage::kOutfits[i];
        has[i] = !lotLife_->clothingPieces(sim, category == kEveryday ? kTop | kBody | kBottom : kBody, category).empty();
    }
    return has;
}

// Cached pictures are read. The rest are drawn and added to the cache.
std::function<std::optional<ts2::tga::Pixels>(const app::OverlayRows::Choice&, const std::string&)> Game::overlayPictures(std::uint32_t age,
                                                                                                                  std::uint32_t gender) {
    auto casPictures = casPictureCache(openFolder_);
    return [this, casPictures, age, gender](const app::OverlayRows::Choice& choice, const std::string& hairTone) {
        const std::string name = lotLife_->overlayPictureName(age, gender, choice.family, hairTone);
        if (!name.empty()) {
            if (auto cached = casPictures->picture(ts2::hash::crc32(name), ts2::hash::crc24(name))) {
                return cached;
            }
        }
        auto picture = drawOverlayPicture(age, gender, choice.family, ts2::scene::overlayPictureShot(choice.subtype, choice.bin), hairTone);
        if (picture && !name.empty()) {
            casPictures->add(ts2::hash::crc32(name), *picture, ts2::hash::crc24(name));
        }
        return picture;
    };
}

std::optional<ts2::tga::Pixels> Game::drawOverlayPicture(std::uint32_t age, std::uint32_t gender, const std::string& family, const std::string& shot,
                                                         const std::string& hairTone) {
    if (!lotLife_) {
        return std::nullopt;
    }
    const auto view = lotLife_->overlayPictureView(age, shot);
    const auto actor = view ? lotLife_->addOverlayPictureSim(lot_, age, gender, family, hairTone) : std::nullopt;
    return actor ? drawCasPicture(age, *actor, *view) : std::nullopt;
}

std::optional<ts2::tga::Pixels> Game::drawCollarPicture(const ts2::scenegraph::Link& collar, unsigned side) {
    if (!lotLife_) {
        return std::nullopt;
    }
    const auto pet = lotLife_->addCollarPicturePet(lot_, collar);
    return drawPetPicture(pet, side);
}

std::function<std::optional<ts2::tga::Pixels>(const ts2::scenegraph::Link&)> Game::collarPictures() {
    auto cache = casPictureCache(openFolder_);
    return [this, cache](const ts2::scenegraph::Link& collar) {
        const std::string name = lotLife_->petOverlayPictureName(collar);
        if (!name.empty()) {
            if (auto cached = cache->picture(ts2::hash::crc32(name), ts2::hash::crc24(name))) {
                return cached;
            }
        }
        auto picture = drawCollarPicture(collar, ts2::scene::PictureView::kSize);
        if (picture && !name.empty()) {
            cache->add(ts2::hash::crc32(name), *picture, ts2::hash::crc24(name));
        }
        return picture;
    };
}

// The game ships a picture of each of its pet markings. A custom one has none.
std::function<std::optional<ts2::tga::Pixels>(const ts2::scenegraph::Link&)> Game::markingPictures() {
    auto cache = casPictureCache(openFolder_);
    return [this, cache](const ts2::scenegraph::Link& marking) -> std::optional<ts2::tga::Pixels> {
        const std::string name = lotLife_->petOverlayPictureName(marking);
        return name.empty() ? std::nullopt : cache->picture(ts2::hash::crc32(name), ts2::hash::crc24(name));
    };
}

std::function<std::optional<ts2::tga::Pixels>(const std::string&)> Game::petShapePictures(std::uint32_t species, std::string region) {
    constexpr std::uint32_t kSmallDog = 4, kCat = 8;
    auto cache = casPictureCache(openFolder_);
    return [this, cache, species, region = std::move(region)](const std::string& family) -> std::optional<ts2::tga::Pixels> {
        const char* kind = species == kCat ? "cat" : species == kSmallDog ? "smalldog" : "dog";
        return keptPicture(*cache, std::string("adultfemale") + kind + ts2::scene::dashedGuid(family) + region,
                          [&] { return lotLife_ ? drawPetPicture(lotLife_->addPetShapeSim(lot_, species, family, region)) : std::nullopt; });
    };
}

std::function<std::optional<ts2::tga::Pixels>(const std::string&)> Game::petOptionPictures(std::uint32_t species, std::uint32_t option) {
    constexpr std::uint32_t kLargeDog = 2, kCat = 8;
    auto cache = casPictureCache(openFolder_);
    return [this, cache, cat = species == kCat, option](const std::string& family) -> std::optional<ts2::tga::Pixels> {
        const std::string name = std::string(cat ? "adultfemalecat" : "adultfemaledog") + ts2::scene::dashedGuid(family) + (option == 0 ? "ears" : "tail");
        return keptPicture(*cache, name, [&] {
            return lotLife_ ? drawPetPicture(lotLife_->addPetOptionSim(lot_, cat ? kCat : kLargeDog, family, option)) : std::nullopt;
        });
    };
}

std::optional<ts2::tga::Pixels> Game::drawPetPicture(const std::optional<LotLife::CollarPicturePet>& pet, unsigned side) {
    return pet ? drawCasPicture(pet->actor.age, pet->actor, pet->view, pet->pose, side) : std::nullopt;
}

std::optional<ts2::tga::Pixels> Game::drawCasPicture(std::uint32_t age, const ts2::scene::Actor& actor, const ts2::scene::PictureView& view,
                                                     const std::string& pose, unsigned side) {
    const auto send = [&] {
        for (const auto& s : actor.skinned) {
            renderer_.setInstance(lot_, s.instance);
        }
        for (const auto& h : actor.held) {
            renderer_.setInstance(lot_, h.instance);
        }
    };
    renderer_.addMaterials(lot_);
    renderer_.addMeshes(lot_);
    send();
    auto picture = app::drawPartPicture(lot_, renderer_, lotLife_->animations(), actor,
                                        pose.empty() ? ts2::scene::picturePose(ts2::scene::pictureAge(age)) : pose, view, side);
    // Taken out at once, so it never shows on the lot.
    lotLife_->removePictureSim(lot_, actor);
    send();
    release(lotLife_->objectMaterials().freeUnusedPictures(lot_));
    renderer_.show(lotShown());
    return picture;
}

std::optional<ts2::tga::Pixels> Game::drawObjectPicture(std::uint32_t guid, std::uint32_t named) {
    return lotLife_ ? drawPicture(lotLife_->addObjectPicture(lot_, guid, named)) : std::nullopt;
}

std::optional<ts2::tga::Pixels> Game::drawColourPicture(const std::string& model, const std::vector<std::pair<std::string, std::string>>& colours) {
    if (!lotLife_) {
        return std::nullopt;
    }
    std::vector<ts2::scenegraph::MaterialOverride> overrides;
    for (const auto& [material, subset] : colours) {
        overrides.push_back({material, ts2::scene::lower(subset)});
        for (const auto& follows : lotLife_->followingGroups(std::span(&model, 1), subset, material)) {
            overrides.push_back({ts2::sim::linkedMaterial(material, follows.group), follows.group});
        }
    }
    return drawPicture(lotLife_->addModelPicture(lot_, model, overrides));
}

std::optional<ts2::tga::Pixels> Game::drawAwningPicture(const std::string& cap) {
    return lotLife_ ? drawPicture(lotLife_->addAwningPicture(lot_, cap)) : std::nullopt;
}

std::optional<ts2::tga::Pixels> Game::drawDormerPicture(const std::string& model) {
    return lotLife_ ? drawPicture(lotLife_->addDormerPicture(lot_, model)) : std::nullopt;
}

std::optional<ts2::tga::Pixels> Game::drawPlatformPicture(std::int32_t key) {
    return lotLife_ ? drawPicture(lotLife_->addPlatformPicture(lot_, key)) : std::nullopt;
}

std::optional<ts2::tga::Pixels> Game::drawPicture(const std::optional<LotLife::ObjectPicture>& picture) {
    if (!picture) {
        return std::nullopt;
    }
    renderer_.addMaterials(lot_);
    renderer_.addMeshes(lot_);
    std::vector<std::uint8_t> visible(lot_.instances.size(), 0);
    for (const std::size_t instance : picture->instances) {
        renderer_.setInstance(lot_, instance);
        visible[instance] = 1;
    }
    for (const auto& [instance, joints] : picture->posed.joints) {
        renderer_.setJoints(instance, joints);
    }
    for (const auto& [instance, weights] : picture->posed.morphs) {
        renderer_.setMorphWeights(instance, weights);
    }
    renderer_.show(std::move(visible));
    const auto& view = picture->view;
    ts2::render::Camera camera;
    camera.eye = view.eye;
    camera.target = view.target;
    camera.up = view.up;
    camera.fovY = view.fovY;
    camera.nearPlane = view.nearPlane;
    camera.farPlane = view.farPlane;
    auto image = renderer_.drawInstancesToImage(camera, ts2::scene::kObjectPictureSize, ts2::scene::kObjectPictureSize, view.lighting, true);
    // Taken out at once, so it never shows on the lot.
    lotLife_->removeObjectPicture(lot_, *picture);
    for (const std::size_t instance : picture->instances) {
        renderer_.setInstance(lot_, instance);
    }
    renderer_.show(lotShown());
    if (!image) {
        return std::nullopt;
    }
    return ts2::tga::Pixels{image->width, image->height, std::move(image->rgba)};
}

std::optional<ts2::tga::Pixels> Game::drawSimView(const LotLife::AppearanceHairs& sim, const ts2::scene::AppearanceLook& look,
                                                  unsigned width, unsigned height, float turn) {
    if (!lotLife_) {
        return std::nullopt;
    }
    // Building the Sim is slow, so the same look reuses it. A new Sim's hair starts at rest.
    if (!appearanceShown_ || appearanceShown_->look != look) {
        dropAppearanceSim();
        auto built = lotLife_->addSimViewSim(lot_, sim, look);
        if (!built) {
            return std::nullopt;
        }
        appearanceShown_ = AppearanceShown{look, keepViewSim(std::move(*built))};
    }
    auto& shown = appearanceShown_->sim;
    shown.hair.seconds += std::exchange(shown.frame, 0);
    auto view = app::drawSimView(lot_, renderer_, lotLife_->animations(), shown.actor, ts2::scene::simViewPose(shown.actor.age), width, height,
                                 turn, shown.hair);
    renderer_.show(lotShown());
    return view;
}

void Game::answerChangeAppearance(bool ok) {
    if (lotLife_) {
        auto& world = lotLife_->simulation().world();
        if (const auto* asked = world.changeAppearanceAsked();
            ok && asked != nullptr && changeAppearance_.isOpen() && changeAppearanceSim_ == asked->asker) {
            lotLife_->wearAppearanceHairs(asked->asker, changeAppearance_.hairSlots(), changeAppearance_.hairTone());
            if (changeAppearance_.jewelryChanged()) {
                lotLife_->wearAppearanceJewelry(asked->asker, changeAppearance_.jewelry());
            }
            if (changeAppearance_.faceChanged() || changeAppearance_.jewelryChanged()) {
                lotLife_->wearAppearanceFace(asked->asker, changeAppearance_.faceFamilies(), changeAppearance_.faceTone());
            }
            portraitRedraw_ = asked->asker;
        }
        world.answerChangeAppearance(ok);
    }
    closeChangeAppearance();
}

void Game::closeChangeAppearance() {
    if (changeAppearance_.turning()) {
        pf::showCursor();
    }
    if (lotLife_ && pausedBeforeChangeAppearance_) {
        lotLife_->setPaused(*pausedBeforeChangeAppearance_);
    }
    pausedBeforeChangeAppearance_.reset();
    changeAppearanceSim_.reset();
    dropAppearanceSim();
    changeAppearance_.close(screen_);
}

// One that can't be drawn keeps its saved portrait.
void Game::drawHousehold(std::uint64_t now) {
    householdShown_ = true;
    householdDrawn_ = lotLife_->selectableSims();
    std::vector<app::Skewer::Member> members;
    std::mt19937 poseRandom(static_cast<unsigned>(now));
    for (const std::int16_t id : householdDrawn_) {
        auto portrait = drawSimPortrait(id, poseRandom);
        const auto data = lotLife_->personData(id);
        const auto person = [&](std::size_t index) { return index < data.size() ? data[index] : std::int16_t{0}; };
        constexpr std::size_t kSpecies = 0xBA, kSelectionFlags = 0x9E, kRoommateFlags = 0x54;
        const bool pet = person(kSpecies) != 0;
        const bool branch = pet || (person(kSelectionFlags) & 8) != 0 || (person(kRoommateFlags) & 0x800) != 0;
        members.push_back({id, portrait ? std::move(portrait) : lotLife_->portrait(id), branch, pet});
    }
    const auto order = ts2::sim::selectionOrder(lotLife_->simulation().world(), lotLife_->simulation().code());
    const auto place = [&](std::int16_t sim) { return std::ranges::find(order, sim) - order.begin(); };
    std::stable_sort(members.begin(), members.end(), [&](const auto& a, const auto& b) { return place(a.sim) < place(b.sim); });
    renderer_.show(lotShown());
    lotUi_.showHousehold(std::move(members));
    ts2::diag::step("household portraits drawn");
}

// Draws a Sim's portrait again once its new look is worn and on the GPU.
void Game::redrawPortrait(std::uint64_t now) {
    const auto* sim = lotLife_->simulation().world().find(*portraitRedraw_);
    if (sim != nullptr && lotLife_->lookPending(*sim)) {
        return;
    }
    const std::int16_t id = *portraitRedraw_;
    const bool fromData = std::exchange(portraitFromData_, false);
    portraitRedraw_.reset();
    if (std::ranges::find(householdDrawn_, id) == householdDrawn_.end()) {
        lotUi_.askPortrait(lotLife_->neighborId(id));
        return;
    }
    std::mt19937 poseRandom(static_cast<unsigned>(now));
    if (auto portrait = drawSimPortrait(id, poseRandom, fromData)) {
        lotUi_.setPortrait(id, *portrait);
    }
    renderer_.show(lotShown());
}

std::optional<ts2::tga::Pixels> Game::portraitToSave(std::int16_t neighbor, bool hateLetter) {
    std::mt19937 poseRandom(static_cast<unsigned>(ts2::platform::ticksNs()));
    std::optional<ts2::tga::Pixels> portrait;
    if (const auto actor = lotLife_->addFamilyPictureSim(lot_, neighbor, ts2::scene::Transform{})) {
        portrait = drawPictureSimPortrait(*actor, poseRandom, hateLetter);
    }
    renderer_.show(lotShown());
    return portrait && app::showsSim(*portrait) ? portrait : std::nullopt;
}

// A Sim's portrait in its everyday outfit. A Sim wearing another is drawn as a copy.
std::optional<ts2::tga::Pixels> Game::drawSimPortrait(std::int16_t sim, std::mt19937& random, bool fromData) {
    const auto actor = lotLife_->addEverydaySim(lot_, sim, fromData);
    if (actor) {
        return drawPictureSimPortrait(*actor, random);
    }
    // Sale colours stay out of the portrait. A hidden Sim keeps its colour, so it still comes out empty.
    std::vector<std::size_t> saleColored;
    for (const auto& shown : lot_.actors) {
        if (sim == 0 || shown.object != static_cast<std::uint32_t>(sim)) {
            continue;
        }
        for (const auto& part : shown.skinned) {
            if (part.instance < lot_.instances.size() && (lot_.instances[part.instance].whiteAmbient || lot_.instances[part.instance].shapeSolid)) {
                saleColored.push_back(part.instance);
                renderer_.setShapeColor(part.instance, std::nullopt);
            }
        }
    }
    auto portrait = app::drawPortrait(lot_, renderer_, lotLife_->animations(), static_cast<std::uint32_t>(sim), random);
    for (const std::size_t instance : saleColored) {
        renderer_.setShapeColor(instance, lot_.instances[instance].shapeColor);
    }
    // A Sim off the lot, or one whose model isn't on the lot yet, comes out empty and is drawn as a copy.
    if (!portrait || !app::showsSim(*portrait)) {
        if (const auto copy = lotLife_->addFamilyPictureSim(lot_, lotLife_->neighborId(sim), ts2::scene::Transform{})) {
            return drawPictureSimPortrait(*copy, random);
        }
    }
    return portrait;
}

std::optional<ts2::tga::Pixels> Game::drawPictureSimPortrait(const ts2::scene::Actor& actor, std::mt19937& random, bool hateLetter) {
    const auto send = [&] {
        for (const auto& s : actor.skinned) {
            renderer_.setInstance(lot_, s.instance);
        }
        for (const auto& h : actor.held) {
            renderer_.setInstance(lot_, h.instance);
        }
    };
    // Taken out at once, also when drawing fails.
    std::optional<ts2::tga::Pixels> portrait;
    try {
        renderer_.addMaterials(lot_);
        renderer_.addMeshes(lot_);
        send();
        portrait = app::drawPortrait(lot_, renderer_, lotLife_->animations(), actor, random, hateLetter);
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("a Sim's portrait can't be drawn: ") + ex.what());
    }
    lotLife_->removePictureSim(lot_, actor);
    send();
    return portrait;
}

// Draws one missing neighbor portrait a frame, from its Sim on the lot or its character file.
void Game::drawNeighborPortrait(std::uint64_t now) {
    auto& world = lotLife_->simulation().world();
    const std::vector<std::int16_t> wanted = lotUi_.portraitsWanted();
    for (const std::int16_t neighbor : wanted) {
        const auto* sim = world.nextAfter(0, [&](const ts2::sim::SimObject& o) { return o.isPerson() && world.neighborIdOf(o) == neighbor; });
        if (sim == nullptr) {
            const auto actor = lotLife_->addFamilyPictureSim(lot_, neighbor, ts2::scene::Transform{});
            std::mt19937 poseRandom(static_cast<unsigned>(now));
            lotUi_.setDrawnPortrait(neighbor, actor ? drawPictureSimPortrait(*actor, poseRandom) : std::nullopt);
            renderer_.show(lotShown());
            return;
        }
        const auto id = static_cast<std::uint32_t>(sim->id);
        if (std::none_of(lot_.actors.begin(), lot_.actors.end(), [&](const ts2::scene::Actor& a) { return a.object == id; })) {
            continue;
        }
        std::mt19937 poseRandom(static_cast<unsigned>(now));
        lotUi_.setDrawnPortrait(neighbor, drawSimPortrait(sim->id, poseRandom));
        renderer_.show(lotShown());
        return;
    }
}

} // namespace app
