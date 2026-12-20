#include "unexpected_exit.hpp"

#include "crash_catcher.hpp"
#include "crash_dialog.hpp"
#include "diag/log.hpp"
#include "hang_watch.hpp"
#include "report_upload.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <limits>
#include <map>
#include <string_view>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winevt.h>
#else
#include <cerrno>
#include <csignal>
#include <ctime>
#include <unistd.h>
#endif

namespace app::crash {

namespace {

namespace fs = std::filesystem;

constexpr std::size_t kLastLines = 64;
constexpr std::uintmax_t kMaxMarkerBytes = 4096;
constexpr unsigned long kEventWaitMs = 2000;
constexpr std::size_t kMaxEvents = 400;               // looked through, newest first
constexpr std::uint32_t kMaxEventBytes = 1 << 16;             // one event as XML is a few KB

fs::path marker;  // this run's, removed at a normal end

void removeMarker() {
    stopWatchingForHang();
    std::error_code ec;
    fs::remove(marker, ec);
    fs::remove(hangDump(marker), ec);
}

} // namespace

void forgetRunning() {
    removeMarker();
}

namespace {

std::map<std::string, std::string> readFields(const fs::path& file) {
    std::map<std::string, std::string> fields;
    std::error_code ec;
    if (fs::file_size(file, ec) > kMaxMarkerBytes || ec) {
        return fields;  // not one of ours
    }
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        if (const auto eq = line.find('='); eq != std::string::npos) {
            fields[line.substr(0, eq)] = line.substr(eq + 1);
        }
    }
    return fields;
}

// The last lines of a log file (it was written line by line, so it holds everything up to the end).
std::vector<std::string> lastLines(const fs::path& log) {
    std::deque<std::string> lines;
    std::ifstream in(log);
    for (std::string line; std::getline(in, line);) {
        lines.push_back(line);
        if (lines.size() > kLastLines) {
            lines.pop_front();
        }
    }
    return {lines.begin(), lines.end()};
}

#ifdef _WIN32

std::uint64_t creationTime(HANDLE process) {
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) {
        return 0;
    }
    return (static_cast<std::uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
}

// Whether the process a marker names is still this same run (pids are reused).
bool stillRunning(std::uint32_t pid, std::uint64_t created) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        return false;
    }
    DWORD code = 0;
    const bool alive = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE && creationTime(process) == created;
    CloseHandle(process);
    return alive;
}

std::string utf8(const std::wstring& w) {
    if (w.empty()) {
        return {};
    }
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n > 0 ? n : 0), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    return s;
}

// What Windows noted in its event log about the crash of process `pid` that started at `created`:
// an "Application Error" event names the process and its start, so it is that run's for sure.
// The fields holding full paths are left out.
std::map<std::string, std::string> windowsNote(std::uint32_t pid, std::uint64_t created) {
    EVT_HANDLE query = EvtQuery(nullptr, L"Application", L"*[System[Provider[@Name='Application Error'] and (EventID=1000)]]",
                                EvtQueryChannelPath | EvtQueryReverseDirection);
    if (!query) {
        return {};
    }
    char pidText[16], createdText[24];
    std::snprintf(pidText, sizeof pidText, "0x%x", pid);
    std::snprintf(createdText, sizeof createdText, "0x%llx", static_cast<unsigned long long>(created));
    std::map<std::string, std::string> note;
    EVT_HANDLE events[16];
    DWORD got = 0;
    for (std::size_t seen = 0; note.empty() && seen < kMaxEvents && EvtNext(query, 16, events, kEventWaitMs, 0, &got); seen += got) {
        for (DWORD i = 0; i < got; ++i) {
            DWORD used = 0, properties = 0;
            EvtRender(nullptr, events[i], EvtRenderEventXml, 0, nullptr, &used, &properties);
            std::wstring xml(used / sizeof(wchar_t) + 1, L'\0');
            if (note.empty() && used > 0 && used < kMaxEventBytes &&
                EvtRender(nullptr, events[i], EvtRenderEventXml, static_cast<DWORD>(xml.size() * sizeof(wchar_t)), xml.data(), &used,
                          &properties)) {
                auto fields = ts2::diag::eventFields(utf8(xml.c_str()));
                if (lower(fields["ProcessId"]) == pidText && lower(fields["ProcessCreationTime"]) == createdText) {
                    fields.erase("AppPath");
                    fields.erase("ModulePath");
                    note = std::move(fields);
                }
            }
            EvtClose(events[i]);
        }
    }
    EvtClose(query);
    return note;
}

