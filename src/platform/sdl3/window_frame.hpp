// The invisible parts of a window's frame on Windows.
#pragma once

#include <optional>

struct SDL_Window;

namespace ts2::platform {

// Windows draws a window's visible frame inside a wider invisible one, which keeps its shadow. These
// are the invisible widths on each side, in pixels. All 0 elsewhere, or when Windows can't say.
struct HiddenFrame {
    int left = 0, top = 0, right = 0, bottom = 0;
};

// The system's count of screen refreshes and their rate a second.
struct CountedRefreshes {
    unsigned long long count = 0;
    double rate = 0;
};

#ifdef _WIN32
HiddenFrame hiddenFrame(SDL_Window* window);
// Nullopt when the system isn't counting (no desktop composition).
std::optional<CountedRefreshes> countedRefreshes();
// Waits for the screen's next refresh. False, at once, when the system can't.
bool waitForRefresh();
#else
inline std::optional<CountedRefreshes> countedRefreshes() {
    return std::nullopt;
}
inline bool waitForRefresh() {
    return false;
}
inline HiddenFrame hiddenFrame(SDL_Window*) {
    return {};
}
#endif

} // namespace ts2::platform
