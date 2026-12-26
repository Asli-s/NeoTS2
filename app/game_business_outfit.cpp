#include "game.hpp"

#include "formats/propset.hpp"
#include "game_shared.hpp"
#include "portraits.hpp"
#include "scene/business_outfit.hpp"
#include "scene/cas_picture.hpp"
#include "scene/portrait.hpp"

#include <memory>
#include <utility>

namespace app {

namespace {

constexpr std::size_t kCurrentOutfit = 0x08, kBusinessOutfit = 0x69;

} // namespace

void Game::updateBusinessOutfit() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.businessOutfitAsked();
    if (asked == nullptr) {
        closeBusinessOutfit();
        return;
    }
    if (businessOutfit_.window.isOpen() && businessOutfit_.sim == asked->asker) {
        businessOutfit_.window.update(screen_, businessOutfit_.shown && tickViewSim(businessOutfit_.shown->sim));
        return;
    }
    closeBusinessOutfit();
    const std::int16_t asker = asked->asker;
    const auto* person = world.find(asker);
    auto sim = std::make_shared<LotLife::AppearanceHairs>(lotLife_->appearanceHairs(asker));
    if (person == nullptr || person->personData.size() <= kBusinessOutfit || sim->data.lists.empty()) {
        ts2::diag::warnOnce("Plan Business Outfit: a Sim whose own outfits can't be read keeps its outfit");
        world.answerBusinessOutfit(false);
        return;
    }
    // The window offers hidden hairs and clothes too, such as careers' uniforms.
    constexpr std::uint32_t kLeftOut = 0x20;
    sim->leftOutFlags = kLeftOut;

    const std::uint32_t wearing = ts2::sim::SimObject::OutfitChange{person->personData[kCurrentOutfit], std::nullopt}.categoryFlag();
    const auto readOutfit = [](const ts2::content::LotOutfit& outfit) { return ts2::scene::readAgeData(outfit.properties, outfit.references); };
    std::optional<ts2::scene::AgeData> worn;
    if (const auto own = world.lotOutfits().find(static_cast<std::uint32_t>(std::int32_t{person->personData[kBusinessOutfit]}));
        own != world.lotOutfits().end()) {
        worn = readOutfit(own->second);
    }

    app::BusinessOutfitDialog::Source source;
    source.start = ts2::scene::businessOutfitStart(sim->data, wearing, worn ? &*worn : nullptr);
    source.clothes.pieces = [this, sim](std::uint32_t category, std::uint32_t part) { return lotLife_->clothingPieces(*sim, part, category); };
    source.clothes.pictureOf = clothingPictures(sim->age, sim->gender);
    source.clothes.product = [this](const auto& piece) { return lotLife_->pieceMark(piece); };
    constexpr std::uint32_t kSeasons = 0x80;
    source.clothes.seasons = (installedPacks_ & kSeasons) != 0;
    source.clothes.deletable = [this](const auto& piece) { return lotLife_->downloadedPart(piece); };
    source.hairs.hairsOf = [this, sim](const std::string& tone, bool onlyTone, std::uint32_t category) {
        return lotLife_->appearanceHairs(*sim, tone, onlyTone, category);
    };
    source.hairs.pictureOf = [this, sim](const auto& hair) { return drawHairPicture(sim->age, sim->gender, hair); };
    source.hairs.product = source.clothes.product;
    source.hairs.toneOf = [this](const auto& hair) { return lotLife_->hairTone(hair); };
    source.hairs.outfitHair = [this, sim](const auto& hair, std::uint32_t category, const std::string& tone, bool customTones) {
        return lotLife_->outfitHair(*sim, hair, category, tone, customTones);
    };
    constexpr std::uint32_t kElder = 0x10;
    source.hairs.elder = (sim->age & kElder) != 0;
    source.hairs.deletable = source.clothes.deletable;
    source.wearHairs = [this](ts2::scene::AgeData& data, const ts2::scene::HairSlots& slots, const std::string& tone) {
        ts2::scene::wearHairs(data, lotLife_->outfitCatalog().get(), slots, tone);
    };
    source.wearPiece = [this, sim](ts2::scene::AgeData& data, const auto& piece, std::uint32_t category, std::uint32_t part) {
        ts2::scene::wearPiece(data.lists, piece, category, part, sim->age, sim->gender, lotLife_->clothing());
    };
    source.saved = [this, sim, readOutfit] {
        std::vector<app::BusinessOutfitDialog::Saved> saved;
        for (const auto& [number, outfit] : lotLife_->simulation().world().lotOutfits()) {
            if (ts2::scene::businessOutfitSuits(outfit, sim->age, sim->gender, sim->species)) {
                saved.push_back({number, readOutfit(outfit)});
            }
        }
        return saved;
    };
    source.anySaved = [this] { return !lotLife_->simulation().world().lotOutfits().empty(); };
    source.savedPicture = [this, sim](const auto& saved) -> std::optional<ts2::tga::Pixels> {
        const auto view = lotLife_->wholeSimPictureView(sim->age);
        const auto actor = view ? lotLife_->addPlanOutfitSim(lot_, *sim, ts2::scene::wornOutfit(saved.data, ts2::scene::kWorkOutfit)) : std::nullopt;
        return actor ? drawCasPicture(sim->age, *actor, *view) : std::nullopt;
    };
    source.add = [this](const ts2::scene::AgeData& planned) {
        return lotLife_->simulation().world().addLotOutfit(ts2::scene::businessOutfit(planned));
    };
    source.remove = [this](std::uint32_t number) { lotLife_->simulation().world().removeLotOutfit(number); };
    source.simView = [this, sim](const auto& outfit, unsigned width, unsigned height, float turn, float zoom) {
        return drawBusinessOutfitView(*sim, outfit, width, height, turn, zoom);
    };

