#include "game.hpp"
#include "lot_life.hpp"

#include "diag/log.hpp"
#include "sim/sim_groups.hpp"

#include <algorithm>
#include <optional>
#include <set>
#include <utility>

namespace app {

namespace {

// Whether a Sim knows everybody's number, as those with the headmaster's phone book do.
bool knowsAllNumbers(ts2::sim::World& world, std::int16_t neighbor) {
    constexpr std::uint32_t kPerksTable = 1;
    const auto& tables = world.neighborDataTables(neighbor);
    const auto table = tables.find(kPerksTable);
    if (table == tables.end()) {
        return false;
    }
    const auto value = table->second.values.find(ts2::sim::DataValue::ofString("Head For Numbers"));
    return value != table->second.values.end() && value->second.b;
}

} // namespace

// The Sims a group window can show: the asker, those they know and the members of their groups.
std::optional<GroupDialog::Setup> Game::groupSetup(const ts2::sim::SimGroups& groups) {
    constexpr std::uint32_t kGroupText = 0x7F96C284, kGroupTable = 0x00D50000, kOtherText = 0x7FA7DC7C;      // text ids, leakcheck: ok
    constexpr std::uint32_t kYesText = 0x008E0003, kNoText = 0x008E0004, kOkText = 0x008E0001;  // string ids, leakcheck: ok
    constexpr int kKnown = 0x8000;  // relationship flag
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.groupsAsked();
    const auto* asker = asked != nullptr ? world.find(asked->asker) : nullptr;
    const std::int16_t self = asker != nullptr ? world.neighborIdOf(*asker) : std::int16_t{0};
    if (self == 0) {
        return std::nullopt;
    }
    const auto sim = [&](std::int16_t neighbor, bool known) {
        GroupDialog::Sim s;
        s.neighbor = neighbor;
        s.guid = world.neighbor(neighbor)->guid;
        if (const auto name = lotLife_->neighborName(neighbor)) {
            s.first = name->first;
            s.last = name->last;
        }
        s.playable = ts2::sim::playableNeighbor(world, neighbor);
        s.known = known;
        return s;
    };
    GroupDialog::Setup setup;
    setup.picks = asked->picks;
    setup.limit = asked->limit;
    setup.asker = sim(self, true);
    std::set<std::int16_t> known;
    if (knowsAllNumbers(world, self)) {
        for (const auto& [neighbor, saved] : world.savedNeighborhood()->neighbors) {
            known.insert(neighbor);
        }
    } else {
        for (const auto& r : lotLife_->relationships(asked->asker)) {
            if ((r.flags & kKnown) != 0) {
                known.insert(r.neighbor);
            }
        }
    }
    std::set<std::int16_t> shown = known;
    for (const auto& name : groups.namesWith(setup.asker.guid)) {
        for (const std::int32_t guid : *groups.members(name)) {
            shown.insert(world.neighborIdWithGuid(static_cast<std::uint32_t>(guid)));
        }
    }
    for (const std::int16_t neighbor : shown) {
        if (neighbor != self && ts2::sim::canJoinGroup(world, neighbor)) {
            setup.sims.push_back(sim(neighbor, known.contains(neighbor)));
        }
    }
    const auto text = [&](std::uint32_t line) { return data_.text(kGroupText, kGroupTable + line); };
    setup.texts = {text(1), text(2), text(4), text(9), text(0xC), text(0xE), text(0xF), text(0x10), text(0x11),
                   data_.text(kOtherText, kYesText), data_.text(kOtherText, kNoText), data_.text(kOtherText, kOkText), asked->most};
    setup.picture = [this](std::int16_t neighbor) { return lotUi_.phoneBookPicture(*lotLife_, neighbor); };
    return setup;
}

// The windows for groups of Sims (Dialog types 0x20 and 0x21). Pauses the game.
void Game::updateGroups() {
    auto& world = lotLife_->simulation().world();
    if (world.groupsAsked() == nullptr) {
        closeGroups();
        return;
    }
    if (groupDialog_.isOpen()) {
        groupDialog_.tick(screen_, ts2::platform::ticksNs() / 1'000'000);
        return;
    }
    if (dialogOpen()) {
        return;
    }
    ts2::sim::SimGroups groups(world);
    auto setup = groupSetup(groups);
    if (setup && groupDialog_.open(screen_, uiWidth_, uiHeight_, std::move(groups), std::move(*setup))) {
        endCameraDrag();
        pausedBeforeGroups_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("groups: the window's UI script or its Sim is missing, no group is made or called");
        world.answerGroups(std::nullopt);
    }
}

bool Game::groupsEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (groupDialog_.event(screen_, e, x, y)) {
        return true;
    }
    const auto clicked = clickAt(x, y);
    const auto answer = clicked ? groupDialog_.clicked(screen_, *clicked) : GroupDialog::Answer::None;
    if (answer == GroupDialog::Answer::None) {
        return true;
    }
    auto& world = lotLife_->simulation().world();
    std::optional<ts2::sim::World::PickedGroup> picked;
    if (answer == GroupDialog::Answer::Ok) {
        auto& groups = groupDialog_.groups();
        picked.emplace();
        picked->number = groups.number(groupDialog_.picked());
        if (const auto* members = groups.members(groupDialog_.picked())) {
            for (const std::int32_t guid : *members) {
                picked->members.push_back(world.neighborIdWithGuid(static_cast<std::uint32_t>(guid)));
            }
        }
        if (const auto* asked = world.groupsAsked(); asked != nullptr && !asked->picks) {
            groups.store(world);
        }
    }
    world.answerGroups(std::move(picked));
    closeGroups();
    return true;
}

bool Game::groupsKeys(const ts2::platform::Event& e) {
    using Type = ts2::platform::Event::Type;
    if (!groupDialog_.isOpen() || quitBox_.isOpen() || (e.type != Type::Text && e.type != Type::KeyDown && e.type != Type::MouseWheel)) {
        return false;
    }
    const auto [x, y] = mouseOnUi();
    return groupDialog_.event(screen_, e, x, y);
}

void Game::closeGroups() {
    if (!groupDialog_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforeGroups_) {
        lotLife_->setPaused(*pausedBeforeGroups_);
    }
    pausedBeforeGroups_.reset();
    groupDialog_.close(screen_);
}

} // namespace app
