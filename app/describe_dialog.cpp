#include "describe_dialog.hpp"

#ifdef _WIN32

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <iterator>

namespace app::crash {

namespace {

constexpr int kMostTyped = 2000;  // characters
constexpr int kMostContact = 200;
constexpr int kText = 100, kHeading = 101, kContact = 102;

// Sizes at 100% scaling, in pixels.
constexpr int kWidth = 420, kMargin = 12, kHeadingHeight = 24, kNoteHeight = 18, kTextHeight = 110;
constexpr int kButtonWidth = 88, kButtonHeight = 26, kFooter = 2 * kMargin + kButtonHeight;
constexpr int kLineHeight = 24;
constexpr int kHeight = kMargin + kHeadingHeight + kNoteHeight + kMargin / 2 + kTextHeight + kMargin + kNoteHeight + kLineHeight + kMargin + kFooter;

struct Question {
    std::wstring wrote, contact;
    HFONT font = nullptr, headingFont = nullptr;
    int dpi = 96;
    int scaled(int pixels) const { return MulDiv(pixels, dpi, 96); }
};

void addControls(HWND window, Question& q) {
    q.dpi = static_cast<int>(GetDpiForWindow(window));
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof metrics;
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof metrics, &metrics, 0, static_cast<UINT>(q.dpi));
    q.font = CreateFontIndirectW(&metrics.lfMessageFont);
    metrics.lfMessageFont.lfHeight = metrics.lfMessageFont.lfHeight * 4 / 3;
    q.headingFont = CreateFontIndirectW(&metrics.lfMessageFont);

    const auto add = [&](const wchar_t* kind, const wchar_t* text, DWORD style, DWORD edge, int id, int x, int y, int w, int h) {
        HWND control = CreateWindowExW(edge, kind, text, WS_CHILD | WS_VISIBLE | style, q.scaled(x), q.scaled(y), q.scaled(w), q.scaled(h), window,
                                       reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(id == kHeading ? q.headingFont : q.font), TRUE);
        return control;
    };
    const int inside = kWidth - 2 * kMargin;
    int y = kMargin;
    add(L"STATIC", L"What were you doing?", 0, 0, kHeading, kMargin, y, inside, kHeadingHeight);
    y += kHeadingHeight;
    add(L"STATIC", L"It helps us find the problem. You can also leave it empty.", 0, 0, -1, kMargin, y, inside, kNoteHeight);
    y += kNoteHeight + kMargin / 2;
    HWND text = add(L"EDIT", q.wrote.c_str(), WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN, WS_EX_CLIENTEDGE, kText,
                    kMargin, y, inside, kTextHeight);
    SendMessageW(text, EM_LIMITTEXT, kMostTyped, 0);
    y += kTextHeight + kMargin;
    add(L"STATIC", L"Email, or your Reddit or Discord name, if you'd like a reply (optional)", 0, 0, -1, kMargin, y, inside, kNoteHeight);
    y += kNoteHeight;
    HWND contact = add(L"EDIT", q.contact.c_str(), WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, kContact, kMargin, y, inside, kLineHeight);
    SendMessageW(contact, EM_LIMITTEXT, kMostContact, 0);
    y = kHeight - kMargin - kButtonHeight;
    add(L"BUTTON", L"Send", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, IDOK, kWidth - 2 * kMargin - 2 * kButtonWidth + kMargin / 2, y, kButtonWidth,
        kButtonHeight);
    add(L"BUTTON", L"Cancel", WS_TABSTOP, 0, IDCANCEL, kWidth - kMargin - kButtonWidth, y, kButtonWidth, kButtonHeight);
}

// Sizes the window for its contents and puts it in the middle of its screen, in front.
void place(HWND window, const Question& q) {
    RECT r{0, 0, q.scaled(kWidth), q.scaled(kHeight)};
    AdjustWindowRectExForDpi(&r, static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)), FALSE,
                             static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE)), static_cast<UINT>(q.dpi));
    MONITORINFO screen{};
    screen.cbSize = sizeof screen;
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY), &screen);
    const int w = r.right - r.left, h = r.bottom - r.top;
    SetWindowPos(window, HWND_TOPMOST, (screen.rcWork.left + screen.rcWork.right - w) / 2, (screen.rcWork.top + screen.rcWork.bottom - h) / 2, w, h,
                 SWP_NOACTIVATE);
    SetForegroundWindow(window);
}

