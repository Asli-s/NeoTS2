#include "report_upload.hpp"

#include "crash_catcher.hpp"
#include "crash_dialog.hpp"
#include "describe_dialog.hpp"
#include "diag/log.hpp"
#include "diag/report.hpp"
#include "diag/upload.hpp"
#include "diag/user.hpp"
#include "formats/image.hpp"
#include "hang_watch.hpp"
#include "paths/names.hpp"

#include <SDL3/SDL_process.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <optional>
#include <random>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// clang-format off
#include <bcrypt.h>
#include <commctrl.h>
#include <winhttp.h>
// clang-format on
#else
#include <spawn.h>

extern char** environ;
#endif

namespace app::crash {

namespace {

namespace fs = std::filesystem;

constexpr std::uintmax_t kMaxText = 4ull << 20;
constexpr std::size_t kLogHead = 64 << 10, kLogTail = 2 << 20;  // sent of a longer log, in bytes
constexpr std::size_t kMaxInLink = 1400;                        // of what a player wrote, encoded, in a link

std::optional<std::vector<std::uint8_t>> readFile(const fs::path& file, std::uintmax_t most) {
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (ec || size > most) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
    std::ifstream in(file, std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()))) {
        return std::nullopt;
    }
    return data;
}

// The version a crash.txt names ("Version: ..."), or `fallback`.
std::string versionOf(const std::vector<std::uint8_t>& text, const std::string& fallback) {
    const std::string s(text.begin(), text.end());
    const auto at = s.find("\nVersion: ");
    if (at == std::string::npos) {
        return fallback;
    }
    const auto end = s.find_first_of("\r\n", at + 10);
    const std::string v = s.substr(at + 10, end == std::string::npos ? std::string::npos : end - at - 10);
    return v.empty() || v.size() > 64 ? fallback : v;
}

// BugSplat's number for the report, from its reply ("crashId":123 from the upload link's commit,
// "crash_id":123 from the Crashpad endpoint). Empty when it isn't there.
std::string crashIdOf(const std::string& reply) {
    std::string id;
    auto at = reply.find("\"crashId\"");
    if (at == std::string::npos) {
        at = reply.find("\"crash_id\"");
    }
    const auto colon = at == std::string::npos ? at : reply.find(':', at);
    if (colon != std::string::npos) {
        std::size_t i = colon + 1;
        while (i < reply.size() && (reply[i] == ' ' || reply[i] == '"')) {
            ++i;
        }
        for (; i < reply.size() && reply[i] >= '0' && reply[i] <= '9' && id.size() < 20; ++i) {
            id += reply[i];
        }
    }
    return id;
}

struct Sent {
    bool ok = false;
    bool reached = false;  // BugSplat answered (so a failure wasn't the connection)
    std::string crashId;
};

// What the player wrote about a crash, in its report's folder.
constexpr const char* kDescription = "description.txt";
// How the player can be reached, until the report is sent.
constexpr const char* kContact = "contact.txt";

// The report's files as they go out, with the user's name masked in all of them (reports saved
// before it was left out of them are masked here, before anything is sent).
struct Report {
    std::string version;
    std::vector<ts2::diag::ZipFile> files;
    bool dump = false;  // the first file is the minidump
    std::string group;  // without one: what BugSplat files the report under, and what it says
    std::string description;
    std::pair<std::string, std::string> contact;  // see diag::contactField
};

// The contact is only sent as its own field, never as a file or on GitHub's public page.
using Fields = std::vector<std::pair<std::string, std::string>>;
Fields withContact(Fields fields, const Report& report) {
    if (!report.contact.second.empty()) {
        fields.push_back(report.contact);
    }
    return fields;
}

constexpr int kMaxAttachments = 5;
constexpr std::uintmax_t kMaxPictureFile = 64ull << 20;

std::string pictureName(int number) {
    return "picture-" + std::to_string(number) + ".jpg";
}

std::string textName(int number) {
    return "text-" + std::to_string(number) + ".txt";
}

