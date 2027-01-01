#include "diagnostics.hpp"

#include "crash_handler.hpp"
#include "hang_watch.hpp"
#include "report_upload.hpp"
#include "unexpected_exit.hpp"
#include "diag/log.hpp"
#include "neots2_version.hpp"

#include "platform/platform.hpp"
#include "render/make_renderer.hpp"

#include <SDL3/SDL_log.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/resource.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <string_view>
#include <system_error>
#include <vector>

namespace app {

namespace {

// A message is written this many times, so a check that fails every frame doesn't flood the log.
// Different messages past kMostMessages are left out.
constexpr int kRepeats = 3;
constexpr std::size_t kMostMessages = 1000;

bool mayAsk = true;

// Writes `text` to the log unless the message `key` names was written kRepeats times already.
void logRepeated(std::string text, const std::string& key, ts2::diag::Level level) {
    // Never freed: SDL and the driver can still log while the program's statics are destroyed.
    static auto* lock = new std::mutex;
    static auto* seen = new std::unordered_map<std::string, int>;
    {
        const std::lock_guard guard(*lock);
        if (const auto found = seen->find(key); found != seen->end()) {
            if (++found->second > kRepeats) {
                return;
            }
            if (found->second == kRepeats) {
                text += " (repeats from here on are left out)";
            }
        } else if (seen->size() < kMostMessages) {
            seen->emplace(key, 1);
        } else if (seen->size() == kMostMessages) {
            seen->emplace(key, 1);
            text = "later SDL and driver messages are left out of the log";
        } else {
            return;
        }
    }
    ts2::diag::write(level, text);
}

// SDL's messages go into the log. Its GPU warnings say what a driver lacks.
void SDLCALL logSdlMessage(void*, int, SDL_LogPriority priority, const char* message) noexcept {
    if (message == nullptr) {
        return;
    }
    try {
        const std::string text = std::string("SDL: ") + message;
        // SDL warns at every start that the profiling helper for its GPU debug labels is missing. That
        // matters only when profiling, so it is logged with --gpu-debug only.
        if (text.find("WinPixEventRuntime") != std::string::npos) {
            if (ts2::render::debugChecks()) {
                logRepeated(text, text, ts2::diag::Level::Info);
            }
            return;
        }
        const auto level = priority >= SDL_LOG_PRIORITY_ERROR  ? ts2::diag::Level::Error
                           : priority == SDL_LOG_PRIORITY_WARN ? ts2::diag::Level::Warning
                                                                : ts2::diag::Level::Info;
        logRepeated(text, text, level);
    } catch (...) {
    }
}

#ifdef _WIN32
// With --gpu-debug, Direct3D 12's debug layer writes what it finds to the debugger output. Without a
// debugger attached, Windows raises each line as an exception this handler sees first, so the lines
// are copied into the log from there. A message is counted by its id, the part in brackets at its
// end, since the rest names the objects involved.
LONG CALLBACK copyDebuggerOutput(EXCEPTION_POINTERS* info) noexcept {
    constexpr DWORD kDebugPrint = 0x40010006;  // DBG_PRINTEXCEPTION_C, the output as narrow text
    constexpr std::size_t kLongest = 8192;
    const EXCEPTION_RECORD* record = info->ExceptionRecord;
    if (record->ExceptionCode != kDebugPrint || record->NumberParameters < 2) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const auto length = static_cast<std::size_t>(record->ExceptionInformation[0]);
    const auto* text = reinterpret_cast<const char*>(record->ExceptionInformation[1]);
    if (text == nullptr || length < 2 || length > kLongest) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    try {
        std::string line(text, strnlen(text, length));
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
            line.pop_back();
        }
        if (line.starts_with("D3D12 ") || line.starts_with("DXGI ")) {
            const bool error = line.find("ERROR") != std::string::npos || line.find("CORRUPTION") != std::string::npos;
            const auto level = error                                        ? ts2::diag::Level::Error
                               : line.find("WARNING") != std::string::npos ? ts2::diag::Level::Warning
                                                                            : ts2::diag::Level::Info;
            const std::size_t id = line.rfind('[');
            logRepeated(line, id != std::string::npos ? line.substr(id) : line, level);
        }
    } catch (...) {
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

std::filesystem::path utf8Path(const char* text) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text)));
}

