#include "try_objects.hpp"

#include "sim/lot_simulation.hpp"
#include "sim/pie_menu.hpp"
#include "sim/snap.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>

namespace {

using ts2::sim::LotSimulation;
using ts2::sim::SimObject;

constexpr std::size_t kLeadField = 0x13;
constexpr float kFedMotive = 90;
constexpr std::int16_t kTrialHour = 17;  // after school

class Trial {
public:
    Trial(LotSimulation& simulation, const TryObjects& options) : sim_(simulation), options_(options) {}

    void run(std::uint32_t guid) {
        guid_ = guid;
        name_.clear();
        const std::size_t choices = tryOnce(std::nullopt);
        for (std::size_t at = 0; options_.choiceTicks != 0 && at < choices; ++at) {
            (void)tryOnce(at);
        }
    }

    void runOn(const std::string& line) {
        std::istringstream words(line);
        int id = 0;
        std::array<int, 3> relationship{};
        words >> id >> relationship[0] >> relationship[1] >> relationship[2];
        auto& world = sim_.world();
        const auto target = static_cast<std::int16_t>(id);
        const SimObject* object = world.find(target);
        if (object == nullptr) {
            return;
        }
        guid_ = object->definition.guid();
        name_ = object->definition.name;
        std::set<std::string> tried;
        for (bool found = true; found;) {
            found = false;
            putBeside(options_.sim, 0);
            if (world.find(target) == nullptr || world.find(options_.sim) == nullptr) {
                report("the Sim is gone");
                return;
            }
            if (world.find(target)->isPerson()) {
                putBeside(target, 2);
                for (const auto& [from, to] : {std::pair{options_.sim, target}, std::pair{target, options_.sim}}) {
                    auto& values = world.relationship(from, to);
                    values.resize(std::max<std::size_t>(values.size(), relationship.size()));
                    std::ranges::transform(relationship, values.begin(), [](int v) { return static_cast<std::int16_t>(v); });
                }
            }
            tick(options_.ticks);
            newErrors("running");
            SimObject* actor = world.find(options_.sim);
            SimObject* other = world.find(target);
            if (actor == nullptr || other == nullptr) {
                continue;
            }
            if (other->definition.guid() != guid_) {
                report("is gone, and another object has its number");
                return;
            }
            const auto menu = ts2::sim::pieMenu(sim_.vm(), sim_.code(), *actor, *other);
            for (const auto& problem : menu.problems) {
                report("menu: " + problem);
            }
            newErrors("menu");
            for (const auto& choice : menu.choices) {
                if (!tried.insert(choice.name).second) {
                    continue;
                }
                found = true;
                if (const auto queued = ts2::sim::queuedChoice(sim_.code(), world, *other, choice)) {
                    sim_.vm().queueInteraction(*actor, *queued);
                    tick(options_.choiceTicks);
                    newErrors("choice " + choice.name);
                    reportNotStarted(target, choice.name);
                }
                break;
            }
        }
        std::printf("%zu choices tried on %s\n", tried.size(), name_.c_str());
    }

private:
    void putBeside(std::int16_t id, int step) {
        auto& world = sim_.world();
        SimObject* sim = world.find(id);
        if (sim == nullptr || !sim->isPerson()) {
            return;
        }
        constexpr int kOneTile = 65536;
        ts2::sim::takeOutOfSlot(world, *sim);
        ts2::sim::snapTo(world, *sim, {(options_.tile[0] + step) * kOneTile + kOneTile / 2, options_.tile[1] * kOneTile + kOneTile / 2, options_.tile[2], std::int16_t{0}});
        sim_.vm().resetSim(*sim);
        if (SimObject* again = world.find(id)) {
            again->motives.fill(kFedMotive);
        }
        sim_.globals()[ts2::sim::global::kHour] = kTrialHour;
    }

    SimObject* make() {
        const auto* type = sim_.code().objectType(guid_);
        if (type == nullptr) {
            report("no such type");
            return nullptr;
        }
        const bool parts = type->definition.field(ts2::objd::field::kMultiTileMasterId) != 0;
        SimObject* object = parts ? sim_.vm().createMultiTile(guid_) : sim_.vm().create(guid_);
        if (object == nullptr) {
            report("could not be made");
            return nullptr;
        }
        const std::int16_t id = object->id;
        name_ = object->definition.name;
        constexpr int kOneTile = 65536;
        const auto middle = [](int tile) { return tile * kOneTile + kOneTile / 2; };
        ts2::sim::snapTo(sim_.world(), *object, {middle(options_.tile[0]), middle(options_.tile[1]), options_.tile[2], std::int16_t{0}});
        sim_.cameToSpot({id}, {});
        sim_.runPlacement(id);
        constexpr std::uint16_t kUserPlacement = 11;  // OBJf entry
        sim_.runObjectFunction(id, kUserPlacement);
        newErrors("placing");
        SimObject* placed = sim_.world().find(id);
        if (placed == nullptr) {
            report("was deleted as it was placed");
        }
        return placed;
    }

