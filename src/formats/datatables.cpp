#include "formats/datatables.hpp"

#include "formats/binary_reader.hpp"
#include "formats/binary_writer.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>
#include <string>

namespace ts2::datatables {

namespace {

constexpr std::uint32_t kMaxCount = 100000;
constexpr int kMaxDepth = 32;  // nested tables, against bad data (the game sets no limit)

// A count of elements that each take at least `minBytes`.
std::size_t count(BinaryReader& r, std::size_t minBytes) {
    const std::size_t n = r.u32Count(minBytes);
    if (n > kMaxCount) {
        throw std::runtime_error("data tables: bad count " + std::to_string(n));
    }
    return n;
}

std::vector<Entry> readPairs(BinaryReader& r, int depth);

Value readValue(BinaryReader& r, int depth) {
    Value v;
    const std::uint8_t type = r.u8();
    switch (type) {
    case 0: v.type = Value::Type::Float; v.f = std::bit_cast<float>(r.u32()); break;
    case 1: v.type = Value::Type::Int; v.i = r.i32(); break;
    case 2: v.type = Value::Type::Unsigned; v.u = r.u32(); break;
    case 3: v.type = Value::Type::Bool; v.b = r.u32() != 0; break;
    case 4: v.type = Value::Type::String; v.s = r.text(count(r, 1)); break;
    case 5:
        if (depth >= kMaxDepth) {
            throw std::runtime_error("data tables: tables nested too deeply");
        }
        v.type = Value::Type::Table;
        v.table = readPairs(r, depth + 1);
        break;
    default:
        throw std::runtime_error("data tables: unknown value type " + std::to_string(type));
    }
    return v;
}

std::vector<Entry> readPairs(BinaryReader& r, int depth) {
    // Grown as pairs are read, so memory follows the bytes actually there: a nested table can
    // claim a large count while its parent's count is still being read.
    const std::size_t n = count(r, 10);  // two values of 5 bytes or more
    std::vector<Entry> pairs;
    pairs.reserve(std::min<std::size_t>(n, 256));
    for (std::size_t i = 0; i < n; ++i) {
        Value key = readValue(r, depth);
        Value value = readValue(r, depth);
        pairs.push_back({std::move(key), std::move(value)});
    }
    return pairs;
}

void writePairs(BinaryWriter& w, const std::vector<Entry>& pairs, int depth);

void writeValue(BinaryWriter& w, const Value& v, int depth) {
    w.u8(static_cast<std::uint8_t>(v.type));
    switch (v.type) {
    case Value::Type::Float: w.f32(v.f); break;
    case Value::Type::Int: w.i32(v.i); break;
    case Value::Type::Unsigned: w.u32(v.u); break;
    case Value::Type::Bool: w.u32(v.b ? 1 : 0); break;
    case Value::Type::String: w.fullText(v.s); break;
    case Value::Type::Table:
        if (depth >= kMaxDepth) {
            throw std::runtime_error("data tables: tables nested too deeply");
        }
        writePairs(w, v.table, depth + 1);
        break;
    }
}

void writePairs(BinaryWriter& w, const std::vector<Entry>& pairs, int depth) {
    w.count(pairs.size());
    for (const auto& [key, value] : pairs) {
        writeValue(w, key, depth);
        writeValue(w, value, depth);
    }
}

} // namespace

std::vector<std::uint8_t> write(const DataTables& tables) {
    constexpr std::uint32_t kWrittenVersion = 1;
    BinaryWriter w;
    w.u32(kWrittenVersion);
    w.count(tables.tables.size());
    for (const auto& t : tables.tables) {
        w.u32(t.id);
        w.fullText(t.name);
        writePairs(w, t.values, 0);
    }
    return w.take();
}

DataTables parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    DataTables d;
    d.version = r.u32();
    d.tables.resize(count(r, 12));  // id, name length, value count
    for (auto& t : d.tables) {
        t.id = r.u32();
        t.name = r.text(count(r, 1));
        t.values = readPairs(r, 0);
    }
    d.extraBytes = r.remaining();
    return d;
}

} // namespace ts2::datatables
