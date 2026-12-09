#pragma once

#include <cstddef>
#include <cstdint>

#include "formats/objd.hpp"

namespace ts2::objd {

// The GUID of the type a Sim's type was cloned from (OBJD fields 0x46 low and 0x47 high), 0 for none.
inline std::uint32_t originalGuid(const ObjectDefinition& d) {
    return d.field(0x46) | static_cast<std::uint32_t>(d.field(0x47)) << 16;
}

// Whether a Sim's type uses the SLOT of the type it was cloned from in place of its own. The game
// does this when OBJD field 0x2C (meaning not known yet) differs between the two types and their
// SLOTs have a different number of entries. Character files made before an expansion pack keep an
// older SLOT that lacks the pack's slots, such as the head slot of Seasons' cold breath.
inline bool takesOriginalSlots(const ObjectDefinition& own, std::size_t ownEntries, const ObjectDefinition& original,
                               std::size_t originalEntries) {
    constexpr std::uint16_t kPerson = 2;
    constexpr std::size_t kComparedField = 0x2C;
    return own.field(field::kType) == kPerson && own.field(field::kSlotsId) != 0 &&
           own.field(kComparedField) != original.field(kComparedField) && ownEntries != originalEntries;
}

} // namespace ts2::objd