// The system the program runs on, for the log: its version, cores and memory.
std::string systemText() {
    const ts2::platform::SystemInfo info = ts2::platform::systemInfo();
    std::string name = info.name;
#ifdef _WIN32
    // Read from the system itself: GetVersionEx tells programs an older version unless they say
    // otherwise in a manifest.
    using RtlGetVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
    if (const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        if (const auto get = reinterpret_cast<RtlGetVersion>(GetProcAddress(ntdll, "RtlGetVersion"))) {
            OSVERSIONINFOW v{};
            v.dwOSVersionInfoSize = sizeof v;
            if (get(&v) == 0) {
                name = std::format("Windows {}.{}.{}", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
            }
        }
    }
#endif
    return std::format("{}, {} logical cores, {} MB of memory", name, info.cores, info.memoryMb);
}

#ifndef _WIN32
// Installs with many packages and some graphics drivers need more open files than the usual 1024 on Linux and
// 256 on macOS.
rlim_t raiseOpenFileLimit() {
    rlimit limit{};
    if (getrlimit(RLIMIT_NOFILE, &limit) != 0) {
        return 0;
    }
    // macOS can refuse more than 10240.
    for (const rlim_t most : {rlim_t{65536}, rlim_t{10240}}) {
        const rlimit wanted{std::min(most, limit.rlim_max), limit.rlim_max};
        if (wanted.rlim_cur <= limit.rlim_cur) {
            break;
        }
        if (setrlimit(RLIMIT_NOFILE, &wanted) == 0) {
            return wanted.rlim_cur;
        }
    }
    return limit.rlim_cur;
}
#endif

// Whether files can be made in a folder (made if missing): a program under Program Files can't.
bool writable(const std::filesystem::path& folder) {
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    const auto probe = folder / ".write-test";
    {
        std::ofstream out(probe);
        if (!out) {
            return false;
        }
    }
    std::filesystem::remove(probe, ec);
    return true;
}

// Keeps the newest crash folders (their names sort by date and time), as the log keeps its logs.
void removeOldReports(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> reports;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; it != end; it.increment(ec)) {
        if (it->is_directory(ec) && ts2::diag::isReportFolderName(ts2::diag::utf8(it->path().filename()))) {
            reports.push_back(it->path());
        }
    }
    // By date, whichever kind of report it is.
    std::sort(reports.begin(), reports.end(), [](const auto& a, const auto& b) {
        const auto when = [](const std::filesystem::path& p) {
            const std::string name = ts2::diag::utf8(p.filename());
            return name.substr(name.find('-'));
        };
        return when(a) < when(b);
    });
    for (std::size_t i = 0; i + ts2::diag::kKeptLogs < reports.size(); ++i) {
        std::filesystem::remove_all(reports[i], ec);
    }
}

std::filesystem::path logFolder() {
    if (const auto base = ts2::platform::basePath(); !base.empty()) {
        const auto beside = base / "logs";
        if (writable(beside)) {
            return beside;
        }
    }
    std::filesystem::path folder;
#ifdef _WIN32
    // Logs stay on this computer: the local app data folder, not the roaming one.
    wchar_t local[MAX_PATH] = {};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        return std::filesystem::path(local) / L"NeoTS2" / L"logs";
    }
#endif
    if (const auto data = ts2::platform::prefPath("NeoTS2"); !data.empty()) {
        folder = data / "logs";
    }
    return folder;
}

} // namespace

const char* buildVersion() {
    return NEOTS2_VERSION;
}

bool releaseBuild() {
    return NEOTS2_RELEASE_BUILD != 0;
}

bool questionsAllowed() {
    return mayAsk;
}

