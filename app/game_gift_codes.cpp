#include "game.hpp"
#include "game_shared.hpp"

#include "content/gift_codes.hpp"

#include <cstdint>
#include <random>

namespace app {

ts2::content::GiftRewards& Game::giftRewards() {
    if (!giftRewards_) {
        giftRewards_ = ts2::content::readGiftRewards(install_, options_.user, options_.lock != nullptr);
    }
    return *giftRewards_;
}

void Game::giveGiftRewards() {
    lotLife_->simulation().world().setGiftRewards(
        {[this] {
             return giftRewards().unlockRandom([](std::uint32_t count) {
                 std::random_device seed;
                 return std::uniform_int_distribution<std::uint32_t>(0, count - 1)(seed);
             });
         },
         [this] { return giftRewards().lockedCount(); }});
}

void Game::updateGiftCodes(std::uint64_t ms) {
    const bool lot = lotUi_.gameOptions().takeGiftCodes(), hood = hoodUi_.gameOptions().takeGiftCodes(),
               createSim = createSimOptions_.gameOptions().takeGiftCodes();
    if ((lot || hood || createSim) && !giftCodes_.isOpen()) {
        giftCodes_.open(screen_, uiWidth_, uiHeight_, giftRewards());
    }
    giftCodes_.tick(screen_, ms);
}

bool Game::giftCodesEvent(const ts2::platform::Event& e) {
    if (!giftCodes_.isOpen() || quitBox_.isOpen()) {
        return false;
    }
    const auto [x, y] = mouseOnUi();
    return giftCodes_.event(screen_, e, x, y);
}

} // namespace app