// Text in the system's own 8-bit letters as UTF-8, so the user's name is found in it. Other text stays as it is.
std::vector<std::uint8_t> asUtf8(std::vector<std::uint8_t> text) {
#ifdef _WIN32
    const char* const from = reinterpret_cast<const char*>(text.data());
    const int size = static_cast<int>(text.size());
    const bool utf16 = size >= 2 && text[0] == 0xFF && text[1] == 0xFE;
    if (size == 0 || utf16 || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, from, size, nullptr, 0) > 0) {
        return text;
    }
    std::wstring wide(static_cast<std::size_t>(std::max(MultiByteToWideChar(CP_ACP, 0, from, size, nullptr, 0), 0)), L'\0');
    const int letters = static_cast<int>(wide.size());
    MultiByteToWideChar(CP_ACP, 0, from, size, wide.data(), letters);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(std::max(WideCharToMultiByte(CP_UTF8, 0, wide.data(), letters, nullptr, 0, nullptr, nullptr), 0)));
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), letters, reinterpret_cast<char*>(out.data()), static_cast<int>(out.size()), nullptr, nullptr);
    return out.empty() ? text : out;
#else
    return text;
#endif
}

// A file the player added as it is sent, or nothing when it is neither a picture nor text, or too large.
std::optional<ts2::diag::ZipFile> attachment(const fs::path& file, int number) {
    if (ts2::paths::foldedName(file.extension()) == ".txt") {
        auto data = readFile(file, kMaxText);
        if (!data || !ts2::diag::isText(*data)) {
            return std::nullopt;
        }
        data = asUtf8(std::move(*data));
        ts2::diag::maskUser(*data, ts2::diag::thisUser());
        return ts2::diag::ZipFile{textName(number), std::move(*data)};
    }
    const auto data = readFile(file, kMaxPictureFile);
    auto picture = data ? ts2::image::pictureAlone(*data) : std::vector<std::uint8_t>();
    return picture.empty() ? std::nullopt : std::optional(ts2::diag::ZipFile{pictureName(number), std::move(picture)});
}

std::optional<Report> readReport(const fs::path& folder, const std::string& fallbackVersion) {
    const ts2::diag::User user = ts2::diag::thisUser();
    Report r;
    r.version = fallbackVersion;
    const auto add = [&](const char* name, std::vector<std::uint8_t> data) {
        ts2::diag::maskUser(data, user);
        r.files.push_back({name, std::move(data)});
    };
    if (auto dump = readFile(folder / "neots2.dmp", kMaxSentDump)) {
        r.dump = true;
        add("neots2.dmp", std::move(*dump));
    }
    for (const char* name : {"crash.txt", "problem.txt"}) {
        auto text = readFile(folder / name, kMaxText);
        if (!text) {
            continue;
        }
        r.version = versionOf(*text, r.version);
        add(name, std::move(*text));
        const auto& masked = r.files.back().data;
        const std::string words(masked.begin(), masked.end());
        const bool problem = std::string_view(name) == "problem.txt";
        r.group = problem ? "Problem" : words.substr(0, std::min(words.find_first_of("\r\n"), std::size_t{100}));
        r.description = problem ? ts2::diag::problemDescription(words) : r.group;
    }
    if (auto text = readFile(folder / kDescription, kMaxText); text && !text->empty()) {
        add(kDescription, std::move(*text));
        r.description.assign(r.files.back().data.begin(), r.files.back().data.end());
    }
    if (r.files.empty()) {
        return std::nullopt;
    }
    if (const auto contact = readFile(folder / kContact, kMaxText)) {
        r.contact = ts2::diag::contactField(std::string(contact->begin(), contact->end()));
    }
    if (auto log = readFile(folder / "neots2.log", ts2::diag::kMaxLogBytes + kMaxText)) {
        add("neots2.log", ts2::diag::shortenedLog(std::move(*log), kLogHead, kLogTail));
    }
    for (int i = 1; i <= kMaxAttachments; ++i) {
        if (auto text = readFile(folder / textName(i), kMaxText)) {
            add(textName(i).c_str(), std::move(*text));
        }
        // Masking the user's name could damage a picture, and pictureAlone left no text in it.
        if (auto picture = readFile(folder / pictureName(i), kMaxPictureFile)) {
            r.files.push_back({pictureName(i), std::move(*picture)});
        }
    }
    return r;
}

