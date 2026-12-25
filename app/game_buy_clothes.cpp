#include "game.hpp"

#include "game_shared.hpp"
#include "portraits.hpp"
#include "scene/portrait.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <span>
#include <utility>

namespace app {

void Game::updateBuyClothes() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.buyClothesAsked();
    if (asked == nullptr) {
        closeBuyClothes();
        return;
    }
    if (shopWindow().isOpen() && buyClothes_.sim == asked->asker) {
        shopWindow().update(screen_, buyClothes_.shown && tickViewSim(buyClothes_.shown->sim));
        return;
    }
    closeBuyClothes();
    const std::int16_t asker = asked->asker;
    const bool opened = asked->collars   ? buyClothes_.collars.open(screen_, uiWidth_, uiHeight_, buyCollarSource(*asked))
                        : asked->jewelry ? buyClothes_.jewelry.open(screen_, uiWidth_, uiHeight_, buyJewelrySource(*asked))
                                         : buyClothes_.window.open(screen_, uiWidth_, uiHeight_, buyClothesSource(*asked));
    if (!opened) {
        ts2::diag::warnOnce("A shop window's UI script is missing, nothing is bought");
        world.answerBuyClothes(std::nullopt);
        return;
    }
    buyClothes_.sim = asker;
    endCameraDrag();
    buyClothes_.pausedBefore = lotLife_->paused();
    lotLife_->setPaused(true);
}

namespace {

constexpr std::size_t kNeighborhoodTypeGlobal = 0x36;

std::int16_t neighborhoodType(std::span<const std::int16_t> globals) {
    return globals.size() > kNeighborhoodTypeGlobal ? globals[kNeighborhoodTypeGlobal] : std::int16_t{0};
}

} // namespace

ShopDialog& Game::shopWindow() {
    if (buyClothes_.jewelry.isOpen()) {
        return buyClothes_.jewelry;
    }
    if (buyClothes_.collars.isOpen()) {
        return buyClothes_.collars;
    }
    return buyClothes_.window;
}

// What all three windows are told. The pictures are set apart.
ShopDialog::Goods Game::shopGoods(const ts2::sim::World::BuyClothesRequest& asked, const LotLife::AppearanceHairs& buyer) {
    ShopDialog::Goods goods;
    goods.age = buyer.age;
    goods.gender = buyer.gender;
    goods.price = asked.choice.price;
    goods.funds = lotLife_->funds();
    if (asked.shop) {
        goods.stock = asked.stock;
        goods.mostStock = asked.mostStock;
    }
    goods.cart = asked.cart;
    goods.owned = [this, family = buyer.family](const ShopDialog::Piece& piece) {
        return lotLife_->simulation().world().familyWardrobeHas(family, piece);
    };
    goods.downloaded = [this](const ShopDialog::Piece& piece) { return lotLife_->downloadedPart(piece); };
    goods.product = [this](const ShopDialog::Piece& piece) { return lotLife_->pieceProduct(piece); };
    return goods;
}

