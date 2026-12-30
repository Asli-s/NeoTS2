#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace ts2::sim {

struct SimObject;
class World;

// A model name as the scene draws it: a trailing "_cres" left off, and empty for "nullModel" and
// "noModel", which draw nothing.
[[nodiscard]] std::string drawnModelName(std::string model);

// The model an object made during play shows, as the game picks it: the one a script gave it by
// changing its graphic (see SimObject::model), else the row of its model names (string table 0x85,
// read through `modelNames`) that its object data 0 gives, or its definition's field 0x48 when data
// 0 is 0 or gives an empty row. Row 0 means no model. Empty for none.
[[nodiscard]] std::string createdModelName(const SimObject& object,
                                           const std::function<std::optional<std::string>(std::size_t row)>& modelNames);

// Whether scripts have hidden an object's or a Sim's model: bit 0x01 or 0x20 of object data 0x22, the
// Hidden Flags. Emitters and thought balloons set it as they start, which is why their placeholder
// models never show. A script shows the model again by clearing it.
[[nodiscard]] bool modelHidden(const SimObject& object);

// The low byte of the lower of object data 0x39 and 0x48.
[[nodiscard]] std::uint8_t modelAlpha(const SimObject& object);
// Alpha 0 hides the whole model in any draw style, as the Hidden Flags do.
[[nodiscard]] bool fadedOut(const SimObject& object);

// Whether scripts have hidden the effects an object plays: bit 0x04 or 0x20 of the same flags, so an
// emitter's bit 0x01 hides only its model. They play on unseen.
[[nodiscard]] bool effectsHidden(const SimObject& object);

// Whether the Object Hiding option leaves an object undrawn while storey `viewed` (0 the ground's)
// is the highest one shown: it is in a room below that storey, with a floor or another room right
// above. Sims, doors, windows, stairs, columns and things that stand in for a floor are always drawn.
[[nodiscard]] bool hiddenUnderCover(const World& world, const SimObject& object, int viewed);

} // namespace ts2::sim