// A boundary for a form that no file holds: 32 random hex digits.
std::string randomBoundary() {
    std::random_device random;
    std::string boundary = "----NeoTS2Report";
    for (int i = 0; i < 4; ++i) {
        char part[9];
        std::snprintf(part, sizeof part, "%08x", static_cast<unsigned>(random()));
        boundary += part;
    }
    return boundary;
}

std::string siteLink(std::string_view page) {
    return "https://" + std::string(ts2::diag::kReportDatabase) + ".bugsplat.com/" + std::string(page);
}

// The form BugSplat's feedback endpoint takes, for a report without a dump.
std::string feedbackForm(Report& report, const std::string& boundary) {
    std::vector<ts2::diag::FormFile> files;
    for (auto& file : report.files) {
        files.push_back({file.name, file.name, std::move(file.data)});
    }
    return ts2::diag::formBody(withContact({{"database", std::string(ts2::diag::kReportDatabase)},
                                            {"appName", std::string(ts2::diag::kReportApp)},
                                            {"appVersion", report.version},
                                            {"group", report.group},
                                            {"description", report.description}},
                                           report),
                               files, boundary);
}

// Whether a reply from one of the endpoints that take a whole report at once took it. One that
// names a status other than "success" didn't.
bool tookIt(const std::string& reply) {
    const std::string status = ts2::diag::jsonString(reply, "status");
    return status.empty() || status == "success";
}

std::string issuePage(const std::string& title, const std::string& body) {
    return std::string(ts2::diag::kIssuesPage) + "?title=" + ts2::diag::linkEncoded(title) + "&body=" + ts2::diag::linkEncoded(body);
}

// As much of what a player wrote as fits in a link, which Windows takes up to about 2,000 characters.
std::string fittingLink(std::string wrote) {
    if (ts2::diag::linkEncoded(wrote).size() <= kMaxInLink) {
        return wrote;
    }
    while (!wrote.empty() && ts2::diag::linkEncoded(wrote).size() > kMaxInLink) {
        // A whole character, not just a byte of it.
        while (wrote.size() > 1 && (static_cast<unsigned char>(wrote.back()) & 0xC0) == 0x80) {
            wrote.pop_back();
        }
        wrote.pop_back();
    }
    return wrote + "...";
}

// A report already sent keeps a note of it, so it isn't sent twice.
const fs::path kSentNote = "sent.txt";

// Sends on a worker thread, behind a small "Sending..." message. On Windows that message has
// Cancel, which stops before the next step, so a cancelled report is never committed.
struct Sending {
    std::atomic<bool> done{false}, cancelled{false};
    Sent sent;
};

#ifdef _WIN32

constexpr std::size_t kMaxResponse = 1 << 20;
constexpr int kTimeoutMs = 30'000;

