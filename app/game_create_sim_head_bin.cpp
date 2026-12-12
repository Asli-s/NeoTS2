#include "game.hpp"

#include <cstdio>
#include <memory>
#include <tuple>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kLookChanged = 1, kHairChanged = 8;
constexpr std::uint32_t kAdult = 0x08, kYoungAdult = 0x40;

} // namespace

// A young adult is offered the adults' heads, as the catalog offers it the adults' parts.
void Game::showCreateSimHeadBin() {
    if (!lotLife_ || !createSim_ || !createSim_->editing) {
        return;
    }
    const auto& look = createSim_->editing->now.look;
    auto key = std::make_tuple(look.age(), look.gender(), look.skin());
    const bool listsChanged = createSim_->headsFor != key;
    CreateSimHeadBin::Source source;
    if (listsChanged) {
        createSim_->headsFor = std::move(key);
        createSim_->heads = lotLife_->headBinTemplates(look.age() == kYoungAdult ? kAdult : look.age(), look.gender(), look.skin());
        for (const auto& t : createSim_->heads) {
            char name[16];
            std::snprintf(name, sizeof name, "%08x", static_cast<unsigned>(t.ageData.group));
            source.heads.push_back(name);
            source.downloaded.push_back(t.downloaded);
        }
        source.pictureOf = [this](std::size_t i) -> std::optional<ts2::tga::Pixels> {
            if (!lotLife_ || !createSim_ || !createSim_->editing || i >= createSim_->heads.size()) {
                return std::nullopt;
            }
            const auto head = ts2::scene::readSimHead(createSim_->heads[i]);
            if (!head) {
                return std::nullopt;
            }
            auto sim = createSim_->editing->now.look;
            const auto& catalog = lotLife_->outfitCatalog().get();
            sim.useHead(*head, catalog);
            return drawHeadPicture(sim.age(), sim.look(catalog));
        };
        source.worn = [this] {
            return createSim_ && createSim_->editing ? createSim_->editing->now.look.headName() : std::string();
        };
    }
    createSim_->window.headBin().setSim(screen_, std::move(source), listsChanged);
}

void Game::editCreateSimHead(std::size_t i) {
    if (!lotLife_ || !createSim_ || !createSim_->editing || i >= createSim_->heads.size()) {
        return;
    }
    const auto head = ts2::scene::readSimHead(createSim_->heads[i]);
    if (!head) {
        return;
    }
    auto& editing = *createSim_->editing;
    if (editing.now.look.useHead(*head, lotLife_->outfitCatalog().get())) {
        editing.history.push(editing.now, kLookChanged | kHairChanged);
        redrawCreateSimSim(kLookChanged | kHairChanged);
        createSim_->events.raise(ts2::sim::CreateSimEvent::UsedHeadBin, editing.sim.object);
    }
}

} // namespace app
