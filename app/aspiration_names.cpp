#include "aspiration_names.hpp"

namespace app {

std::uint32_t aspirationLevelName(std::int16_t lifeStage, bool woman, std::int16_t aspiration, std::int32_t level) {
    constexpr std::int16_t kToddler = 2, kChild = 3, kTeen = 16, kAdult = 19, kElder = 51;
    constexpr std::uint32_t kAdultNames = 0x9A, kYoungNames = 0x9B, kTeenNames = 0x9C, kElderNames = 0x9D;
    constexpr std::uint32_t kToddlerBlock = 0x01, kChildBlock = 0x0E;
    // Each aspiration's block of lines: two lines a level, men first.
    std::uint32_t block = 0;
    switch (aspiration) {
    case 1: block = 0x01; break;      // Romance
    case 2: block = 0x0E; break;      // Family
    case 0x10: block = 0x1B; break;   // Popularity
    case 4: block = 0x28; break;      // Fortune
    case 0x20: block = 0x35; break;   // Knowledge
    case 0x80: block = 0x42; break;   // Pleasure
    case 0x100: block = 0x4F; break;  // Grilled Cheese
    default: break;
    }
    std::uint32_t table = 0;
    if (lifeStage >= kElder) {
        table = kElderNames;
    } else if (lifeStage >= kAdult) {
        table = kAdultNames;
    } else if (lifeStage >= kTeen) {
        table = kTeenNames;
    } else if (lifeStage >= kToddler) {
        table = kYoungNames;
        block = lifeStage < kChild ? kToddlerBlock : kChildBlock;
    }
    if (table == 0 || block == 0 || level < 0) {
        return 0;
    }
    return table << 16 | (block + 2 * static_cast<std::uint32_t>(level) + (woman ? 1 : 0));
}

std::uint32_t aspirationName(std::int16_t aspiration) {
    constexpr std::uint32_t kPanelTexts = 0x91u << 16;
    switch (aspiration) {
    case 1: return kPanelTexts | 0x0D;
    case 2: return kPanelTexts | 0x09;
    case 4: return kPanelTexts | 0x0B;
    case 0x10: return kPanelTexts | 0x0A;
    case 0x20: return kPanelTexts | 0x0C;
    case 0x40: return kPanelTexts | 0x0E;
    case 0x80: return kPanelTexts | 0x28;
    case 0x100: return kPanelTexts | 0x29;
    default: return 0;
    }
}

} // namespace app