// The crash dump Windows made of that run, when it is set to make them (its "local dumps", by
// default in the user's CrashDumps folder, named after the program and its pid).
fs::path windowsDump(std::uint32_t pid, std::uint64_t created) {
    wchar_t local[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0) {
        return {};
    }
    const fs::path dump = fs::path(local) / L"CrashDumps" / (L"neots2.exe." + std::to_wstring(pid) + L".dmp");
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExW(dump.c_str(), GetFileExInfoStandard, &data)) {
        return {};
    }
    const std::uint64_t written = (static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
    const std::uint64_t size = (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    return written >= created && size <= kMaxSentDump ? dump : fs::path();
}

#else

// Whether the process a marker names is still running. A reused pid counts as running, which puts
// its report and its dump off until the next start.
bool stillRunning(std::uint32_t pid) {
    return kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
}

// "2026-10-12 20:02:25" in the computer's time zone.
std::string localTime(std::time_t when) {
    std::tm tm{};
    localtime_r(&when, &tm);
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%d %H:%M:%S", &tm);
    return text;
}

#endif

std::string localTimeName(std::string_view started) {
    // "2026-10-12 20:02:25" -> "20261012-200225"
    std::string out;
    for (const char c : started) {
        if (c >= '0' && c <= '9') {
            out += c;
        } else if (c == ' ') {
            out += '-';
        }
    }
    return out.empty() ? "unknown" : out;
}

} // namespace

fs::path markRunning(const fs::path& folder, const std::string& version, const fs::path& log) {
#ifdef _WIN32
    SYSTEMTIME now;
    GetLocalTime(&now);
    char started[32];
    std::snprintf(started, sizeof started, "%04u-%02u-%02u %02u:%02u:%02u", now.wYear, now.wMonth, now.wDay, now.wHour,
                  now.wMinute, now.wSecond);
    marker = folder / ("running-" + std::to_string(GetCurrentProcessId()) + ".txt");
    std::ofstream out(marker);
    out << "pid=" << GetCurrentProcessId() << "\ncreated=" << creationTime(GetCurrentProcess()) << "\nversion=" << version
        << "\nstarted=" << started << "\nlog=" << ts2::diag::utf8(log.filename()) << "\ndebugger=" << (IsDebuggerPresent() ? 1 : 0)
        << "\n";
    if (!out) {
        marker.clear();
        return {};
    }
    std::atexit(removeMarker);
    return marker;
#else
    marker = folder / ("running-" + std::to_string(getpid()) + ".txt");
    std::ofstream out(marker);
    const std::time_t now = std::time(nullptr);
    out << "pid=" << getpid() << "\ncreated=" << now << "\nversion=" << version << "\nstarted=" << localTime(now)
        << "\nlog=" << ts2::diag::utf8(log.filename()) << "\n";
    if (!out) {
        marker.clear();
        return {};
    }
    std::atexit(removeMarker);
    return marker;
#endif
}