std::wstring wide(const std::string& s) {
    if (s.empty()) {
        return {};
    }
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n > 0 ? n : 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// Closes a WinHTTP handle when it goes.
struct Handle {
    HINTERNET h = nullptr;
    ~Handle() {
        if (h) {
            WinHttpCloseHandle(h);
        }
    }
};

// The request being made, so Cancel can close it: WinHTTP then ends the call that is waiting on it.
// Whoever takes it out of here closes it, so it is closed once.
std::atomic<HINTERNET> inFlight{nullptr};
std::atomic<bool> aborted{false};  // Cancel may come before there is a request

struct InFlight {
    Handle& request;
    explicit InFlight(Handle& r) : request(r) { inFlight.store(r.h); }
    ~InFlight() {
        HINTERNET mine = request.h;
        if (!inFlight.compare_exchange_strong(mine, nullptr)) {
            request.h = nullptr;  // Cancel closed it
        }
    }
};

void abortRequest() {
    aborted = true;
    if (HINTERNET h = inFlight.exchange(nullptr)) {
        WinHttpCloseHandle(h);
    }
}

struct Response {
    DWORD status = 0;
    std::string body;
};

// One HTTPS request (nothing else is allowed). Nullopt when it couldn't be made at all.
std::optional<Response> request(const wchar_t* method, const std::string& url, const std::wstring& headers, std::string_view body) {
    const std::wstring link = wide(url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof parts;
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(link.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
        return std::nullopt;
    }
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    const std::wstring path = std::wstring(parts.lpszUrlPath, parts.dwUrlPathLength) +
                              (parts.lpszExtraInfo ? std::wstring(parts.lpszExtraInfo, parts.dwExtraInfoLength) : std::wstring());
    Handle session{WinHttpOpen(L"NeoTS2", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.h) {
        session.h = WinHttpOpen(L"NeoTS2", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session.h) {
        return std::nullopt;
    }
    WinHttpSetTimeouts(session.h, kTimeoutMs, kTimeoutMs, kTimeoutMs, kTimeoutMs);
    Handle connection{WinHttpConnect(session.h, host.c_str(), parts.nPort, 0)};
    Handle req{connection.h ? WinHttpOpenRequest(connection.h, method, path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                 WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                            : nullptr};
    const InFlight cancellable(req);
    if (aborted || !req.h || body.size() > MAXDWORD ||
        !WinHttpSendRequest(req.h, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                            headers.empty() ? 0 : static_cast<DWORD>(-1L), body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
                            static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0) ||
        !WinHttpReceiveResponse(req.h, nullptr)) {
        return std::nullopt;
    }
    Response r;
    DWORD size = sizeof r.status;
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &r.status, &size,
                        WINHTTP_NO_HEADER_INDEX);
    for (DWORD available = 0; WinHttpQueryDataAvailable(req.h, &available) && available > 0;) {
        std::string chunk(available, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(req.h, chunk.data(), available, &read) || read == 0) {
            break;
        }
        r.body.append(chunk, 0, read);
        if (r.body.size() > kMaxResponse) {
            break;  // not what these endpoints send
        }
    }
    return r;
}

std::string md5(const std::vector<std::uint8_t>& data) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    unsigned char digest[16] = {};
    const bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_MD5_ALGORITHM, nullptr, 0) == 0 &&
                    BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) == 0 &&
                    BCryptHashData(hash, const_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), 0) == 0 &&
                    BCryptFinishHash(hash, digest, sizeof digest, 0) == 0;
    if (hash) {
        BCryptDestroyHash(hash);
    }
    if (algorithm) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    std::string hex;
    for (const unsigned char b : digest) {
        static const char digits[] = "0123456789abcdef";
        hex += digits[b >> 4];
        hex += digits[b & 15];
    }
    return ok ? hex : std::string();
}

