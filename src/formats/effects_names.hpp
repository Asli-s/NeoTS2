#pragma once

#include "formats/effects.hpp"

#include <optional>
#include <string>
#include <string_view>

// The names with a meaning of their own in an effects file, read the same from a package and from a script.
namespace ts2::effects {

std::string lower(std::string_view s);

ParticleBlock::Pin pinNamed(std::string_view name);

// What a collider of this name is. Nullopt for a name the game doesn't know, such as "wallAndFloors", which stops nothing.
std::optional<Collider::Kind> colliderNamed(std::string_view name);

} // namespace ts2::effects