    // Returns how many choices the menu has.
    std::size_t tryOnce(std::optional<std::size_t> choice) {
        const SimObject* made = make();
        if (made == nullptr) {
            return 0;
        }
        const std::int16_t id = made->id;
        tick(choice ? 1 : options_.ticks);
        newErrors("running");
        const std::size_t choices = tryMenu(id, choice);
        remove(id);
        tick(2);
        newErrors("deleting");
        return choices;
    }

    void tick(int count) {
        for (int i = 0; i < count; ++i) {
            sim_.tick();
            if (sim_.world().messageAsked() != nullptr) {
                sim_.world().answerMessage(0);
            }
        }
    }

    std::size_t tryMenu(std::int16_t id, std::optional<std::size_t> choice) {
        auto& world = sim_.world();
        SimObject* actor = world.find(options_.sim);
        SimObject* object = world.find(id);
        if (actor == nullptr || !actor->isPerson()) {
            report("the Sim is gone");
            return 0;
        }
        if (object == nullptr) {
            return 0;
        }
        actor->motives.fill(kFedMotive);
        sim_.globals()[ts2::sim::global::kHour] = kTrialHour;
        const auto menu = ts2::sim::pieMenu(sim_.vm(), sim_.code(), *actor, *object);
        if (!choice) {
            for (const auto& problem : menu.problems) {
                report("menu: " + problem);
            }
            newErrors("menu");
        } else if (*choice < menu.choices.size()) {
            if (const auto queued = ts2::sim::queuedChoice(sim_.code(), world, *object, menu.choices[*choice])) {
                sim_.vm().queueInteraction(*actor, *queued);
                tick(options_.choiceTicks);
                newErrors("choice " + menu.choices[*choice].name);
                reportNotStarted(id, menu.choices[*choice].name);
            }
        }
        return menu.choices.size();
    }

    void reportNotStarted(std::int16_t id, const std::string& name) {
        const SimObject* actor = sim_.world().find(options_.sim);
        if (actor == nullptr || !std::any_of(actor->queue.begin(), actor->queue.end(), [&](const auto& q) { return q.object == id; })) {
            return;
        }
        const auto& frames = actor->thread.frames;
        report("choice " + name + ": not started, the Sim is in " + (frames.empty() || !frames.back().code ? "no script" : frames.back().code->name) +
               (actor->running ? " doing " + actor->running->name : ""));
    }

    void remove(std::int16_t id) {
        auto& world = sim_.world();
        const SimObject* object = world.find(id);
        if (object == nullptr) {
            return;
        }
        // Deleting an object deletes the Sim it holds.
        SimObject* actor = world.find(options_.sim);
        if (actor != nullptr && actor->isPerson()) {
            ts2::sim::takeOutOfSlot(world, *actor);
            ts2::sim::snapTo(world, *actor, {actor->x, actor->y, actor->level, actor->data[1]});
            sim_.vm().resetSim(*actor);
        }
        ts2::sim::leaveLot(world, *world.find(id));
        const std::int16_t lead = object->data[kLeadField];
        world.nextAfter(0, [&](SimObject& o) {
            if (o.id == id || (lead > 0 && o.data[kLeadField] == lead)) {
                world.remove(o);
            }
            return false;
        });
    }

    void newErrors(const std::string& when) {
        for (const auto& [why, stop] : sim_.stops()) {
            auto& seen = seen_[why];
            if (stop.count != seen) {
                report(std::string(when).append(": ").append(why) + " in 0x" + hex(stop.first.group) + " 0x" + hex(stop.first.instance));
                seen = stop.count;
            }
        }
    }

    static std::string hex(std::uint32_t value) {
        char text[12];
        std::snprintf(text, sizeof text, "%X", value);
        return text;
    }

    void report(const std::string& what) const { std::printf("%08X\t%s\t%s\n", guid_, name_.c_str(), what.c_str()); }

    LotSimulation& sim_;
    const TryObjects& options_;
    std::uint32_t guid_ = 0;
    std::string name_;
    std::map<std::string, std::size_t> seen_;
};

} // namespace

int tryObjects(LotSimulation& simulation, const TryObjects& options) {
    std::ifstream file(options.list);
    if (!file) {
        std::fprintf(stderr, "can't open the list of objects\n");
        return 1;
    }
    Trial trial(simulation, options);
    int tried = 0;
    for (std::string line; std::getline(file, line);) {
        if (line.empty()) {
            continue;
        }
        if (line.front() == '@') {
            trial.runOn(line.substr(1));
            continue;
        }
        trial.run(static_cast<std::uint32_t>(std::stoul(line, nullptr, 16)));
        ++tried;
    }
    std::printf("tried %d object types\n", tried);
    return 0;
}