// The three steps BugSplat asks for: an upload link, the zip put there, then the upload committed.
Sent send(const fs::path& folder, const std::string& fallbackVersion, const std::atomic<bool>& cancelled) {
    Sent sent;
    auto report = readReport(folder, fallbackVersion);
    if (!report) {
        return sent;
    }
    if (!report->dump) {
        const std::string boundary = randomBoundary();
        const auto reply = request(L"POST", siteLink("post/feedback/"),
                                   wide("Content-Type: multipart/form-data; boundary=" + boundary + "\r\n"), feedbackForm(*report, boundary));
        sent.reached = reply.has_value();
        sent.ok = reply && reply->status == 200 && tookIt(reply->body);
        sent.crashId = sent.ok ? crashIdOf(reply->body) : std::string();
        return sent;
    }
    const std::string version = report->version;
    const auto zipped = ts2::diag::zip(report->files);
    if (zipped.empty()) {
        return sent;
    }
    using ts2::diag::linkEncoded;
    const std::string site = siteLink("api/");
    const auto asked = request(L"GET", site + "getCrashUploadUrl?database=" + linkEncoded(ts2::diag::kReportDatabase) +
                                           "&appName=" + linkEncoded(ts2::diag::kReportApp) + "&appVersion=" + linkEncoded(version) +
                                           "&crashPostSize=" + std::to_string(zipped.size()),
                               L"", "");
    sent.reached = asked.has_value();
    const std::string upload = asked && asked->status == 200 ? ts2::diag::jsonString(asked->body, "url") : std::string();
    if (upload.rfind("https://", 0) != 0 || cancelled) {
        return sent;
    }
    report->files.clear();
    const auto put = request(L"PUT", upload, L"Content-Type: application/octet-stream\r\n",
                             std::string_view(reinterpret_cast<const char*>(zipped.data()), zipped.size()));
    if (!put || put->status != 200) {
        sent.reached = put.has_value();
        return sent;
    }
    std::this_thread::sleep_for(std::chrono::seconds(1));  // BugSplat asks for a second between requests
    if (cancelled) {
        return sent;  // uploaded but not committed, so BugSplat doesn't process it
    }
    const std::string boundary = "----NeoTS2Report" + md5(zipped).substr(0, 16);
    const std::string form = ts2::diag::formBody(withContact({{"database", std::string(ts2::diag::kReportDatabase)},
                                                               {"appName", std::string(ts2::diag::kReportApp)},
                                                               {"appVersion", version},
                                                               {"crashType", "Windows.Native"},
                                                               {"crashTypeId", "1"},
                                                               {"description", report->description},
                                                               {"s3key", upload},
                                                               {"md5", md5(zipped)}},
                                                              *report),
                                                  boundary);
    const auto committed = request(L"POST", site + "commitS3CrashUpload",
                                   wide("Content-Type: multipart/form-data; boundary=" + boundary + "\r\n"), form);
    sent.reached = committed.has_value();
    if (!committed || committed->status != 200) {
        return sent;
    }
    sent.ok = true;
    sent.crashId = crashIdOf(committed->body);
    return sent;
}

void sendShowingProgress(const fs::path& folder, const std::string& version, Sending& state) {
    std::thread worker([&] {
        state.sent = send(folder, version, state.cancelled);
        state.done = true;
    });
    TASKDIALOGCONFIG config{};
    config.cbSize = sizeof config;
    config.hInstance = GetModuleHandleW(nullptr);
    config.dwFlags = TDF_SHOW_MARQUEE_PROGRESS_BAR | TDF_CALLBACK_TIMER | TDF_SIZE_TO_CONTENT;
    config.pszWindowTitle = L"NeoTS2";
    config.pszMainIcon = MAKEINTRESOURCEW(1);
    config.pszMainInstruction = L"Sending the report";
    config.pszContent = L"This takes a few seconds.";
    config.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    config.lpCallbackData = reinterpret_cast<LONG_PTR>(&state);
    config.pfCallback = [](HWND window, UINT note, WPARAM button, LPARAM, LONG_PTR data) -> HRESULT {
        auto& s = *reinterpret_cast<Sending*>(data);
        if (note == TDN_CREATED) {
            SendMessageW(window, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 0);
        } else if (note == TDN_TIMER && s.done) {
            SendMessageW(window, TDM_CLICK_BUTTON, IDCANCEL, 0);
        } else if (note == TDN_BUTTON_CLICKED && button == IDCANCEL && !s.done) {
            s.cancelled = true;
            abortRequest();
        }
        return S_OK;
    };
    TaskDialogIndirect(&config, nullptr, nullptr, nullptr);
    worker.join();  // after a cancel this is quick: the request's handle was closed
}

#else

