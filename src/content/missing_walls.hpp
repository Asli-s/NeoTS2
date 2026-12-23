#pragma once

#include "content/build_scripts.hpp"
#include "content/lot.hpp"
#include "content/wall_manager.hpp"

#include <cstdint>
#include <functional>
#include <optional>

namespace ts2::content {

// Brings a lot whose walls name styles that aren't installed, such as a removed mod's fence, to what
// the game makes of it. A section becomes the style the lot saved as its stand-in when that one is
// installed, and otherwise comes out of the lot. The posts of a missing fence come out either way, as
// they are never made anew. On every lot, posts at corners with no fence, half wall or fence arch come
// out too. The lot's file changes only once something is built on it. `fenceOf` answers for every
// installed fence and half wall. Returns whether anything changed, after which rooms may have other
// numbers.
bool replaceMissingWalls(Lot& lot, const BuildScripts& scripts, const std::function<std::optional<WallManager::Fence>(std::uint32_t style)>& fenceOf);

} // namespace ts2::content