BuyJewelryDialog::Source Game::buyJewelrySource(const ts2::sim::World::BuyClothesRequest& asked) {
    using Piece = ShopDialog::Piece;
    const auto buyer = std::make_shared<const LotLife::AppearanceHairs>(lotLife_->appearanceHairs(asked.asker));
    BuyJewelryDialog::Source source;
    source.goods = shopGoods(asked, *buyer);
    for (auto& j : lotLife_->shopJewelry(neighborhoodType(lotLife_->simulation().globals()))) {
        source.jewelry.push_back({j.piece, j.age, j.gender, j.bin, std::move(j.family)});
    }
    // Each piece shows on the first age and gender it is for, as clothes do.
    using Pictures = std::function<std::optional<ts2::tga::Pixels>(const OverlayRows::Choice&, const std::string&)>;
    source.goods.pictureOf = [this, jewelry = source.jewelry,
                              kinds = std::make_shared<std::map<std::pair<std::uint32_t, std::uint32_t>, Pictures>>()](
                                 const Piece& piece) -> std::optional<ts2::tga::Pixels> {
        constexpr std::uint32_t kJewelry = 8;
        const auto sim = lotLife_->shopPictureSim(piece);
        const auto found = std::ranges::find(jewelry, piece, &BuyJewelryDialog::Jewelry::piece);
        if (!sim || found == jewelry.end()) {
            return std::nullopt;
        }
        auto& pictures = (*kinds)[*sim];
        if (!pictures) {
            pictures = overlayPictures(sim->first, sim->second);
        }
        OverlayRows::Choice choice;
        choice.family = found->family;
        choice.subtype = kJewelry;
        choice.bin = found->bin;
        return pictures(choice, {});
    };
    source.simView = [this, buyer](std::uint32_t age, std::uint32_t gender, const std::vector<std::string>& families, std::uint32_t category,
                                   unsigned width, unsigned height, float turn) {
        constexpr std::uint32_t kEveryday = 1;
        auto hair = lotLife_->shopViewHair(*buyer, age, gender, category);
        if (!hair) {
            hair = lotLife_->shopViewHair(*buyer, age, gender, kEveryday);
        }
        return drawShopView({age, gender, lotLife_->shopViewOutfit(*buyer, age, gender, category), hair, families}, width, height, turn);
    };
    return source;
}

// Collars a gift code still locks aren't for sale.
BuyCollarDialog::Source Game::buyCollarSource(const ts2::sim::World::BuyClothesRequest& asked) {
    using Piece = ShopDialog::Piece;
    BuyCollarDialog::Source source;
    source.goods = shopGoods(asked, lotLife_->appearanceHairs(asked.asker));
    const auto locked = [&](const LotLife::ShopCollar& collar) {
        return std::ranges::any_of(giftRewards().states(), [&](const auto& state) {
            return !state.unlocked && (std::ranges::find(state.reward.families, collar.family) != state.reward.families.end() ||
                                       std::ranges::any_of(state.reward.parts, [&](const ts2::dbpf::ResourceKey& k) {
                                           return Piece{k.type, k.group, k.instance, k.instanceHigh} == collar.piece;
                                       }));
        });
    };
    for (const auto& collar : lotLife_->shopCollars()) {
        if (!locked(collar)) {
            source.collars.push_back({collar.piece, collar.species});
        }
    }
    source.goods.pictureOf = collarPictures();
    source.bigPicture = [this](const Piece& piece, unsigned side) { return drawCollarPicture(piece, side); };
    return source;
}