INT_PTR CALLBACK answer(HWND window, UINT message, WPARAM wide, LPARAM data) {
    auto* q = reinterpret_cast<Question*>(GetWindowLongPtrW(window, DWLP_USER));
    switch (message) {
    case WM_INITDIALOG:
        q = reinterpret_cast<Question*>(data);
        SetWindowLongPtrW(window, DWLP_USER, data);
        SetWindowTextW(window, L"NeoTS2");
        addControls(window, *q);
        place(window, *q);
        SetFocus(GetDlgItem(window, kText));
        SendDlgItemMessageW(window, kText, EM_SETSEL, q->wrote.size(), static_cast<LPARAM>(q->wrote.size()));  // at the end
        return FALSE;  // the focus is set
    case WM_ERASEBKGND: {
        // White above, the buttons on the system's grey, as in Windows' own messages.
        RECT r{};
        GetClientRect(window, &r);
        RECT footer = r;
        footer.top = r.bottom = r.bottom - (q ? q->scaled(kFooter) : 0);
        FillRect(reinterpret_cast<HDC>(wide), &r, GetSysColorBrush(COLOR_WINDOW));
        FillRect(reinterpret_cast<HDC>(wide), &footer, GetSysColorBrush(COLOR_BTNFACE));
        SetWindowLongPtrW(window, DWLP_MSGRESULT, TRUE);
        return TRUE;
    }
    case WM_CTLCOLORSTATIC:
        SetBkColor(reinterpret_cast<HDC>(wide), GetSysColor(COLOR_WINDOW));
        SetTextColor(reinterpret_cast<HDC>(wide),
                     GetDlgCtrlID(reinterpret_cast<HWND>(data)) == kHeading ? RGB(0, 51, 153) : GetSysColor(COLOR_WINDOWTEXT));
        return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_WINDOW));
    case WM_COMMAND:
        if (LOWORD(wide) == IDOK) {
            wchar_t typed[kMostTyped + 1] = {};
            q->wrote.assign(typed, GetDlgItemTextW(window, kText, typed, static_cast<int>(std::size(typed))));
            q->contact.assign(typed, GetDlgItemTextW(window, kContact, typed, kMostContact + 1));
            EndDialog(window, IDOK);
            return TRUE;
        }
        if (LOWORD(wide) == IDCANCEL) {
            EndDialog(window, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    default:
        return FALSE;
    }
}

std::wstring wideOf(const std::string& text) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(std::max(n, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n);
    return out;
}

std::string utf8Of(const std::wstring& text) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(std::max(n, 0)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}

} // namespace

std::optional<Answer> askWhatHappened(const Answer& answered) {
    Question q;
    q.wrote = wideOf(answered.wrote);
    q.contact = wideOf(answered.contact);
    for (std::size_t i = 0; (i = q.wrote.find(L'\n', i)) != std::wstring::npos; i += 2) {
        q.wrote.insert(i, 1, L'\r');  // the text box needs both
    }
    // An empty window, filled in by addControls. The three words after it are no menu, the usual
    // window class and no title.
    struct {
        DLGTEMPLATE window;
        WORD none[3];
    } blank{};
    blank.window.style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    blank.window.dwExtendedStyle = WS_EX_DLGMODALFRAME | WS_EX_TOPMOST;
    const INT_PTR result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &blank.window, nullptr, answer, reinterpret_cast<LPARAM>(&q));
    DeleteObject(q.font);
    DeleteObject(q.headingFont);
    if (result == IDCANCEL) {
        return std::nullopt;
    }
    std::erase(q.wrote, L'\r');
    return Answer{utf8Of(q.wrote), utf8Of(q.contact)};  // as they were when the window couldn't be shown
}

} // namespace app::crash

#else

namespace app::crash {

std::optional<Answer> askWhatHappened(const Answer& answer) {
    return answer;
}

} // namespace app::crash

#endif
