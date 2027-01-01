// NeoTS2's launcher: finds the game's installs and save folders and starts NeoTS2 with them.
// It never opens the game's files and draws with SDL's 2D renderer, so it still opens when the
// game data or the graphics driver are broken.
#include "launcher/launcher_style.hpp"
#include "launcher/launcher_ui.hpp"
#include "launcher/running_games.hpp"
#include "paths/names.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_sdlrenderer3.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <string_view>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// clang-format off
#include <commctrl.h>
#include <delayimp.h>
// clang-format on

// Version 6 of the common controls, for the current look of task dialogs and of SDL's messages, as
// in the game.
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

namespace {

#ifdef _WIN32
// A message in the same task dialog the game uses (app/message_box.cpp): a fixed width of 240
// dialog units with room around the text. It needs no SDL.
void showMessage(const std::wstring& text, PCWSTR icon = TD_ERROR_ICON) {
    TASKDIALOGCONFIG config{};
    config.cbSize = sizeof(config);
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION;
    config.dwCommonButtons = TDCBF_OK_BUTTON;
    config.pszWindowTitle = L"NeoTS2";
    config.pszMainIcon = icon;
    config.pszContent = text.c_str();
    config.cxWidth = 240;
    if (FAILED(TaskDialogIndirect(&config, nullptr, nullptr, nullptr))) {
        MessageBoxW(nullptr, text.c_str(), L"NeoTS2", MB_OK | (icon == TD_ERROR_ICON ? MB_ICONERROR : MB_ICONINFORMATION));
    }
}

std::wstring wideFrom(const std::string& utf8) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    std::wstring text(static_cast<std::size_t>(n > 1 ? n - 1 : 0), L'\0');
    if (n > 1) {
        MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, text.data(), n);
    }
    return text;
}

// What the player should do when files the launcher needs aren't beside it, or nothing when all
// are there. Running it from inside its zip leaves them out, and so can an antivirus.
std::wstring missingFilesProblem() {
    wchar_t exe[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return {};
    }
    const std::filesystem::path folder = std::filesystem::path(exe).parent_path();
    std::wstring missing;
    std::error_code error;
    for (const wchar_t* name : {L"SDL3.dll", L"neots2.exe", L"shaders"}) {
        if (!std::filesystem::exists(folder / name, error)) {
            missing += std::wstring(L"\n    ") + name;
        }
    }
    if (missing.empty()) {
        return {};
    }
    // Windows runs a program from inside a zip by unpacking it alone into the temporary folder.
    wchar_t temp[MAX_PATH] = {};
    const DWORD tempLength = GetTempPathW(MAX_PATH, temp);
    if (tempLength > 0 && tempLength < MAX_PATH &&
        ts2::paths::spelledWithin(folder, std::filesystem::path(temp))) {
        return L"NeoTS2 can't start from inside its zip file.\n\n"
               L"Right-click the zip and choose Extract All. Then open the extracted folder and start "
               L"neots2-launcher.exe from there.";
    }
    return L"Some of NeoTS2's files are missing next to the launcher:\n" + missing +
           L"\n\nExtract the whole zip again, into a folder of its own. If the files go missing again, your "
           L"antivirus may be removing them. Add the NeoTS2 folder to its exceptions, then extract the zip again.";
}

// SDL3.dll is loaded when the launcher first uses it (see CMakeLists.txt), so a launcher started
// without it can still say why instead of failing with Windows' own error.
FARPROC WINAPI onDelayLoadFailure(unsigned notice, PDelayLoadInfo) {
    if (notice == dliFailLoadLib || notice == dliFailGetProc) {
        std::wstring problem = missingFilesProblem();
        if (problem.empty()) {
            problem = L"SDL3.dll next to the launcher couldn't be loaded. Extract the whole zip again.";
        }
        showMessage(problem);
        ExitProcess(1);
    }
    return nullptr;
}
#endif

// A message for the player, in UTF-8: the task dialog on Windows, SDL's message box elsewhere.
void tell(const std::string& text, bool error) {
#ifdef _WIN32
    showMessage(wideFrom(text), error ? TD_ERROR_ICON : TD_INFORMATION_ICON);
#else
    SDL_ShowSimpleMessageBox(error ? SDL_MESSAGEBOX_ERROR : SDL_MESSAGEBOX_INFORMATION, "NeoTS2", text.c_str(), nullptr);
#endif
}