void startDiagnostics(int& argc, char** argv) {
#ifdef _WIN32
    // Sharp at any display scaling: without this, Windows draws our messages small and stretches
    // them (blurry). SDL asks for the same when it starts. This covers what comes before.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // A program that starts ours can hand down a setting that keeps Windows from noting our crashes.
    SetErrorMode(GetErrorMode() & ~static_cast<UINT>(SEM_NOGPFAULTERRORBOX));
#endif
    std::filesystem::path folder;
    bool dialog = true;
    bool gpuDebug = false;
    std::string crashTest, contact;
    std::vector<std::filesystem::path> attachments;
    bool ask = false;
    // Take our options out, keeping the others in order.
    int kept = 1;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--log-folder" && i + 1 < argc) {
            folder = utf8Path(argv[++i]);
        } else if (arg == "--no-crash-dialog") {
            dialog = false;
        } else if (arg == "--gpu-debug") {
            gpuDebug = true;
        } else if (arg == "--crash-test" && i + 1 < argc) {
            crashTest = argv[++i];
        } else if (arg == "--send-report" && i + 1 < argc) {
            // This copy only sends a saved report (started by a crash message), then ends.
            std::exit(crash::sendAndTell(utf8Path(argv[i + 1]), NEOTS2_VERSION));
        } else if (arg == "--contact" && i + 1 < argc) {
            contact = argv[++i];
        } else if (arg == "--attach" && i + 1 < argc) {
            attachments.push_back(utf8Path(argv[++i]));
        } else if (arg == "--ask") {
            ask = true;
        } else if (arg == "--report-problem" && i + 1 < argc) {
            // This copy only reports a problem the player wrote about in the launcher, or one the
            // game noticed. The options about it come first.
            std::exit(crash::reportProblem(folder.empty() ? logFolder() : folder, argv[i + 1], contact, attachments, ask, NEOTS2_VERSION));
        } else if (arg == "--save-hang" && i + 3 < argc) {
            // This copy only saves the dump of a NeoTS2 that stopped responding (started by that one).
            const auto number = [](const char* text) { return static_cast<std::uint32_t>(std::strtoul(text, nullptr, 10)); };
            std::exit(crash::saveHang(number(argv[i + 1]), number(argv[i + 2]), utf8Path(argv[i + 3])));
        } else {
            argv[kept++] = argv[i];
        }
    }
    argc = kept;
    argv[argc] = nullptr;
    mayAsk = dialog;

    if (folder.empty()) {
        folder = logFolder();
    }
    std::string header = std::string("NeoTS2 ") + NEOTS2_VERSION + "\nsystem: " + systemText() + "\ncommand line:";
    for (int i = 0; i < argc; ++i) {
        header += std::string(" \"") + argv[i] + "\"";
    }
    ts2::diag::hideUser(ts2::diag::thisUser());
    if (folder.empty() || !ts2::diag::open(folder, header)) {
        ts2::diag::warning("no log file: its folder can't be written");
    }
    // Runs that ended without a word, before this one leaves its own marker.
    const auto unexpected = folder.empty() ? std::vector<crash::UnexpectedRun>{} : crash::findUnexpectedExits(folder);
    const auto marker = folder.empty() ? std::filesystem::path() : crash::markRunning(folder, NEOTS2_VERSION, ts2::diag::file());
    crash::install({folder, NEOTS2_VERSION, dialog, ts2::diag::file(), marker});
    crash::watchForHang(marker);
    crash::allowOffers(dialog);
    ts2::diag::info(std::string("NeoTS2 ") + NEOTS2_VERSION + ", logging to " + ts2::diag::utf8(ts2::diag::file()));
#ifndef _WIN32
    ts2::diag::info(std::format("up to {} files can be open at once", static_cast<unsigned long long>(raiseOpenFileLimit())));
#endif
    SDL_SetLogOutputFunction(logSdlMessage, nullptr);
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_WARN);
    if (gpuDebug) {
        SDL_SetLogPriority(SDL_LOG_CATEGORY_GPU, SDL_LOG_PRIORITY_INFO);
        ts2::render::setDebugChecks(true);
#ifdef _WIN32
        AddVectoredExceptionHandler(1, copyDebuggerOutput);
#endif
    }
    if (!unexpected.empty() && dialog) {
        crash::tell(unexpected.back());
    }
    removeOldReports(folder);
    if (!crashTest.empty()) {
        crash::test(crashTest);
        ts2::diag::error("unknown crash test: " + crashTest);
    }
}

} // namespace app
