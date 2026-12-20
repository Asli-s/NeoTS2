#pragma once

#include <cstdint>
#include <filesystem>

// A game that stops responding is closed by the player, which leaves nothing to say why. While its
// window hasn't responded for some seconds, a crash dump of where every thread is waits beside the
// run's marker (see unexpected_exit.hpp). It goes when the window responds again, and the next start
// puts it in the report of a run that ended that way. On Linux and macOS the crash catcher (see
// crash_catcher.hpp) saves and keeps it, and the marker names it. Without the catcher nothing is
// watched there.
namespace app::crash {

// Watches the calling thread's windows from here on, for the run marked by `marker`.
void watchForHang(const std::filesystem::path& marker);

// Stops watching for good, as the program is closing or crashing and answers nothing any more. A dump
// the crash catcher kept of an earlier freeze goes.
void stopWatchingForHang();

// While one is alive, a program that doesn't respond isn't frozen: it waits for the player to answer a
// message box (Linux and macOS, as Windows' boxes keep its windows responding).
struct WaitsForPlayer {
    WaitsForPlayer();
    ~WaitsForPlayer();
    WaitsForPlayer(const WaitsForPlayer&) = delete;
    WaitsForPlayer& operator=(const WaitsForPlayer&) = delete;
};

// Where a run's dump of a hang waits (Windows).
std::filesystem::path hangDump(const std::filesystem::path& marker);

// Saves a dump of another NeoTS2, with thread `thread`'s stack as the one to look at. The watched
// game starts a copy of itself to do this, as a frozen program may hold locks that saving its own
// dump would wait for. Returns the copy's exit code, 0 when it was saved. Windows only.
int saveHang(std::uint32_t process, std::uint32_t thread, const std::filesystem::path& dump);

} // namespace app::crash