std::vector<UnexpectedRun> findUnexpectedExits(const fs::path& folder) {
    std::vector<UnexpectedRun> found;
#ifdef _WIN32
    std::vector<fs::path> markers;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
        const std::string name = ts2::diag::utf8(it->path().filename());
        if (ts2::diag::isMarkerName(name)) {
            markers.push_back(it->path());
        }
    }
    // A dump of a freeze whose run left no marker is of no use.
    std::vector<fs::path> alone;
    for (fs::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
        const fs::path named = fs::path(it->path()).replace_extension(".txt");
        std::error_code missing;
        if (it->path().extension() == ".dmp" && ts2::diag::isMarkerName(ts2::diag::utf8(named.filename())) && !fs::exists(named, missing)) {
            alone.push_back(it->path());
        }
    }
    for (const auto& file : alone) {
        fs::remove(file, ec);
    }
    const ts2::diag::User user = ts2::diag::thisUser();
    for (const auto& file : markers) {
        auto fields = readFields(file);
        std::uint32_t pid = 0;
        std::uint64_t created = 0;
        try {
            pid = static_cast<std::uint32_t>(std::stoul(fields["pid"]));
            created = std::stoull(fields["created"]);
        } catch (const std::exception&) {
            // unreadable: treated as gone
        }
        if (pid != 0 && stillRunning(pid, created)) {
            continue;  // another copy of NeoTS2, running now
        }
        fs::remove(file, ec);
        const fs::path hung = hangDump(file);
        if (fields["debugger"] == "1") {
            fs::remove(hung, ec);
            continue;  // stopped in a debugger, most likely
        }
        UnexpectedRun run;
        run.exit.version = fields["version"];
        run.exit.started = fields["started"];
        run.exit.windows = windowsNote(pid, created);
        const fs::path dump = windowsDump(pid, created);
        // A crash that Windows noted or saved is what ended it, whatever it did before.
        const auto hungSize = fs::file_size(hung, ec);
        run.exit.hung = run.exit.windows.empty() && dump.empty() && !ec && hungSize > 0 && hungSize <= kMaxSentDump;
        run.folder = folder / ("crash-" + localTimeName(run.exit.started) + "-unexpected-" + std::to_string(pid));
        fs::create_directories(run.folder, ec);
        // Only a log name of ours is read: anything else in a marker could point at another file.
        const std::string log = fields["log"];
        const bool hasLog = ts2::diag::isLogName(log);
        const auto lines = hasLog ? lastLines(folder / log) : std::vector<std::string>{};
        if (hasLog) {
            fs::copy_file(folder / log, run.folder / "neots2.log", fs::copy_options::overwrite_existing, ec);
        }
        std::ofstream(run.folder / "crash.txt") << ts2::diag::withoutUser(ts2::diag::unexpectedExitText(run.exit, lines), user);
        if (const fs::path saved = run.exit.hung ? hung : dump; !saved.empty()) {
            // The copy is ours to change, never the dump Windows keeps.
            if (fs::copy_file(saved, run.folder / "neots2.dmp", fs::copy_options::overwrite_existing, ec)) {
                ts2::diag::maskUserInFile(run.folder / "neots2.dmp", user, kMaxSentDump);
            }
        }
        fs::remove(hung, ec);
        ts2::diag::warning("the run started " + run.exit.started + " ended unexpectedly; its report is in " + ts2::diag::utf8(run.folder));
        found.push_back(std::move(run));
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.exit.started < b.exit.started; });
#else
    // Only runs the crash catcher saved a dump of are reported: anything else that ends a run here
    // (killed, logged out, the power went) leaves nothing worth sending.
    const fs::path catcher = folder / kCatcherFolder;
    auto dumps = caughtDumps(catcher);
    std::sort(dumps.begin(), dumps.end(), [](const CaughtDump& a, const CaughtDump& b) { return a.when < b.when; });
    std::vector<bool> taken(dumps.size(), false);
    const ts2::diag::User user = ts2::diag::thisUser();
    std::error_code ec;
    // A report folder with crash.txt and the dump, masked, which then leaves the catcher's folder.
    auto save = [&](UnexpectedRun run, const std::string& name, const std::string& log, const CaughtDump& dump) {
        run.exit.caught = !run.exit.hung;
        run.folder = folder / name;
        fs::create_directories(run.folder, ec);
        // Only a log name of ours is read: anything else in a marker could point at another file.
        const bool hasLog = ts2::diag::isLogName(log);
        const auto lines = hasLog ? lastLines(folder / log) : std::vector<std::string>{};
        if (hasLog) {
            fs::copy_file(folder / log, run.folder / "neots2.log", fs::copy_options::overwrite_existing, ec);
        }
        std::ofstream(run.folder / "crash.txt") << ts2::diag::withoutUser(ts2::diag::unexpectedExitText(run.exit, lines), user);
        if (fs::copy_file(dump.file, run.folder / "neots2.dmp", fs::copy_options::overwrite_existing, ec)) {
            ts2::diag::maskUserInFile(run.folder / "neots2.dmp", user, kMaxSentDump);
            forgetDump(catcher, dump.id);
        }
        ts2::diag::warning("the run started " + run.exit.started + (run.exit.hung ? " stopped responding; its report is in " : " crashed; its report is in ") + ts2::diag::utf8(run.folder));
        found.push_back(std::move(run));
    };
    std::vector<std::pair<std::time_t, fs::path>> markers;
    for (fs::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
        if (ts2::diag::isMarkerName(ts2::diag::utf8(it->path().filename()))) {
            auto fields = readFields(it->path());
            std::time_t created = 0;
            try {
                created = static_cast<std::time_t>(std::stoll(fields["created"]));
            } catch (const std::exception&) {
                // unreadable: its run's dump, if any, is reported without it
            }
            markers.emplace_back(created, it->path());
        }
    }
    std::sort(markers.begin(), markers.end());
    for (std::size_t m = 0; m < markers.size(); ++m) {
        const auto& [created, file] = markers[m];
        const std::time_t next = m + 1 < markers.size() ? markers[m + 1].first : std::numeric_limits<std::time_t>::max();
        auto fields = readFields(file);
        std::uint32_t pid = 0;
        try {
            pid = static_cast<std::uint32_t>(std::stoul(fields["pid"]));
        } catch (const std::exception&) {
            // unreadable: treated as gone
        }
        if (pid != 0 && stillRunning(pid)) {
            // Another copy of NeoTS2, running now. Its dumps wait with it for the next start.
            for (std::size_t i = 0; i < dumps.size(); ++i) {
                taken[i] = taken[i] || (dumps[i].when >= created && dumps[i].when < next);
            }
            continue;
        }
        fs::remove(file, ec);
        // Its dump is the first one saved after it started and before the next run started. The one of
        // it not responding comes last, as a crash after that is what ended it.
        const std::string& hung = fields["hung"];
        std::vector<std::size_t> its;
        for (std::size_t i = 0; i < dumps.size(); ++i) {
            if (!taken[i] && dumps[i].when >= created && dumps[i].when < next) {
                its.push_back(i);
            }
        }
        std::stable_partition(its.begin(), its.end(), [&](std::size_t i) { return dumps[i].id != hung; });
        if (its.size() > 1 && dumps[its.back()].id == hung) {
            taken[its.back()] = true;
            forgetDump(catcher, hung);
        }
        for (const std::size_t i : its) {
            if (!taken[i]) {
                taken[i] = true;
                UnexpectedRun run;
                run.exit.hung = dumps[i].id == hung;
                run.exit.version = fields["version"];
                run.exit.started = fields["started"];
                save(std::move(run), "crash-" + localTimeName(localTime(dumps[i].when)) + "-unexpected-" + std::to_string(pid),
                     fields["log"], dumps[i]);
                break;
            }
        }
    }
    // Dumps whose run left no marker (it couldn't be written) are still reported.
    for (std::size_t i = 0; i < dumps.size(); ++i) {
        if (!taken[i]) {
            UnexpectedRun run;
            run.exit.version = "unknown";
            run.exit.started = localTime(dumps[i].when);
            // The dump's place in the list keeps two dumps saved in the same second apart.
            const std::string name = "crash-" + localTimeName(run.exit.started) + "-" + std::to_string(i);
            save(std::move(run), name, std::string(), dumps[i]);
        }
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.exit.started < b.exit.started; });
#endif
    return found;
}

