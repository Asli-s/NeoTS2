#pragma once

#include "formats/datatables.hpp"
#include "formats/game_hash_map.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim {

template <typename Key, typename Value>
class GameOrderMap;

// A value kept in a script data table: a number (single-precision, whole or unsigned whole), a
// boolean, a string, or a nested table. Scripts only make the first two kinds of number. Saved
// tables may hold the third.
struct DataValue {
    enum class Kind : std::uint8_t { Float, Int, Unsigned, Bool, String, Table };
    using Table = GameOrderMap<DataValue, DataValue>;

    Kind kind = Kind::Int;
    float f = 0.0f;
    std::int32_t i = 0;
    std::uint32_t u = 0;
    bool b = false;
    std::string s;
    std::shared_ptr<const Table> table;

    static DataValue ofFloat(float v) { DataValue d; d.kind = Kind::Float; d.f = v; return d; }
    static DataValue ofInt(std::int32_t v) { DataValue d; d.kind = Kind::Int; d.i = v; return d; }
    static DataValue ofBool(bool v) { DataValue d; d.kind = Kind::Bool; d.b = v; return d; }
    static DataValue ofString(std::string v) { DataValue d; d.kind = Kind::String; d.s = std::move(v); return d; }
    static DataValue ofTable(Table v);

    // Orders floats with every NaN after all numbers, so a broken saved key keeps the map valid.
    static bool floatLess(float a, float b) {
        if (std::isnan(a)) {
            return false;
        }
        return std::isnan(b) || a < b;
    }

    // Orders keys: by kind, then by value (nested tables by identity).
    friend bool operator<(const DataValue& a, const DataValue& b) {
        if (a.kind != b.kind) {
            return a.kind < b.kind;
        }
        switch (a.kind) {
        case Kind::Float: return floatLess(a.f, b.f);
        case Kind::Int: return a.i < b.i;
        case Kind::Unsigned: return a.u < b.u;
        case Kind::Bool: return a.b < b.b;
        case Kind::String: return a.s < b.s;
        case Kind::Table: return a.table < b.table;
        }
        return false;
    }
    friend bool operator==(const DataValue& a, const DataValue& b) { return !(a < b) && !(b < a); }
};

// A number to the nearest whole one, as the business windows read prices. Anything else is 0.
inline std::int32_t wholeNumber(const DataValue& v) {
    switch (v.kind) {
    case DataValue::Kind::Float: {
        const float whole = std::nearbyint(v.f);
        return whole >= -2147483648.0f && whole < 2147483648.0f ? static_cast<std::int32_t>(whole) : 0;
    }
    case DataValue::Kind::Int: return v.i;
    case DataValue::Kind::Unsigned: return static_cast<std::int32_t>(v.u);
    default: return 0;
    }
}

// The number the game's hash maps file a data table key by: a number's own value or bits, 1 or 0
// for a bool. The game files a text or a table by its place in memory, which can't be matched, so
// those take 0 here.
inline std::uint32_t gameHash(const DataValue& key) {
    switch (key.kind) {
    case DataValue::Kind::Float: return std::bit_cast<std::uint32_t>(key.f);
    case DataValue::Kind::Int: return static_cast<std::uint32_t>(key.i);
    case DataValue::Kind::Unsigned: return key.u;
    case DataValue::Kind::Bool: return key.b ? 1 : 0;
    default: return 0;
    }
}

// A table id is filed by its own number.
inline std::uint32_t gameHash(std::uint32_t id) { return id; }

// A map that also keeps the order the game's hash map would list its keys in. A new key goes to
// the front of its bucket and a key set again keeps its place, so the order hangs on when each key
// was put in. Clearing keeps the map's buckets, and a copy keeps its order, as in the game.
template <typename Key, typename Value>
class GameOrderMap {
public:
    using Map = std::map<Key, Value>;
    using iterator = typename Map::iterator;
    using const_iterator = typename Map::const_iterator;

    GameOrderMap() : order_(&hashOf) {}

    iterator begin() { return values_.begin(); }
    iterator end() { return values_.end(); }
    const_iterator begin() const { return values_.begin(); }
    const_iterator end() const { return values_.end(); }
    iterator find(const Key& key) { return values_.find(key); }
    const_iterator find(const Key& key) const { return values_.find(key); }
    bool contains(const Key& key) const { return values_.contains(key); }
    std::size_t size() const { return values_.size(); }
    bool empty() const { return values_.empty(); }
    const Value& at(const Key& key) const { return values_.at(key); }

    Value& operator[](const Key& key) { return try_emplace(key).first->second; }

    template <typename... Args>
    std::pair<iterator, bool> try_emplace(const Key& key, Args&&... args) {
        auto result = values_.try_emplace(key, std::forward<Args>(args)...);
        if (result.second) {
            order_.insert(key);
        }
        return result;
    }

    std::size_t erase(const Key& key) {
        if (values_.erase(key) == 0) {
            return 0;
        }
        order_.erase(key);
        return 1;
    }

    void clear() {
        values_.clear();
        order_.clear();
    }

    // The keys in the order the game's map lists them.
    std::vector<Key> gameOrder() const { return order_.keys(); }

private:
    static std::uint32_t hashOf(const Key& key) { return gameHash(key); }

    Map values_;
    hashmap::Map<Key, std::uint32_t (*)(const Key&)> order_;
};

inline DataValue DataValue::ofTable(Table v) {
    DataValue d;
    d.kind = Kind::Table;
    d.table = std::make_shared<const Table>(std::move(v));
    return d;
}

// The named key-value tables scripts keep on an object or a neighbor, by table id.
struct DataTable {
    std::string name;
    DataValue::Table values;
};
using DataTables = GameOrderMap<std::uint32_t, DataTable>;

inline DataValue toDataValue(const datatables::Value& saved) {
    using Type = datatables::Value::Type;
    DataValue v;
    switch (saved.type) {
    case Type::Float: return DataValue::ofFloat(saved.f);
    case Type::Int: return DataValue::ofInt(saved.i);
    case Type::Unsigned: v.kind = DataValue::Kind::Unsigned; v.u = saved.u; return v;
    case Type::Bool: return DataValue::ofBool(saved.b);
    case Type::String: return DataValue::ofString(saved.s);
    case Type::Table: {
        DataValue::Table table;
        for (const auto& [key, value] : saved.table) {
            table[toDataValue(key)] = toDataValue(value);
        }
        return DataValue::ofTable(std::move(table));
    }
    }
    return v;
}

// The tables of a record, put in with their keys in the order the record lists them, as the game
// reads it.
inline DataTables toDataTables(const datatables::DataTables& saved) {
    DataTables tables;
    for (const auto& t : saved.tables) {
        DataTable& table = tables[t.id];
        table.name = t.name;
        for (const auto& [key, value] : t.values) {
            table.values[toDataValue(key)] = toDataValue(value);
        }
    }
    return tables;
}

} // namespace ts2::sim
