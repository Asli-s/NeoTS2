#include "launcher/release_check.hpp"

#include "neots2_version.hpp"
#include "settings/newer_release.hpp"

#include <cstddef>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#else
#include <SDL3/SDL.h>
#endif

namespace ts2::launcher {

namespace {

// Where GitHub sends a browser that opens the newest release's page: that release's own page, with its
// number in the link. Empty when GitHub can't be asked. Nothing is sent but the question.
#ifdef _WIN32
struct Handle {
    HINTERNET h = nullptr;
    explicit Handle(HINTERNET handle) : h(handle) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() {
        if (h) {
            WinHttpCloseHandle(h);
        }
    }
};

std::string newestReleaseLink() {
    constexpr int kTimeoutMs = 15'000;
    const Handle session(WinHttpOpen(L"NeoTS2", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h) {
        return {};
    }
    WinHttpSetTimeouts(session.h, kTimeoutMs, kTimeoutMs, kTimeoutMs, kTimeoutMs);
    const Handle connection(WinHttpConnect(session.h, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!connection.h) {
        return {};
    }
    const Handle request(WinHttpOpenRequest(connection.h, L"HEAD", L"/Asli-s/NeoTS2/releases/latest", nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
    if (!request.h || !WinHttpSetOption(request.h, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off) ||
        !WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr)) {
        return {};
    }
    wchar_t link[256] = {};
    DWORD size = sizeof link;
    if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, link, &size, WINHTTP_NO_HEADER_INDEX)) {
        return {};
    }
    std::string text;
    for (const wchar_t c : std::wstring_view(link)) {
        text += c < 0x80 ? static_cast<char>(c) : '?';
    }
    return text;
}
#else
std::string newestReleaseLink() {
    const char* args[] = {"curl", "--disable", "--silent", "--head", "--max-time", "15", "--proto", "=https", "--output", "/dev/null",
                          "--write-out", "%{redirect_url}", kNewestRelease, nullptr};
    SDL_Process* process = SDL_CreateProcess(args, true);
    if (!process) {
        return {};
    }
    std::string link;
    std::size_t size = 0;
    if (void* text = SDL_ReadProcess(process, &size, nullptr)) {
        link.assign(static_cast<const char*>(text), size);
        SDL_free(text);
    }
    SDL_DestroyProcess(process);
    return link;
}
#endif

} // namespace

void ReleaseCheck::start() {
    if (answer_) {
        return;
    }
    answer_ = std::make_shared<Answer>();
    try {
        std::thread([answer = answer_] {
            if (auto newer = settings::newerRelease(newestReleaseLink(), NEOTS2_VERSION)) {
                const std::lock_guard lock(answer->lock);
                answer->newer = std::move(*newer);
            }
        }).detach();
    } catch (const std::system_error&) {
        // No thread could be made, so there is no news.
    }
}

std::string ReleaseCheck::newer() const {
    if (!answer_) {
        return {};
    }
    const std::lock_guard lock(answer_->lock);
    return answer_->newer;
}

} // namespace ts2::launcher
