#include "game.hpp"
#include "lot_life.hpp"
#include "names.hpp"

#include "content/ui_text.hpp"
#include "diag/log.hpp"
#include "sim/spellbook.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace app {

namespace {

// The witch token of a neighbor, null when they are no witch.
ts2::sim::InventoryToken* witchToken(ts2::sim::World& world, std::int16_t neighbor) {
    const auto* inventory = world.inventory(ts2::sim::InventoryKind::Neighbor, neighbor);
    if (inventory == nullptr) {
        return nullptr;
    }
    for (const auto* tokens : {&inventory->singular, &inventory->counted}) {
        for (const auto& token : *tokens) {
            if (token && token->guid == ts2::sim::spellbook::kWitchToken) {
                return token.get();
            }
        }
    }
    return nullptr;
}

} // namespace

SpellbookDialog::Contents Game::spellbookContents(const ts2::sim::InventoryToken& witch, std::int16_t asker, std::int16_t neighbor) {
    namespace book = ts2::sim::spellbook;
    constexpr std::uint32_t kGlobalCode = 0x7FD46CD0, kMeterObject = 0xF4B346E3;
    // The alignment an emblem changes at, and the range where the bar shows its neutral picture.
    constexpr std::uint16_t kWitchTuning = 0x140, kMeterTuning = 0x1003;
    constexpr std::size_t kGoodFrom = 0x11, kEvilUpTo = 0x12, kBalancedUpTo = 4, kBalancedFrom = 5;
    auto& simulation = lotLife_->simulation();
    const auto constants = [&](std::uint32_t guid, std::uint16_t instance) {
        const auto* type = simulation.code().objectType(guid);
        return type != nullptr ? simulation.code().constants(type->group, instance) : nullptr;
    };
    const auto at = [](const std::vector<std::int16_t>* list, std::size_t i) { return list != nullptr && i < list->size() ? (*list)[i] : std::int16_t{0}; };

    SpellbookDialog::Contents out;
    out.neighbor = neighbor;
    if (const auto name = lotLife_->neighborName(neighbor)) {
        out.name = fullName(name->first, name->last);
    }
    out.skill = book::skill(witch);
    const std::int16_t alignment = book::alignment(witch);
    out.alignment = alignment;
    const auto* emblems = simulation.code().constants(kGlobalCode, kWitchTuning);
    out.side = alignment <= at(emblems, kEvilUpTo)  ? SpellbookDialog::Side::Evil
               : alignment >= at(emblems, kGoodFrom) ? SpellbookDialog::Side::Good
                                                     : SpellbookDialog::Side::Neutral;
    const auto* meter = constants(kMeterObject, kMeterTuning);
    out.balanced = alignment <= at(meter, kBalancedUpTo) && alignment >= at(meter, kBalancedFrom);

    book::Source source;
    source.constants = constants;
    source.ask = [&](std::uint32_t guid, const std::string& tree, std::int16_t first) { return simulation.askTypeTree(asker, guid, tree, first); };
    const auto entries = [&](const std::vector<book::Entry>& known) {
        std::vector<SpellbookDialog::Entry> list;
        for (const auto& entry : known) {
            auto& shown = list.emplace_back(SpellbookDialog::Entry{lotLife_->objectName(entry.guid), lotLife_->objectDescription(entry.guid), entry.fresh, {}});
            for (const auto& reagent : entry.reagents) {
                shown.reagents.push_back({reagent.guid, lotLife_->objectName(reagent.guid), reagent.count});
            }
        }
        return list;
    };
    const auto known = book::read(witch, source);
    out.tabs = {entries(known.neutral), entries(known.good), entries(known.evil), entries(known.craftables)};
    return out;
}

void Game::updateSpellbook() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.spellbookAsked();
    if (asked == nullptr) {
        closeSpellbook();
        return;
    }
    if (spellbook_.isOpen()) {
        spellbook_.updatePictures(
            screen_, [&](std::int16_t neighbor) { return lotUi_.phoneBookPicture(*lotLife_, neighbor); },
            [&](std::uint32_t guid, std::uint32_t side) { return lotUi_.objectPicture(*lotLife_, guid, side); });
        return;
    }
    if (dialogOpen()) {
        return;
    }
    const auto request = *asked;
    const auto* witch = witchToken(world, request.neighbor);
    if (witch != nullptr && spellbook_.open(screen_, uiWidth_, uiHeight_, spellbookContents(*witch, request.asker, request.neighbor))) {
        endCameraDrag();
        pausedBeforeSpellbook_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("spell book: the Sim is no witch or the window's UI script is missing");
        world.answerSpellbook(true);
    }
}

bool Game::spellbookEvent(int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (const auto clicked = clickAt(x, y); clicked && spellbook_.clicked(screen_, *clicked)) {
        auto& world = lotLife_->simulation().world();
        if (const auto* asked = world.spellbookAsked()) {
            if (auto* witch = witchToken(world, asked->neighbor)) {
                ts2::sim::spellbook::markShown(*witch);
            }
        }
        world.answerSpellbook(true);
        closeSpellbook();
    }
    return true;
}

void Game::closeSpellbook() {
    if (!spellbook_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforeSpellbook_) {
        lotLife_->setPaused(*pausedBeforeSpellbook_);
    }
    pausedBeforeSpellbook_.reset();
    spellbook_.close(screen_);
}

} // namespace app