// One POST: to BugSplat's endpoint for the crash catcher's minidumps with the other files beside the
// dump, or without a dump to the one for feedback.
Sent send(const fs::path& folder, const std::string& fallbackVersion, const std::atomic<bool>&) {
    Sent sent;
    auto report = readReport(folder, fallbackVersion);
    if (!report) {
        return sent;
    }
    const std::string boundary = randomBoundary();
    std::string form;
    if (report->dump) {
        std::vector<ts2::diag::FormFile> files;
        for (auto& file : report->files) {
            files.push_back({files.empty() ? "upload_file_minidump" : file.name, file.name, std::move(file.data)});
        }
        form = ts2::diag::formBody(withContact({{"database", std::string(ts2::diag::kReportDatabase)},
                                                {"product", std::string(ts2::diag::kReportApp)},
                                                {"version", report->version},
                                                {"format", "minidump"}},
                                               *report),
                                   files, boundary);
    } else {
        form = feedbackForm(*report, boundary);
    }
    const auto reply = post(siteLink(report->dump ? "post/bp/crash/crashpad.php" : "post/feedback/"),
                            "multipart/form-data; boundary=" + boundary, form);
    sent.reached = reply.has_value();
    sent.ok = reply && tookIt(*reply);
    sent.crashId = reply ? crashIdOf(*reply) : std::string();
    return sent;
}

void sendShowingProgress(const fs::path& folder, const std::string& version, Sending& state) {
    std::thread worker([&] {
        state.sent = send(folder, version, state.cancelled);
        state.done = true;
    });
    showWhile("Sending the report", "This takes a few seconds.", state.done);
    worker.join();
}

#endif

} // namespace

bool holdsDump(const fs::path& folder) {
    std::error_code ec;
    const fs::path dump = folder / "neots2.dmp";
    return !folder.empty() && fs::is_regular_file(dump, ec) && fs::file_size(dump, ec) <= kMaxSentDump && !ec;
}

bool canSend(const fs::path& folder) {
#ifndef _WIN32
    if (!hasCatcher()) {
        return false;  // sending is part of the catcher there
    }
#endif
    std::error_code ec;
    return !folder.empty() &&
           (holdsDump(folder) || fs::is_regular_file(folder / "crash.txt", ec) || fs::is_regular_file(folder / "problem.txt", ec));
}