void tell(const UnexpectedRun& run) {
    const auto crash = ts2::diag::crashOf(run.exit);
    Message m;
    if (run.exit.caught) {
        m.heading = "NeoTS2 had to close last time";
        m.text = "Something went wrong inside NeoTS2.\nA report was saved on this computer.\n\n"
                 "Sending it to us helps fix the problem.\nNothing is sent unless you choose to.";
    } else if (run.exit.hung) {
        m.heading = "NeoTS2 stopped responding last time";
        m.text = "Something got stuck inside NeoTS2.\nA report was saved on this computer.\n\n"
                 "Sending it to us helps fix the problem.\nNothing is sent unless you choose to.";
    } else {
        m.heading = "NeoTS2 closed unexpectedly last time";
        m.text = "If you closed it yourself, you can ignore this.\nWhat it noted before closing was saved on this computer.\n\n"
                 "Sending it to us helps fix the problem.\nNothing is sent unless you choose to.";
    }
    m.close = "Close and continue to the game";
    m.details = crash.kind + (crash.where.module.empty() ? std::string() : " at " + ts2::diag::describe(crash.where)) +
                "\nVersion: " + run.exit.version + "\nStarted: " + run.exit.started + "\nSaved in: " + ts2::diag::utf8(run.folder);
    m.folder = run.folder;
    m.reportLink = ts2::diag::issueLink(crash, holdsDump(run.folder));
    show(m);
}

} // namespace app::crash
