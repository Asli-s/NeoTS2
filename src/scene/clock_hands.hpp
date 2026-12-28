#pragma once

#include "formats/anim.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace ts2::scene {

// Clocks show the time by a clip the game makes itself ("o-proceduralclockkeeptime"). The file of that
// name is a placeholder for another skeleton.
bool isClockClip(std::string_view clip);

std::shared_ptr<const anim::Animation> makeClockClip(const std::string& name);

// The hour hand goes on once an hour, not with the minutes.
float clockClipMs(int hour, int minute);

} // namespace ts2::scene
