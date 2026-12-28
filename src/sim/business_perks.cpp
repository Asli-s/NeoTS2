#include "sim/business_perks.hpp"

#include "sim/lua_runtime.hpp"

#include <algorithm>

namespace ts2::sim::business_perks {

namespace {

constexpr std::uint16_t kTracks = 0x1000;
constexpr std::size_t kMostTracks = 16, kMostNames = 256;  // far more than the game's, against broken data
constexpr const char* kPoints = "Reward Points";

const DataValue* valueOf(const DataTable& table, const std::string& name) {
    const auto it = table.values.find(DataValue::ofString(name));
    return it != table.values.end() ? &it->second : nullptr;
}

const std::string* nameOf(const Tables& tables, int perk) {
    return perk > 0 && static_cast<std::size_t>(perk) <= tables.names.size() ? &tables.names[static_cast<std::size_t>(perk) - 1] : nullptr;
}

} // namespace

bool has(World& world, std::int16_t neighbor, const std::string& name) {
    const DataTables& kept = world.neighborDataTables(neighbor);
    const auto table = kept.find(kDataTable);
    const DataValue* value = table != kept.end() ? valueOf(table->second, name) : nullptr;
    return value != nullptr && value->kind == DataValue::Kind::Bool && value->b;
}

std::optional<Tables> loadTables(CodeSource& code, LuaRuntime& scripts) {
    const auto* tracks = code.constants(kGroup, kTracks);
    Tables tables;
    tables.names = scripts.textList("gRewardNames", kMostNames);
    if (tracks == nullptr || tables.names.empty()) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < std::min(tracks->size(), kMostTracks); ++i) {
        const auto* perks = code.constants(kGroup, static_cast<std::uint16_t>((*tracks)[i]));
        tables.tracks.push_back(perks != nullptr ? *perks : std::vector<std::int16_t>());
    }
    return tables;
}

State load(World& world, const Tables& tables, std::int16_t neighbor) {
    State state;
    state.neighbor = neighbor;
    state.owned.resize(tables.tracks.size(), 0);
    const DataTables& kept = world.neighborDataTables(neighbor);
    if (const auto table = kept.find(kDataTable); table != kept.end()) {
        const DataValue* points = valueOf(table->second, kPoints);
        state.points = points != nullptr && points->kind == DataValue::Kind::Int ? points->i : 0;
        for (std::size_t track = 0; track < tables.tracks.size(); ++track) {
            for (int level = static_cast<int>(tables.tracks[track].size()); level > 0 && state.owned[track] == 0; --level) {
                const std::string* name = nameOf(tables, perkAt(tables, track, level - 1));
                if (name != nullptr && has(world, neighbor, *name)) {
                    state.owned[track] = level;
                }
            }
        }
    }
    state.chosen = state.owned;
    return state;
}

int perkAt(const Tables& tables, std::size_t track, int level) {
    return track < tables.tracks.size() && level >= 0 && static_cast<std::size_t>(level) < tables.tracks[track].size()
               ? tables.tracks[track][static_cast<std::size_t>(level)]
               : 0;
}

bool owned(const State& state, std::size_t track, int level) { return track < state.owned.size() && level < state.owned[track]; }

bool chosen(const State& state, std::size_t track, int level) {
    return owned(state, track, level) || (track < state.chosen.size() && level < state.chosen[track]);
}

bool canChoose(const State& state, std::size_t track, int level) {
    if (track >= state.chosen.size() || owned(state, track, level)) {
        return false;
    }
    return (state.points > 0 && level == state.chosen[track]) || chosen(state, track, level);
}

void choose(State& state, std::size_t track, int level, bool checked) {
    if (track >= state.chosen.size()) {
        return;
    }
    const int now = checked ? level + 1 : level;
    state.points += state.chosen[track] - now;
    state.chosen[track] = now;
}

void accept(World& world, const Tables& tables, const State& state, const std::function<void(std::int16_t perk)>& given) {
    const auto put = [&](const std::string& name, const DataValue& value) {
        DataTables& kept = world.neighborDataTables(state.neighbor);
        if (const auto table = kept.find(kDataTable); table != kept.end()) {
            table->second.values[DataValue::ofString(name)] = value;
            world.markNeighborDataTablesChanged(state.neighbor);
        }
    };
    for (std::size_t track = 0; track < state.chosen.size(); ++track) {
        for (int level = state.owned[track]; level < state.chosen[track]; ++level) {
            const int perk = perkAt(tables, track, level);
            if (const std::string* name = nameOf(tables, perk)) {
                put(*name, DataValue::ofBool(true));
                given(static_cast<std::int16_t>(perk));
            }
        }
    }
    // From the points there are now, as the lot goes on while the dialog is open.
    int spent = 0;
    for (std::size_t track = 0; track < state.chosen.size(); ++track) {
        spent += state.chosen[track] - state.owned[track];
    }
    put(kPoints, DataValue::ofInt(load(world, tables, state.neighbor).points - spent));
}

} // namespace ts2::sim::business_perks