    if (!businessOutfit_.window.open(screen_, uiWidth_, uiHeight_, std::move(source))) {
        ts2::diag::warnOnce("Plan Business Outfit: its UI script is missing, the outfit is left as it is");
        world.answerBusinessOutfit(false);
        return;
    }
    businessOutfit_.sim = asker;
    endCameraDrag();
    businessOutfit_.pausedBefore = lotLife_->paused();
    lotLife_->setPaused(true);
}

void Game::answerBusinessOutfit(bool ok) {
    if (lotLife_) {
        auto& world = lotLife_->simulation().world();
        const auto* asked = world.businessOutfitAsked();
        const std::uint32_t number = businessOutfit_.window.chosen();
        if (ok && number != 0 && asked != nullptr && businessOutfit_.sim == asked->asker) {
            if (auto* sim = world.find(asked->asker); sim != nullptr && sim->personData.size() > kBusinessOutfit) {
                sim->personData[kBusinessOutfit] = static_cast<std::int16_t>(number);
            }
        }
        world.answerBusinessOutfit(ok);
    }
    closeBusinessOutfit();
}

void Game::closeBusinessOutfit() {
    if (businessOutfit_.window.turning()) {
        ts2::platform::showCursor();
    }
    if (lotLife_ && businessOutfit_.pausedBefore) {
        lotLife_->setPaused(*businessOutfit_.pausedBefore);
    }
    businessOutfit_.pausedBefore.reset();
    businessOutfit_.sim.reset();
    dropBusinessOutfitSim();
    businessOutfit_.window.close(screen_);
}

void Game::dropBusinessOutfitSim() {
    if (businessOutfit_.shown) {
        dropViewSim(businessOutfit_.shown->sim);
    }
    businessOutfit_.shown.reset();
}

std::optional<ts2::tga::Pixels> Game::drawBusinessOutfitView(const LotLife::AppearanceHairs& sim,
                                                             const std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>& outfit,
                                                             unsigned width, unsigned height, float turn, float zoom) {
    if (!lotLife_) {
        return std::nullopt;
    }
    auto& kept = businessOutfit_.shown;
    if (!kept || kept->outfit != outfit) {
        dropBusinessOutfitSim();
        auto built = lotLife_->addPlanOutfitSim(lot_, sim, outfit);
        if (!built) {
            return std::nullopt;
        }
        kept = PlanOutfitShown{outfit, keepViewSim(std::move(*built))};
    }
    auto& shown = kept->sim;
    shown.hair.seconds += std::exchange(shown.frame, 0);
    auto view = app::drawOutfitView(lot_, renderer_, lotLife_->animations(), shown.actor, ts2::scene::simViewPose(shown.actor.age), width,
                                    height, turn, shown.hair, zoom);
    renderer_.show(lotShown());
    return view;
}

} // namespace app