BuyClothesDialog::Source Game::buyClothesSource(const ts2::sim::World::BuyClothesRequest& asked) {
    using Piece = ts2::scenegraph::Link;
    // The original sells only the three everyday outfits as tops and bottoms too. NeoTS2 sells them for
    // every category custom content has both for.
    constexpr std::int16_t kEveryday = 0, kSecondEveryday = 9, kThirdEveryday = 10;
    constexpr std::int16_t kUniversity = 2;
    const auto buyer = std::make_shared<const LotLife::AppearanceHairs>(lotLife_->appearanceHairs(asked.asker));
    const std::int16_t outfit = asked.choice.outfit;
    const std::uint32_t category = asked.choice.category;

    BuyClothesDialog::Source source;
    source.goods = shopGoods(asked, *buyer);
    source.sewing = asked.sewing;
    source.tryOn = asked.tryOn;
    source.everyday = !asked.sewing && (outfit == kEveryday || outfit == kSecondEveryday || outfit == kThirdEveryday);
    source.college = !asked.sewing && !asked.tryOn && neighborhoodType(lotLife_->simulation().globals()) == kUniversity;
    if (!asked.shop && !asked.sewing && !asked.tryOn) {
        source.makesOutfits = [this, buyer, category](const std::vector<Piece>& cart) {
            return lotLife_->cartMakesOutfits(buyer->family, category, cart);
        };
    }
    source.rack = [this, buyer, category, tryOn = asked.tryOn](std::uint32_t age, std::uint32_t gender) {
        if (tryOn) {
            return BuyClothesDialog::Rack{lotLife_->shopRack(*buyer, category, true), {}};
        }
        auto clothes = lotLife_->shopClothes(age, gender, buyer->species, category);
        return BuyClothesDialog::Rack{std::move(clothes.rack), std::move(clothes.starting)};
    };
    using Pictures = std::function<std::optional<ts2::tga::Pixels>(const Piece&)>;
    source.goods.pictureOf = [this, kinds = std::make_shared<std::map<std::pair<std::uint32_t, std::uint32_t>, Pictures>>()](
                           const Piece& piece) -> std::optional<ts2::tga::Pixels> {
        const auto sim = lotLife_->shopPictureSim(piece);
        if (!sim) {
            return std::nullopt;
        }
        auto& pictures = (*kinds)[*sim];
        if (!pictures) {
            pictures = clothingPictures(sim->first, sim->second);
        }
        return pictures(piece);
    };
    // The figure has the buyer's swimwear hair in the shop, and the everyday hair while sewing.
    constexpr std::uint32_t kEverydayHair = 0x01, kSwimwearHair = 0x08;
    const std::uint32_t hairCategory = asked.sewing ? kEverydayHair : kSwimwearHair;
    source.simView = [this, buyer, hairCategory](std::uint32_t age, std::uint32_t gender, const std::vector<Piece>& worn, unsigned width,
                                                 unsigned height, float turn) {
        return drawShopView({age, gender, worn, lotLife_->shopViewHair(*buyer, age, gender, hairCategory), {}}, width, height, turn);
    };
    return source;
}

void Game::answerBuyClothes(bool ok) {
    if (lotLife_) {
        auto& world = lotLife_->simulation().world();
        const auto* asked = world.buyClothesAsked();
        const bool own = ok && asked != nullptr && buyClothes_.sim == asked->asker;
        const auto answer = own ? shopWindow().answer() : std::nullopt;
        if (answer && asked->tryOn) {
            lotLife_->wearTryOnOutfit(asked->asker, asked->choice.category, *answer);
        }
        world.answerBuyClothes(answer);
    }
    closeBuyClothes();
}

void Game::closeBuyClothes() {
    if (shopWindow().turning()) {
        ts2::platform::showCursor();
    }
    if (lotLife_ && buyClothes_.pausedBefore) {
        lotLife_->setPaused(*buyClothes_.pausedBefore);
    }
    buyClothes_.pausedBefore.reset();
    buyClothes_.sim.reset();
    dropBuyClothesSim();
    shopWindow().close(screen_);
}

void Game::dropBuyClothesSim() {
    if (buyClothes_.shown) {
        dropViewSim(buyClothes_.shown->sim);
    }
    buyClothes_.shown.reset();
}

std::optional<ts2::tga::Pixels> Game::drawShopView(ShopFigure figure, unsigned width, unsigned height, float turn) {
    if (!lotLife_) {
        return std::nullopt;
    }
    // Building the figure is slow, so a turn reuses it.
    auto& kept = buyClothes_.shown;
    if (!kept || kept->figure != figure) {
        dropBuyClothesSim();
        auto built = lotLife_->addShopViewSim(lot_, figure.age, figure.gender, figure.worn, figure.hair, figure.families);
        if (!built) {
            return std::nullopt;
        }
        kept = BuyClothesShown{std::move(figure), keepViewSim(std::move(*built))};
    }
    auto& shown = kept->sim;
    shown.hair.seconds += std::exchange(shown.frame, 0);
    auto view = app::drawOutfitView(lot_, renderer_, lotLife_->animations(), shown.actor, ts2::scene::simViewPose(shown.actor.age), width,
                                    height, turn, shown.hair);
    renderer_.show(lotShown());
    return view;
}

} // namespace app
