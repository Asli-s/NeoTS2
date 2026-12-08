#include "formats/weather.hpp"

#include "formats/binary_reader.hpp"
#include "formats/binary_writer.hpp"

namespace ts2::weather {

Weather parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    Weather w;
    const std::uint32_t version = r.u32();
    w.version = version;
    if (version == 0) {
        return w;
    }
    if (version > 2) {
        w.name = r.text(r.u32Count(1));
    }
    for (int i = 0; i < Weather::kPondFrozenState; ++i) {
        w.values[static_cast<std::size_t>(i)] = r.i32();
    }
    w.values[Weather::kPondFrozenState] = version > 1 ? r.i32() : 0;
    return w;
}

std::vector<std::uint8_t> write(const Weather& weather) {
    BinaryWriter out;
    out.u32(kWrittenVersion);
    out.fullText(weather.name);
    for (const std::int32_t v : weather.values) {
        out.i32(v);
    }
    return out.take();
}

} // namespace ts2::weather
