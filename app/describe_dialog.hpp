#pragma once

#include <optional>
#include <string>

// The small window that asks the player what they were doing before their crash report is sent.
namespace app::crash {

// What the player writes (UTF-8, either may be empty).
struct Answer {
    std::string wrote;
    std::string contact;  // how they can be reached, if they want a reply
};

// Asks, starting from `answer`. Nothing when they cancel. Windows only. Elsewhere it returns `answer`
// without asking, as the system's message boxes there have no room to write in.
std::optional<Answer> askWhatHappened(const Answer& answer);

} // namespace app::crash