// The launcher's settings, kept on this computer next to NeoTS2's logs because they hold its
// paths. Empty when there is no such folder.
std::filesystem::path settingsFile() {
#ifdef _WIN32
    wchar_t local[MAX_PATH] = {};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        return std::filesystem::path(local) / L"NeoTS2" / L"launcher-settings.txt";
    }
#endif
    std::filesystem::path file;
    if (char* data = SDL_GetPrefPath(nullptr, "NeoTS2")) {
        if (const auto folder = ts2::paths::pathFromUtf8(data)) {
            file = *folder / "launcher-settings.txt";
        }
        SDL_free(data);
    }
    return file;
}

// On macOS, a warning when the app runs from the temporary copy macOS makes of an app opened
// where it was downloaded or unzipped. Empty elsewhere.
std::string temporaryCopyWarning() {
#ifdef __APPLE__
    const char* base = SDL_GetBasePath();
    if (base != nullptr && std::string_view(base).find("/AppTranslocation/") != std::string_view::npos) {
        return "macOS is running NeoTS2 from a temporary copy because the app hasn't been moved since it was "
               "downloaded. Quit, move NeoTS2 to your Applications folder and open it from there.";
    }
#endif
    return {};
}

// The display's scale where the window is (1.5 at 150%).
float displayScale(SDL_Window* window) {
    const float scale = SDL_GetDisplayContentScale(SDL_GetDisplayForWindow(window));
    return scale > 0.0f ? scale : 1.0f;
}

// Builds the fonts and sizes for a display scale, replacing any built before.
ts2::launcher::LauncherFonts restyle(float scale) {
    ImGui::GetIO().Fonts->Clear();
    ImGui::GetStyle() = ImGuiStyle();
    return ts2::launcher::applyStyle(scale);
}

// The size the launcher's contents ask for, at least kMinWidth wide. ImGui's own auto-fit can't be
// used, as it never grows a window past the current SDL window. The height comes from ImGui's
// ContentSizeIdeal, an internal field, so check it still means this after an ImGui update.
ImVec2 neededSize(const ts2::launcher::LauncherState& state, float scale) {
    constexpr float kMinWidth = 760.0f;
    const ImVec2 padding = ImGui::GetStyle().WindowPadding;
    const float width = std::max({state.contentWidth + padding.x, state.playRowWidth + padding.x * 2, kMinWidth * scale});
    return ImVec2(width, state.contentHeight + padding.y * 2);
}

// The display's usable area (the screen without the taskbar), and the window's frame around its
// contents.
struct Room {
    SDL_Rect usable{};
    int top = 0, left = 0, bottom = 0, right = 0;

    int maxWidth() const { return std::max(usable.w - left - right, 1); }
    int maxHeight() const { return std::max(usable.h - top - bottom, 1); }
};

Room roomFor(SDL_Window* window) {
    Room room;
    SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &room.usable);
#ifdef __APPLE__
    room.top = 32;  // SDL can't say how tall a macOS title bar is, and none is taller
#else
    SDL_GetWindowBordersSize(window, &room.top, &room.left, &room.bottom, &room.right);
#endif
    return room;
}

// Sizes the window to what its contents need, inside the display's usable area. The first time
// it also centres the window there.
void fitWindow(SDL_Window* window, ImVec2 needed, bool centre) {
    const Room room = roomFor(window);
    const SDL_Rect& usable = room.usable;
    const int width = std::min(static_cast<int>(std::ceil(needed.x)), room.maxWidth());
    const int height = std::min(static_cast<int>(std::ceil(needed.y)), room.maxHeight());
    int oldWidth = 0;
    int oldHeight = 0;
    SDL_GetWindowSize(window, &oldWidth, &oldHeight);
    const bool resized = width != oldWidth || height != oldHeight;
    if (resized) {
        SDL_SetWindowSize(window, width, height);
    }
    if (centre) {
        // SDL's own centring leaves the frame out, so a tall window's title bar would go off the screen.
        SDL_SetWindowPosition(window, usable.x + room.left + (room.maxWidth() - width) / 2, usable.y + room.top + (room.maxHeight() - height) / 2);
        return;
    }
    if (!resized) {
        return;  // where the player put the window is their choice
    }
    // A window that grew past the bottom of the screen moves up so all of it shows.
    int x = 0;
    int y = 0;
    SDL_GetWindowPosition(window, &x, &y);
    const int bottom = usable.y + usable.h - room.bottom;
    if (y + height > bottom) {
        SDL_SetWindowPosition(window, x, std::max(usable.y + room.top, bottom - height));
    }
}

