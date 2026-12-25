#include "sim/synth_songs.hpp"

#include "sim/data_tables.hpp"
#include "sim/world.hpp"

#include <utility>

namespace ts2::sim::synth_songs {

bool save(World& world, std::int16_t neighbor, const Song& song) {
    constexpr std::uint32_t kTable = 6;
    constexpr std::int32_t kMostSongs = 22, kKeysPerSong = 5;
    DataTables& tables = world.neighborDataTables(neighbor);
    auto found = tables.find(kTable);
    if (found == tables.end()) {
        DataTable fresh;
        fresh.name = "ModularSynthSong";
        fresh.values[DataValue::ofInt(0)] = DataValue::ofInt(0);
        tables[kTable] = std::move(fresh);
        found = tables.find(kTable);
        world.markNeighborDataTablesChanged(neighbor);
    }
    auto& values = found->second.values;
    const auto counted = values.find(DataValue::ofInt(0));
    const std::int32_t count = counted != values.end() && counted->second.kind == DataValue::Kind::Int ? counted->second.i : 0;
    if (count < 0 || count >= kMostSongs) {
        return false;
    }
    std::int32_t key = count * kKeysPerSong + 1;
    values[DataValue::ofInt(key++)] = DataValue::ofString(song.name);
    for (const std::int16_t track : song.tracks) {
        values[DataValue::ofInt(key++)] = DataValue::ofInt(track);
    }
    values[DataValue::ofInt(key)] = DataValue::ofInt(song.style);
    values[DataValue::ofInt(0)] = DataValue::ofInt(count + 1);
    world.markNeighborDataTablesChanged(neighbor);
    return true;
}

} // namespace ts2::sim::synth_songs
