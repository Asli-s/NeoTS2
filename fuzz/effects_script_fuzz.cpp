#include "formats/effects_script.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace ts2::effects;
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    File file;
    (void)addScript(file, text, [&](std::string_view) { return std::optional<std::string>(text); });
    if (file.particles.size() != file.blockCounts[0] || file.cameras.size() != file.blockCounts[7]) {
        std::abort();
    }
    for (const auto& [name, records] : file.names) {
        for (const std::uint32_t index : records) {
            if (index >= file.effects.size()) {
                std::abort();
            }
        }
    }
    for (const VisualEffect& effect : file.effects) {
        for (const Component& part : effect.components) {
            if (part.type == 1 && static_cast<std::size_t>(part.index) >= file.particles.size()) {
                std::abort();
            }
        }
    }
    return 0;
}