SDL_Point sizeOf(SDL_Window* window) {
    SDL_Point size{};
    SDL_GetWindowSize(window, &size.x, &size.y);
    return size;
}

void limitSize(SDL_Window* window, const ts2::launcher::LauncherState& state) {
    const Room room = roomFor(window);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float width = std::max(state.playRowWidth, state.rightWidth + style.ScrollbarSize) + style.WindowPadding.x * 2;
    const float height = std::min(state.contentHeight, state.footerHeight + ImGui::GetFontSize() * 14) + style.WindowPadding.y * 2;
    const int wide = std::min(static_cast<int>(std::ceil(width)), room.maxWidth()), tall = std::min(static_cast<int>(std::ceil(height)), room.maxHeight());
    int oldWide = 0;
    int oldTall = 0;
    SDL_GetWindowMinimumSize(window, &oldWide, &oldTall);
    if (wide != oldWide || tall != oldTall) {
        SDL_SetWindowMinimumSize(window, wide, tall);
    }
}

// SDL picks a GPU-backed 2D renderer when it can. Software drawing always works.
SDL_Renderer* createRenderer(SDL_Window* window) {
    if (SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr)) {
        return renderer;
    }
    return SDL_CreateRenderer(window, SDL_SOFTWARE_RENDERER);
}

class LauncherWindow {
public:
    LauncherWindow(SDL_Window* window, SDL_Renderer* renderer, ts2::launcher::LauncherState& state)
        : window_(window), renderer_(renderer), state_(state), scale_(displayScale(window)), fonts_(restyle(scale_)) {
        ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
        ImGui_ImplSDLRenderer3_Init(renderer);
        SDL_AddEventWatch(redrawWhileResized, this);
    }
    ~LauncherWindow() {
        SDL_RemoveEventWatch(redrawWhileResized, this);
        ImGui_ImplSDLRenderer3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
    }
    LauncherWindow(const LauncherWindow&) = delete;
    LauncherWindow& operator=(const LauncherWindow&) = delete;

    void followScale();
    void draw();

private:
    // Windows keeps the main loop waiting while the player drags the window's edge.
    static bool SDLCALL redrawWhileResized(void* self, SDL_Event* event) {
        auto& window = *static_cast<LauncherWindow*>(self);
        if (event->type == SDL_EVENT_WINDOW_EXPOSED && SDL_IsMainThread() && window.shown() && !window.drawing_) {
            window.draw();
        }
        return true;
    }
    bool shown() const { return frame_ > kLayoutFrames; }
    void drawContents();
    void fit();

    // ImGui works out a window's size over its first two frames, and the columns' widths in a third.
    static constexpr int kLayoutFrames = 3;
    SDL_Window* window_;
    SDL_Renderer* renderer_;
    ts2::launcher::LauncherState& state_;
    float scale_;
    ts2::launcher::LauncherFonts fonts_;
    int frame_ = 0;
    bool drawing_ = false;
    SDL_Point fitted_{};  // the size the launcher gave the window, so any other is the player's
    ImVec2 needed_{};
};

void LauncherWindow::followScale() {
    if (displayScale(window_) == scale_) {
        return;
    }
    scale_ = displayScale(window_);
    ImGui_ImplSDLRenderer3_DestroyFontsTexture();
    fonts_ = restyle(scale_);
    ImGui_ImplSDLRenderer3_CreateFontsTexture();
    if (!state_.ownSize) {
        fitted_ = sizeOf(window_);
    }
}

