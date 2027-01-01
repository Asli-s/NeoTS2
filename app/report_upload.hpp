#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// Sending a saved crash report to BugSplat's NeoTS2 database, only when the tester picks "Send a
// report". It is done by a fresh copy of NeoTS2 ("--send-report <folder>"), never by the program
// that crashed (its memory may be damaged), which uploads the folder's files and says how it went.
// A report with a minidump goes through BugSplat's upload link on Windows, and on Linux and macOS
// (with the crash catcher, see crash_catcher.hpp) through its endpoint for the catcher's minidumps.
// One without, a problem the player wrote about included, goes to its endpoint for feedback.
namespace app::crash {

// The largest crash dump that is sent. Bigger ones (Windows' own can be) stay on the computer, and
// the rest of the report goes without them.
constexpr std::uintmax_t kMaxSentDump = 256ull << 20;

// Whether a saved report holds a minidump no bigger than kMaxSentDump.
bool holdsDump(const std::filesystem::path& folder);

// Whether a saved report can be sent this way: it holds a dump or the text of a report, and this
// build can send.
bool canSend(const std::filesystem::path& folder);

// Starts the copy that sends `folder`'s report. False when it couldn't be started.
[[nodiscard]] bool startSending(const std::filesystem::path& folder);

// What that copy does: asks what the player was doing when it is a crash, sends the report (showing
// that it is), then says how it went, offering to try again or report it on GitHub instead. `version` is used when the report doesn't name one.
// Returns the program's exit code (0 when sent).
int sendAndTell(const std::filesystem::path& folder, const std::string& version);

// Sends what the player `wrote` about a problem with the newest log in `logs`, the run it was about,
// and that run's crash dump when there is one. They are saved in a report folder there first. With
// `ask`, `wrote` is what NeoTS2 noticed itself, and the player is asked what they were doing.
// The player's `attachments`, pictures and text files, go along. Otherwise as sendAndTell.
int reportProblem(const std::filesystem::path& logs, const std::string& wrote, const std::string& contact,
                  const std::vector<std::filesystem::path>& attachments, bool ask, const std::string& version);

// Tells the player about a problem NeoTS2 can carry on from and offers to report it, once in a run.
// `what` is what the report says of it. `logs` is the run's log folder.
void offerReport(const std::string& heading, const std::string& text, const std::string& what, const std::filesystem::path& logs);
// Whether offerReport asks at all (not in automated runs).
void allowOffers(bool allowed);

} // namespace app::crash
