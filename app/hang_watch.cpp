#include "hang_watch.hpp"

#include <atomic>

namespace app::crash {
namespace {
std::atomic<bool> closing{false};
std::atomic<int> waits{0};
}

WaitsForPlayer::WaitsForPlayer() {
    ++waits;
}

WaitsForPlayer::~WaitsForPlayer() {
    --waits;
}

#if defined(_WIN32) || !defined(NEOTS2_CRASHPAD)
void stopWatchingForHang() {
    closing = true;
}
#endif
} // namespace app::crash

#ifdef _WIN32

#include "diag/log.hpp"
#include "diag/report.hpp"
#include "unexpected_exit.hpp"

#include <string>
#include <system_error>
#include <thread>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// clang-format off
#include <dbghelp.h>
// clang-format on

namespace app::crash {

namespace {

constexpr DWORD kLookMs = 1'000;
// Windows calls a window hung after 5 seconds. These many looks in a row come on top.
constexpr int kLooksHung = 4;
constexpr DWORD kSaveTimeoutMs = 30'000;

bool hasHungWindow(DWORD thread) {
    bool hung = false;
    EnumThreadWindows(
        thread,
        [](HWND window, LPARAM out) -> BOOL {
            if (IsWindowVisible(window) && IsHungAppWindow(window)) {
                *reinterpret_cast<bool*>(out) = true;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&hung));
    return hung;
}

// Has a copy of the program save this one's dump, and waits for it.
bool saveFromOutside(DWORD thread, const std::filesystem::path& dump) {
    wchar_t exe[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (length == 0 || length == MAX_PATH) {
        return false;
    }
    std::wstring command = L"\"" + std::wstring(exe) + L"\" --save-hang " + std::to_wstring(GetCurrentProcessId()) + L" " +
                           std::to_wstring(thread) + L" \"" + dump.wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION copy{};
    if (!CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &copy)) {
        return false;
    }
    DWORD code = 1;
    if (WaitForSingleObject(copy.hProcess, kSaveTimeoutMs) == WAIT_OBJECT_0) {
        GetExitCodeProcess(copy.hProcess, &code);
    } else {
        TerminateProcess(copy.hProcess, 1);
    }
    CloseHandle(copy.hThread);
    CloseHandle(copy.hProcess);
    return code == 0;
}

// Where the watched run's dump waits.
std::filesystem::path waiting;

// Windows tells every top window when the player signs out or shuts the computer down, and ends the
// program after that. Nothing went wrong then, unless it had stopped responding.
LRESULT CALLBACK sessionEnds(HWND window, UINT message, WPARAM wide, LPARAM data) {
    std::error_code ec;
    if (message == WM_ENDSESSION && wide != FALSE && !std::filesystem::exists(waiting, ec)) {
        ts2::diag::step("Windows is shutting down or signing out");
        forgetRunning();
        return 0;
    }
    return DefWindowProcW(window, message, wide, data);
}

// Waits a look's time, answering the messages of this thread's window meanwhile.
void waitAndAnswer() {
    const ULONGLONG until = GetTickCount64() + kLookMs;
    for (ULONGLONG now = GetTickCount64(); now < until; now = GetTickCount64()) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(until - now), QS_ALLINPUT);
        for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE) != FALSE;) {
            DispatchMessageW(&m);
        }
    }
}

void watch(DWORD thread, const std::filesystem::path& dump) {
    waiting = dump;
    // Never shown. It is a window of its own, as the game's can't answer while it is stuck.
    WNDCLASSW kind{};
    kind.lpfnWndProc = sessionEnds;
    kind.hInstance = GetModuleHandleW(nullptr);
    kind.lpszClassName = L"NeoTS2Session";
    RegisterClassW(&kind);
    CreateWindowExW(WS_EX_TOOLWINDOW, kind.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, kind.hInstance, nullptr);
    int looks = 0;
    while (true) {
        waitAndAnswer();
        if (closing || !hasHungWindow(thread)) {
            if (looks >= kLooksHung) {
                std::error_code ec;
                std::filesystem::remove(dump, ec);
                ts2::diag::warning("the window responds again");
            }
            looks = 0;
        } else if (looks < kLooksHung && ++looks == kLooksHung && !IsDebuggerPresent()) {
            const bool saved = saveFromOutside(thread, dump);
            ts2::diag::warning(std::string("the window has stopped responding") + (saved ? ", a crash dump of it is kept until it does" : ""));
        }
    }
}

} // namespace

void watchForHang(const std::filesystem::path& marker) {
    if (!marker.empty()) {
        std::thread(watch, GetCurrentThreadId(), hangDump(marker)).detach();
    }
}