// The contents fill the window, or sit in the middle of one that is larger than they need. Contents taller than the
// window scroll above the Play row.
void LauncherWindow::drawContents() {
    const ImGuiViewport* view = ImGui::GetMainViewport();
    ImVec2 at = view->WorkPos, size = view->WorkSize;
    if (state_.ownSize) {
        size = ImVec2(std::min(size.x, std::ceil(needed_.x)), std::min(size.y, std::ceil(needed_.y)));
        at.x += std::floor((view->WorkSize.x - size.x) / 2);
        at.y += std::floor((view->WorkSize.y - size.y) / 2);
    }
    ImGui::SetNextWindowPos(at);
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("NeoTS2", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    state_.maxWidth = state_.ownSize ? view->WorkSize.x : static_cast<float>(roomFor(window_).maxWidth());
    ts2::launcher::drawLauncher(state_, window_, fonts_);
    needed_ = neededSize(state_, scale_);
    ImGui::End();
}

void LauncherWindow::fit() {
    if (frame_ < kLayoutFrames) {
        return;
    }
    if (!state_.ownSize) {
        fitWindow(window_, needed_, frame_ == kLayoutFrames);
    }
    limitSize(window_, state_);
    if (frame_ == kLayoutFrames) {
        SDL_ShowWindow(window_);
    }
    if (!state_.ownSize) {
        SDL_SyncWindow(window_);
        fitted_ = sizeOf(window_);
    }
}

void LauncherWindow::draw() {
    drawing_ = true;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window_);
    const SDL_Point size = sizeOf(window_);
    if (shown() && (flags & SDL_WINDOW_MINIMIZED) == 0) {
        state_.ownSize = (flags & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN)) != 0 || size.x != fitted_.x || size.y != fitted_.y;
    }
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    drawContents();
    ImGui::Render();
    if ((flags & SDL_WINDOW_MINIMIZED) == 0) {
        fit();
        frame_ = std::min(frame_ + 1, kLayoutFrames + 1);
    }

    const ImVec4& back = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    SDL_SetRenderDrawColorFloat(renderer_, back.x, back.y, back.z, 1);
    SDL_RenderClear(renderer_);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer_);
    SDL_RenderPresent(renderer_);
    drawing_ = false;
}

} // namespace

#ifdef _WIN32
extern "C" const PfnDliHook __pfnDliFailureHook2 = onDelayLoadFailure;
#endif

int main(int, char**) {
#ifdef _WIN32
    if (const std::wstring problem = missingFilesProblem(); !problem.empty()) {
        showMessage(problem);
        return 1;
    }
#endif
    if (ts2::launcher::otherLauncherOpen()) {
        tell("The NeoTS2 launcher is already open.", false);
        return 0;
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        tell(std::string("The launcher couldn't start: ") + SDL_GetError(), true);
        return 1;
    }
    // Hidden until its first layout gives it its size, so it never opens at the wrong one.
    SDL_Window* window = SDL_CreateWindow("NeoTS2", 640, 480, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
    SDL_Renderer* renderer = window ? createRenderer(window) : nullptr;
    if (!renderer) {
        tell(std::string("The launcher couldn't open its window: ") + SDL_GetError(), true);
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(renderer, 1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ts2::launcher::LauncherState state;
    state.settingsFile = settingsFile();
    const auto loaded = ts2::settings::loadLauncherSettings(state.settingsFile);
    ts2::launcher::findInstalls(state, loaded.settings);
    state.message = loaded.problem;
    if (const std::string warning = temporaryCopyWarning(); !warning.empty()) {
        state.message = state.message.empty() ? warning : warning + " " + state.message;
    }

    {
        LauncherWindow launcher(window, renderer, state);
        for (bool running = true; running;) {
            SDL_Event event;
            bool rescale = false;
            while (SDL_PollEvent(&event)) {
                ImGui_ImplSDL3_ProcessEvent(&event);
                running = running && event.type != SDL_EVENT_QUIT;
                if (event.type == SDL_EVENT_DROP_BEGIN) {
                    state.attachmentProblem.clear();
                } else if (event.type == SDL_EVENT_DROP_FILE && event.drop.data != nullptr) {
                    ts2::launcher::dropFile(state, event.drop.data);
                }
                rescale = rescale || event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED;
            }
            if (rescale) {
                launcher.followScale();
            }
            ts2::launcher::watchGame(state);
            ts2::launcher::watchReport(state);
            launcher.draw();
        }
    }

    // A game started from here keeps running when the launcher closes.
    if (state.report) {
        SDL_DestroyProcess(state.report);
    }
    if (state.game) {
        SDL_DestroyProcess(state.game);
    }
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