bool startSending(const fs::path& folder) {
#ifdef _WIN32
    wchar_t exe[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, exe, MAX_PATH) == 0) {
        return false;
    }
    std::wstring command = L"\"" + std::wstring(exe) + L"\" --send-report \"" + folder.wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    AllowSetForegroundWindow(ASFW_ANY);  // its windows can come to the front, as this program can now
    if (!CreateProcessW(exe, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
#else
    const std::string exe = ownExecutable().string();
    const std::string report = folder.string();
    if (exe.empty() || !hasCatcher()) {
        return false;  // without the catcher there is nothing to send this way
    }
    // The program itself with its arguments, no shell, so nothing in the folder's name is run.
    std::string sendFlag = "--send-report";
    std::vector<char*> args{const_cast<char*>(exe.c_str()), sendFlag.data(), const_cast<char*>(report.c_str()), nullptr};
    pid_t child = 0;
    return posix_spawn(&child, exe.c_str(), nullptr, nullptr, args.data(), environ) == 0;
#endif
}

namespace {
struct RemoveAtEnd {
    fs::path file;
    ~RemoveAtEnd() {
        std::error_code ec;
        fs::remove(file, ec);
    }
};
}

int sendAndTell(const fs::path& folder, const std::string& version) {
    std::error_code ec;
    if (fs::exists(folder / kSentNote, ec)) {
        choose("This report was already sent", "Thank you, it reached us before.", {"Close"});
        return 0;
    }
    const bool problem = fs::exists(folder / "problem.txt", ec);
    const auto text = readFile(folder / (problem ? "problem.txt" : kDescription), kMaxText);
    std::string wrote = text ? ts2::diag::problemDescription(std::string(text->begin(), text->end())) : std::string();
    const RemoveAtEnd contact{folder / kContact};
    if (!problem && canSend(folder)) {
        const auto answer = askWhatHappened({wrote, std::string()});
        if (!answer) {
            return 1;  // the tester chose not to send it
        }
        wrote = answer->wrote;
        std::ofstream(folder / kDescription, std::ios::binary) << wrote;
        std::ofstream(folder / kContact, std::ios::binary) << answer->contact;
    }
    const bool described = wrote.find_first_not_of(" \t\n") != std::string::npos;
    wrote = fittingLink(ts2::diag::withoutUser(wrote, ts2::diag::thisUser()));
    const std::string title = problem ? "Problem" : "Crash";
    const std::string files = std::string(problem ? "problem.txt" : "crash.txt") +
                              (holdsDump(folder) ? ", neots2.log and neots2.dmp" : " and neots2.log") +
                              (fs::exists(folder / pictureName(1), ec) || fs::exists(folder / textName(1), ec) ? ", and the files you added," : "");
    const auto askOnGitHub = [&] {
        openLink(issuePage(title + " report", "**Description:**\n" + wrote +
                                                  "\n\n\nPlease attach " + files + " from the folder that opened.\n"));
        fs::remove(contact.file, ec);  // not among the files to attach, as GitHub's page is public
        openFolder(folder);
    };
    if (!canSend(folder)) {
        const int choice = choose("This report can't be sent from here", "It is still saved on this computer.",
                                  {"Report on GitHub instead\nOpens a new report in your browser, and the saved files to add to it.", "Close"});
        if (choice == 0) {
            askOnGitHub();
        }
        return 1;
    }
    for (int tries = 0; tries < 5; ++tries) {
        Sending state;
        sendShowingProgress(folder, version, state);
        if (state.sent.ok) {
            std::ofstream(folder / kSentNote) << "crashId=" << state.sent.crashId << "\n";
            const std::string id = state.sent.crashId.empty() ? std::string() : " (report #" + state.sent.crashId + ")";
            const int choice = choose("Thank you", "The report was sent" + id + ".\nIt helps fix the problem.",
                                      {described ? "Post it on GitHub too\nOpens a page in your browser, where we can answer you. Optional."
                                                 : "Tell us more on GitHub\nOpens a page in your browser to say what you were doing. Optional.",
                                       "Close"});
            if (choice == 0) {
                // As code, as GitHub makes a plain #12 a link to its own issue 12.
                const std::string number = state.sent.crashId.empty() ? std::string() : "\n\nReport `#" + state.sent.crashId + "`\n";
                openLink(issuePage(title + id, "**Description:**\n" + wrote + number));
            }
            return 0;
        }
        if (state.cancelled) {
            return 1;  // the tester chose not to send it
        }
        const std::string why = state.sent.reached ? "The report service didn't take it just now. It may be busy."
                                                   : "Maybe there's no internet connection right now.";
        const int choice = choose("The report couldn't be sent", why + "\nThe report is still saved on this computer.",
                                  {"Try again", "Report on GitHub instead\nOpens a new report in your browser, and the saved files to add to it.",
                                   "Close"});
        if (choice == 1) {
            askOnGitHub();
        }
        if (choice != 0) {
            return 1;
        }
    }
    return 1;
}

namespace {

// The crash dump of the run that wrote `log` (a file name in `logs`), empty when there is none: from
// that run's crash report, or the one waiting for a run that stopped responding.
fs::path dumpOfRun(const fs::path& logs, const std::string& log) {
    constexpr std::uintmax_t kMaxLog = ts2::diag::kMaxLogBytes + kMaxText;
    const auto whole = readFile(logs / log, kMaxLog);
    if (!whole || whole->empty()) {
        return {};
    }
    std::error_code ec;
    for (fs::directory_iterator it(logs, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = ts2::diag::utf8(it->path().filename());
        if (ts2::diag::isReportFolderName(name) && holdsDump(it->path())) {
            // The report's log was copied as the run ended, so the run's own log starts the same.
            const auto copied = readFile(it->path() / "neots2.log", kMaxLog);
            if (copied && !copied->empty() && copied->size() <= whole->size() && std::equal(copied->begin(), copied->end(), whole->begin())) {
                return it->path() / "neots2.dmp";
            }
        } else if (ts2::diag::isMarkerName(name)) {
            const auto marker = readFile(it->path(), kMaxText);
            const std::string text = marker ? std::string(marker->begin(), marker->end()) : std::string();
            const fs::path dump = hangDump(it->path());
            std::error_code missing;
            if (text.find("log=" + log) != std::string::npos && fs::is_regular_file(dump, missing)) {
                return dump;
            }
        }
    }
    return {};
}

} // namespace

int reportProblem(const fs::path& logs, const std::string& wrote, const std::string& contact, const std::vector<fs::path>& attachments, bool ask,
                  const std::string& version) {
    std::vector<ts2::diag::ZipFile> sendable;
    std::string unreadable;
    for (const fs::path& file : attachments) {
        if (sendable.size() >= kMaxAttachments) {
            break;
        }
        if (auto ready = attachment(file, static_cast<int>(sendable.size()) + 1)) {
            sendable.push_back(std::move(*ready));
        } else {
            unreadable += "\n" + ts2::diag::utf8(file.filename());
        }
    }
    if (!unreadable.empty() &&
        choose("Some files can't be sent", "These are too large, or aren't pictures or text:" + unreadable, {"Send the report without them", "Don't send"}) != 0) {
        return 1;
    }
    Answer answer{wrote, contact};
    if (ask) {
        const auto asked = askWhatHappened({std::string(), contact});
        if (!asked) {
            return 1;  // the player chose not to send it
        }
        answer = {asked->wrote.empty() ? wrote : asked->wrote + "\n\n" + wrote, asked->contact};
    }
    // The names sort by date and time.
    std::error_code ec;
    std::string newest;
    for (fs::directory_iterator it(logs, ec), end; it != end; it.increment(ec)) {
        const std::string name = ts2::diag::utf8(it->path().filename());
        if (ts2::diag::isLogName(name)) {
            newest = std::max(newest, name);
        }
    }
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char stamp[32], time[32];
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &local);
    std::strftime(time, sizeof time, "%Y-%m-%d %H:%M:%S", &local);
    const fs::path folder = logs / ("problem-" + std::string(stamp));
    fs::create_directories(folder, ec);
    if (!newest.empty()) {
        fs::copy_file(logs / newest, folder / "neots2.log", fs::copy_options::overwrite_existing, ec);
        const fs::path found = dumpOfRun(logs, newest);
        if (auto dump = found.empty() ? std::nullopt : readFile(found, kMaxSentDump)) {
            ts2::diag::maskUser(*dump, ts2::diag::thisUser());
            std::ofstream(folder / "neots2.dmp", std::ios::binary)
                .write(reinterpret_cast<const char*>(dump->data()), static_cast<std::streamsize>(dump->size()));
        }
    }
    for (const auto& file : sendable) {
        std::ofstream(folder / file.name, std::ios::binary)
            .write(reinterpret_cast<const char*>(file.data.data()), static_cast<std::streamsize>(file.data.size()));
    }
    std::ofstream(folder / "problem.txt") << ts2::diag::problemText(ts2::diag::withoutUser(answer.wrote, ts2::diag::thisUser()), version, time);
    if (!answer.contact.empty()) {
        std::ofstream(folder / kContact, std::ios::binary) << answer.contact;
    }
    return sendAndTell(folder, version);
}

namespace {
bool offersAllowed = true;
}

void allowOffers(bool allowed) {
    offersAllowed = allowed;
}

void offerReport(const std::string& heading, const std::string& text, const std::string& what, const fs::path& logs) {
    if (!offersAllowed || logs.empty()) {
        return;
    }
    offersAllowed = false;  // once in a run
    const WaitsForPlayer waits;
    if (choose(heading, text, {"Report it\nSends this and the log to the NeoTS2 developers.", "Keep playing"}) != 0) {
        return;
    }
#ifdef _WIN32
    AllowSetForegroundWindow(ASFW_ANY);
#endif
    const std::string exe = ts2::diag::utf8(ownExecutable()), folder = ts2::diag::utf8(logs);
    const char* args[] = {exe.c_str(), "--log-folder", folder.c_str(), "--ask", "--report-problem", what.c_str(), nullptr};
    SDL_Process* copy = SDL_CreateProcess(args, false);
    if (copy == nullptr) {
        ts2::diag::warning("the report couldn't be started");
    }
    SDL_DestroyProcess(copy);  // it goes on by itself
}

} // namespace app::crash