int saveHang(std::uint32_t process, std::uint32_t thread, const std::filesystem::path& dump) {
    const HANDLE game = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_DUP_HANDLE, FALSE, process);
    const HANDLE stuck = OpenThread(THREAD_GET_CONTEXT | THREAD_SUSPEND_RESUME | THREAD_QUERY_INFORMATION, FALSE, thread);
    const HANDLE file = game && stuck ? CreateFileW(dump.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr)
                                      : INVALID_HANDLE_VALUE;
    bool saved = false;
    if (file != INVALID_HANDLE_VALUE) {
        CONTEXT context{};
        context.ContextFlags = CONTEXT_ALL;
        bool known = false;
        if (SuspendThread(stuck) != static_cast<DWORD>(-1)) {
            known = GetThreadContext(stuck, &context) != FALSE;
            ResumeThread(stuck);
        }
        // The dump names the thread as if it had crashed where it is, so its stack is shown first.
        EXCEPTION_RECORD record{};
        record.ExceptionCode = ts2::diag::kStoppedResponding;
#ifdef _M_X64
        record.ExceptionAddress = reinterpret_cast<void*>(context.Rip);
#endif
        EXCEPTION_POINTERS pointers{&record, &context};
        MINIDUMP_EXCEPTION_INFORMATION info{thread, &pointers, FALSE};
        const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
        saved = MiniDumpWriteDump(game, process, file, type, known ? &info : nullptr, nullptr, nullptr) != FALSE;
        CloseHandle(file);
        if (!saved) {
            DeleteFileW(dump.c_str());
        }
    }
    if (stuck) {
        CloseHandle(stuck);
    }
    if (game) {
        CloseHandle(game);
    }
    return saved ? 0 : 1;
}

} // namespace app::crash

#elif defined(NEOTS2_CRASHPAD)

#include "crash_catcher.hpp"
#include "diag/log.hpp"
#include "platform/platform.hpp"

#include <chrono>
#include <fstream>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>

namespace app::crash {

namespace {

constexpr int kLooksHung = 8;  // a second each

// The dump kept while the program doesn't respond, its id empty when there is none.
std::mutex keptGuard;
std::filesystem::path keptIn;
std::string kept;
std::atomic<bool> saving{false};

void forgetKept() {
    const std::lock_guard lock(keptGuard);
    if (!kept.empty()) {
        forgetDump(keptIn, kept);
        kept.clear();
    }
}

// The program responds as long as it keeps asking for events. It starts being watched once it has.
void watch(pthread_t thread, const std::filesystem::path& marker) {
    std::uint32_t last = 0;
    int looks = 0;
    while (!closing) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const std::uint32_t polls = ts2::platform::eventPolls;
        if (polls != last || polls == 0 || waits > 0) {
            if (looks >= kLooksHung) {
                forgetKept();
                ts2::diag::warning("the program responds again");
            }
            last = polls;
            looks = 0;
        } else if (looks < kLooksHung && ++looks == kLooksHung && !closing) {
            saving = true;
            const std::filesystem::path catcher = marker.parent_path() / kCatcherFolder;
            const std::string dump = dumpThread(catcher, thread);
            {
                const std::lock_guard lock(keptGuard);
                keptIn = catcher;
                kept = dump;
                std::error_code ec;
                if (!dump.empty() && !closing && std::filesystem::exists(marker, ec)) {
                    std::ofstream(marker, std::ios::app) << "hung=" << dump << "\n";
                }
            }
            saving = false;
            ts2::diag::warning(std::string("the program has stopped responding") + (dump.empty() ? "" : ", a crash dump of it is kept until it does"));
        }
    }
    forgetKept();
}

} // namespace

void stopWatchingForHang() {
    closing = true;
    // A dump being written now has no id to forget it by yet.
    for (int tries = 0; saving && tries < 30; ++tries) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    forgetKept();
}

void watchForHang(const std::filesystem::path& marker) {
    if (!marker.empty() && hasCatcher()) {
        std::thread(watch, pthread_self(), marker).detach();
    }
}

int saveHang(std::uint32_t, std::uint32_t, const std::filesystem::path&) {
    return 1;
}

} // namespace app::crash

#else

namespace app::crash {

void watchForHang(const std::filesystem::path&) {}
int saveHang(std::uint32_t, std::uint32_t, const std::filesystem::path&) { return 1; }

} // namespace app::crash

#endif

namespace app::crash {

std::filesystem::path hangDump(const std::filesystem::path& marker) {
    return std::filesystem::path(marker).replace_extension(".dmp");
}

} // namespace app::crash
