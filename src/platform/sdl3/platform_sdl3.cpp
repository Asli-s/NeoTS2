// The platform layer on SDL 3.
#include "platform/platform.hpp"

#include "diag/log.hpp"
#include "platform/sdl3/gamepad_sdl3.hpp"
#include "platform/sdl3/sdl3_window.hpp"
#include "platform/sdl3/window_frame.hpp"
#include "platform/sdl3/window_room.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace ts2::platform {

namespace {

// The virtual-key code the current keyboard layout gives a Windows scan code (0xE0xx for an
// extended key), 0 off Windows.
std::uint16_t systemKeyOf([[maybe_unused]] Uint16 raw) {
#ifdef _WIN32
    return static_cast<std::uint16_t>(MapVirtualKeyExW(raw, MAPVK_VSC_TO_VK_EX, GetKeyboardLayout(0)));
#else
    return 0;
#endif
}

#ifdef _WIN32
// A window's attribute from the desktop window manager, read through dwmapi loaded at run time so
// nothing more is linked. False when it can't be read.
template <typename T>
bool windowAttribute(HWND window, DWORD attribute, T& value) {
    using Get = HRESULT(WINAPI*)(HWND, DWORD, PVOID, DWORD);
    static const Get get = [] {
        const HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
        return dwm ? reinterpret_cast<Get>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmGetWindowAttribute"))) : nullptr;
    }();
    return get && SUCCEEDED(get(window, attribute, &value, sizeof value));
}

// Whether one window above `window` hides all of its inside. Windows that may be see-through, and
// those the window manager keeps out of sight (on another virtual desktop, a suspended store app),
// don't count. The system has no event for this.
bool coveredByAnother(HWND window) {
    constexpr DWORD kExtendedFrameBounds = 9, kCloaked = 14;  // DWMWA_EXTENDED_FRAME_BOUNDS, DWMWA_CLOAKED
    RECT inside{};
    if (!GetClientRect(window, &inside) || inside.right <= inside.left || inside.bottom <= inside.top) {
        return false;
    }
    MapWindowPoints(window, nullptr, reinterpret_cast<POINT*>(&inside), 2);
    // The walk stops after this many, as the order can change under it.
    constexpr int kMostAbove = 1024;
    int seen = 0;
    for (HWND above = GetWindow(window, GW_HWNDPREV); above != nullptr && seen < kMostAbove; above = GetWindow(above, GW_HWNDPREV), ++seen) {
        DWORD cloaked = 0;
        if (!IsWindowVisible(above) || IsIconic(above) || (GetWindowLongW(above, GWL_EXSTYLE) & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) != 0 ||
            (windowAttribute(above, kCloaked, cloaked) && cloaked != 0)) {
            continue;
        }
        // The frame as drawn, without the invisible borders that GetWindowRect counts.
        RECT frame{};
        if (!windowAttribute(above, kExtendedFrameBounds, frame) && !GetWindowRect(above, &frame)) {
            continue;
        }
        if (frame.left <= inside.left && frame.top <= inside.top && frame.right >= inside.right && frame.bottom >= inside.bottom) {
            return true;
        }
    }
    return false;
}
#endif

// A maximized window keeps its size until it is restored.
void restoreMaximized(SDL_Window* window) {
    if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) != 0) {
        SDL_RestoreWindow(window);
        SDL_SyncWindow(window);
    }
}

// Sizes and places a window to fill its screen's free area, title bar and borders included. The
// window is left as it is when the system can't say where that area is.
void fitScreen(SDL_Window* window) {
    SDL_Rect usable{};
    if (!SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &usable)) {
        return;
    }
    const auto [top, left, bottom, right] = bordersOf(window);
    const int width = usable.w - left - right, height = usable.h - top - bottom;
    if (width <= 0 || height <= 0) {
        return;
    }
    SDL_SetWindowSize(window, width, height);
    SDL_SetWindowPosition(window, usable.x + left, usable.y + top);
    SDL_SyncWindow(window);
    // As with a maximized window, the frame's invisible parts may lie outside the free area, so the
    // visible frame meets its edges.
    const HiddenFrame hidden = hiddenFrame(window);
    if (hidden.left || hidden.top || hidden.right || hidden.bottom) {
        SDL_SetWindowSize(window, width + hidden.left + hidden.right, height + hidden.top + hidden.bottom);
        SDL_SetWindowPosition(window, usable.x + left - hidden.left, usable.y + top - hidden.top);
        SDL_SyncWindow(window);
    }
}

// Each key by what is printed on it and by where it is.
struct KeyInfo {
    Key key;
    SDL_Keycode code;
    SDL_Scancode scan;
};

constexpr KeyInfo kKeys[] = {
    {Key::A, SDLK_A, SDL_SCANCODE_A},
    {Key::C, SDLK_C, SDL_SCANCODE_C},
    {Key::D, SDLK_D, SDL_SCANCODE_D},
    {Key::E, SDLK_E, SDL_SCANCODE_E},
    {Key::G, SDLK_G, SDL_SCANCODE_G},
    {Key::H, SDLK_H, SDL_SCANCODE_H},
    {Key::I, SDLK_I, SDL_SCANCODE_I},
    {Key::J, SDLK_J, SDL_SCANCODE_J},
    {Key::L, SDLK_L, SDL_SCANCODE_L},
    {Key::N, SDLK_N, SDL_SCANCODE_N},
    {Key::P, SDLK_P, SDL_SCANCODE_P},
    {Key::Q, SDLK_Q, SDL_SCANCODE_Q},
    {Key::R, SDLK_R, SDL_SCANCODE_R},
    {Key::S, SDLK_S, SDL_SCANCODE_S},
    {Key::T, SDLK_T, SDL_SCANCODE_T},
    {Key::U, SDLK_U, SDL_SCANCODE_U},
    {Key::V, SDLK_V, SDL_SCANCODE_V},
    {Key::W, SDLK_W, SDL_SCANCODE_W},
    {Key::X, SDLK_X, SDL_SCANCODE_X},
    {Key::Y, SDLK_Y, SDL_SCANCODE_Y},
    {Key::Z, SDLK_Z, SDL_SCANCODE_Z},
    {Key::F, SDLK_F, SDL_SCANCODE_F},
    {Key::Num1, SDLK_1, SDL_SCANCODE_1},
    {Key::Num2, SDLK_2, SDL_SCANCODE_2},
    {Key::Num3, SDLK_3, SDL_SCANCODE_3},
    {Key::Num4, SDLK_4, SDL_SCANCODE_4},
    {Key::Num5, SDLK_5, SDL_SCANCODE_5},
    {Key::Num6, SDLK_6, SDL_SCANCODE_6},
    {Key::Num7, SDLK_7, SDL_SCANCODE_7},
    {Key::Num8, SDLK_8, SDL_SCANCODE_8},
    {Key::Num9, SDLK_9, SDL_SCANCODE_9},
    {Key::Pad0, SDLK_KP_0, SDL_SCANCODE_KP_0},
    {Key::Pad1, SDLK_KP_1, SDL_SCANCODE_KP_1},
    {Key::Pad2, SDLK_KP_2, SDL_SCANCODE_KP_2},
    {Key::Pad3, SDLK_KP_3, SDL_SCANCODE_KP_3},
    {Key::PadPlus, SDLK_KP_PLUS, SDL_SCANCODE_KP_PLUS},
    {Key::PadMinus, SDLK_KP_MINUS, SDL_SCANCODE_KP_MINUS},
    {Key::Comma, SDLK_COMMA, SDL_SCANCODE_COMMA},
    {Key::Period, SDLK_PERIOD, SDL_SCANCODE_PERIOD},
    {Key::OpenBracket, SDLK_LEFTBRACKET, SDL_SCANCODE_LEFTBRACKET},
    {Key::CloseBracket, SDLK_RIGHTBRACKET, SDL_SCANCODE_RIGHTBRACKET},
    {Key::Backslash, SDLK_BACKSLASH, SDL_SCANCODE_BACKSLASH},
    {Key::Minus, SDLK_MINUS, SDL_SCANCODE_MINUS},
    {Key::Equals, SDLK_EQUALS, SDL_SCANCODE_EQUALS},
    {Key::Grave, SDLK_GRAVE, SDL_SCANCODE_GRAVE},
    {Key::Tab, SDLK_TAB, SDL_SCANCODE_TAB},
    {Key::Escape, SDLK_ESCAPE, SDL_SCANCODE_ESCAPE},
    {Key::Pause, SDLK_PAUSE, SDL_SCANCODE_PAUSE},
    {Key::Backspace, SDLK_BACKSPACE, SDL_SCANCODE_BACKSPACE},
    {Key::Insert, SDLK_INSERT, SDL_SCANCODE_INSERT},
    {Key::Delete, SDLK_DELETE, SDL_SCANCODE_DELETE},
    {Key::Return, SDLK_RETURN, SDL_SCANCODE_RETURN},
    {Key::Return, SDLK_KP_ENTER, SDL_SCANCODE_KP_ENTER},
    {Key::Space, SDLK_SPACE, SDL_SCANCODE_SPACE},
    {Key::PageUp, SDLK_PAGEUP, SDL_SCANCODE_PAGEUP},
    {Key::PageDown, SDLK_PAGEDOWN, SDL_SCANCODE_PAGEDOWN},
    {Key::Home, SDLK_HOME, SDL_SCANCODE_HOME},
    {Key::End, SDLK_END, SDL_SCANCODE_END},
    {Key::F1, SDLK_F1, SDL_SCANCODE_F1},
    {Key::F2, SDLK_F2, SDL_SCANCODE_F2},
    {Key::F3, SDLK_F3, SDL_SCANCODE_F3},
    {Key::F5, SDLK_F5, SDL_SCANCODE_F5},
    {Key::F6, SDLK_F6, SDL_SCANCODE_F6},
    {Key::F7, SDLK_F7, SDL_SCANCODE_F7},
    {Key::F8, SDLK_F8, SDL_SCANCODE_F8},
    {Key::F9, SDLK_F9, SDL_SCANCODE_F9},
    {Key::F10, SDLK_F10, SDL_SCANCODE_F10},
    {Key::Up, SDLK_UP, SDL_SCANCODE_UP},
    {Key::Down, SDLK_DOWN, SDL_SCANCODE_DOWN},
    {Key::Left, SDLK_LEFT, SDL_SCANCODE_LEFT},
    {Key::Right, SDLK_RIGHT, SDL_SCANCODE_RIGHT},
    {Key::Shift, SDLK_LSHIFT, SDL_SCANCODE_LSHIFT},
    {Key::Shift, SDLK_RSHIFT, SDL_SCANCODE_RSHIFT},
};

Key keyOf(SDL_Keycode code) {
    for (const KeyInfo& k : kKeys) {
        if (k.code == code) {
            return k.key;
        }
    }
    return Key::Unknown;
}

Key keyOf(SDL_Scancode scan) {
    for (const KeyInfo& k : kKeys) {
        if (k.scan == scan) {
            return k.key;
        }
    }
    return Key::Unknown;
}

MouseButton buttonOf(Uint8 button) {
    switch (button) {
    case SDL_BUTTON_LEFT: return MouseButton::Left;
    case SDL_BUTTON_MIDDLE: return MouseButton::Middle;
    case SDL_BUTTON_RIGHT: return MouseButton::Right;
    default: return MouseButton::Other;
    }
}

std::uint8_t buttonsOf(SDL_MouseButtonFlags state) {
    return static_cast<std::uint8_t>((state & SDL_BUTTON_LMASK ? 1u << static_cast<unsigned>(MouseButton::Left) : 0u) |
                                     (state & SDL_BUTTON_MMASK ? 1u << static_cast<unsigned>(MouseButton::Middle) : 0u) |
                                     (state & SDL_BUTTON_RMASK ? 1u << static_cast<unsigned>(MouseButton::Right) : 0u));
}

void mouseModifiers(Event& out, SDL_Keymod mod) {
    out.shift = (mod & SDL_KMOD_SHIFT) != 0;
    out.ctrl = (mod & SDL_KMOD_CTRL) != 0;
    out.alt = (mod & SDL_KMOD_ALT) != 0;
}

std::filesystem::path utf8Path(const char* text) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text)));
}

std::vector<Window*>& windows() {
    static std::vector<Window*> all;
    return all;
}

} // namespace

struct Window::Impl {
    SDL_Window* window = nullptr;
};

bool init() {
    // Cursors at the system's cursor size, as the game asks for: 32 pixels grow with the display's
    // scaling (48 at 150%).
    SDL_SetHint(SDL_HINT_MOUSE_DPI_SCALE_CURSORS, "1");
    // As a Quit event, an interrupt could be answered with No.
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    return SDL_Init(SDL_INIT_VIDEO);
}

void quit() {
    SDL_Quit();
}

std::string lastError() {
    return SDL_GetError();
}

bool pollEvent(Event& out) {
    eventPolls.fetch_add(1, std::memory_order_relaxed);
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        out = Event{};
        switch (e.type) {
        case SDL_EVENT_QUIT:
            out.type = Event::Type::Quit;
            return true;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            out.type = e.type == SDL_EVENT_KEY_DOWN ? Event::Type::KeyDown : Event::Type::KeyUp;
            out.key = keyOf(e.key.key);
            out.scancode = keyOf(e.key.scancode);
            out.systemKey = systemKeyOf(e.key.raw);
            out.repeat = e.key.repeat;
            out.shift = (e.key.mod & SDL_KMOD_SHIFT) != 0;
            out.ctrl = (e.key.mod & SDL_KMOD_CTRL) != 0;
            out.alt = (e.key.mod & SDL_KMOD_ALT) != 0;
            return true;
        case SDL_EVENT_MOUSE_MOTION:
            out.type = Event::Type::MouseMotion;
            out.x = e.motion.x;
            out.y = e.motion.y;
            out.xrel = e.motion.xrel;
            out.yrel = e.motion.yrel;
            out.buttons = buttonsOf(e.motion.state);
            mouseModifiers(out, SDL_GetModState());
            return true;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            out.type = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? Event::Type::MouseDown : Event::Type::MouseUp;
            out.button = buttonOf(e.button.button);
            out.x = e.button.x;
            out.y = e.button.y;
            mouseModifiers(out, SDL_GetModState());
            return true;
        case SDL_EVENT_MOUSE_WHEEL:
            out.type = Event::Type::MouseWheel;
            out.wheel = e.wheel.y;
            return true;
        case SDL_EVENT_TEXT_INPUT:
            out.type = Event::Type::Text;
            out.text = e.text.text != nullptr ? e.text.text : "";
            return true;
        default:
            gamepadEvent(e);
            break;
        }
    }
    return false;
}

bool keyHeld(Key key) {
    const bool* state = SDL_GetKeyboardState(nullptr);
    for (const KeyInfo& k : kKeys) {
        if (k.key == key && state[k.scan]) {
            return true;
        }
    }
    return false;
}

bool ctrlHeld() {
    return (SDL_GetModState() & SDL_KMOD_CTRL) != 0;
}

bool altHeld() {
    return (SDL_GetModState() & SDL_KMOD_ALT) != 0;
}

void mousePosition(float& x, float& y) {
    SDL_GetMouseState(&x, &y);
}

void startTextInput() {
    for (Window* w : windows()) {
        SDL_StartTextInput(w->impl().window);
    }
}

void stopTextInput() {
    for (Window* w : windows()) {
        SDL_StopTextInput(w->impl().window);
    }
}

std::string clipboardText() {
    char* text = SDL_GetClipboardText();
    std::string out = text != nullptr ? text : "";
    SDL_free(text);
    return out;
}

void setClipboardText(const std::string& text) {
    if (!SDL_SetClipboardText(text.c_str())) {
        diag::warning(std::string("clipboard: the text could not be copied: ") + SDL_GetError());
    }
}

Window::Window() : impl_(std::make_unique<Impl>()) {}

Window::~Window() {
    auto& all = windows();
    all.erase(std::remove(all.begin(), all.end(), this), all.end());
    if (impl_->window) {
        SDL_DestroyWindow(impl_->window);
    }
}

std::unique_ptr<Window> Window::create(const WindowOptions& options) {
    SDL_WindowFlags flags = 0;
    if (options.resizable) {
        flags |= SDL_WINDOW_RESIZABLE;
    }
    if (options.highDensity) {
        flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
    }
    if (options.hidden || options.fitScreen) {
        flags |= SDL_WINDOW_HIDDEN;  // a fitted window is shown once it is in place
    }
    if (options.gl) {
        const GlRequest& gl = *options.gl;
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, gl.major);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, gl.minor);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, gl.compatibility ? SDL_GL_CONTEXT_PROFILE_COMPATIBILITY : SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, gl.doubleBuffer ? 1 : 0);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, gl.depthBits);
        flags |= SDL_WINDOW_OPENGL;
    }
    SDL_Window* made = SDL_CreateWindow(options.title.c_str(), options.width, options.height, flags);
    if (made == nullptr) {
        throw std::runtime_error(SDL_GetError());
    }
    if (options.minWidth > 0 && options.minHeight > 0) {
        SDL_SetWindowMinimumSize(made, options.minWidth, options.minHeight);
    }
    if (options.fitScreen) {
        fitScreen(made);
        if (!options.hidden) {
            SDL_ShowWindow(made);
        }
    }
    std::unique_ptr<Window> window(new Window);
    window->impl_->window = made;
    windows().push_back(window.get());
    return window;
}

void Window::setTitle(const std::string& title) {
    SDL_SetWindowTitle(impl_->window, title.c_str());
}

void Window::show() {
    SDL_ShowWindow(impl_->window);
}

void Window::hide() {
    SDL_HideWindow(impl_->window);
}

void Window::size(int& width, int& height) const {
    width = height = 0;
    SDL_GetWindowSize(impl_->window, &width, &height);
}

void Window::sizeInPixels(int& width, int& height) const {
    width = height = 0;
    SDL_GetWindowSizeInPixels(impl_->window, &width, &height);
}

bool Window::minimized() const {
    return (SDL_GetWindowFlags(impl_->window) & SDL_WINDOW_MINIMIZED) != 0;
}

void Window::warpMouse(float x, float y) {
    SDL_WarpMouseInWindow(impl_->window, x, y);
}

void* Window::nativeHandle() const {
#ifdef _WIN32
    return SDL_GetPointerProperty(SDL_GetWindowProperties(impl_->window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#else
    return nullptr;
#endif
}

GlContextPtr Window::createGlContext(bool shared) {
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, shared ? 1 : 0);
    SDL_GLContext context = SDL_GL_CreateContext(impl_->window);
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
    return GlContextPtr(reinterpret_cast<GlContext*>(context));
}

bool Window::makeCurrent(GlContext* context) {
    return SDL_GL_MakeCurrent(impl_->window, reinterpret_cast<SDL_GLContext>(context));
}

void Window::swapBuffers() {
    SDL_GL_SwapWindow(impl_->window);
}

void Window::setSwapInterval(int interval) {
    SDL_GL_SetSwapInterval(interval);
}

void GlContextDeleter::operator()(GlContext* context) const {
    SDL_GL_DestroyContext(reinterpret_cast<SDL_GLContext>(context));
}

SDL_Window* sdlWindow(Window& window) {
    return window.impl().window;
}

void warpMouseInFirstWindow(float x, float y) {
    if (!windows().empty()) {
        windows().front()->warpMouse(x, y);
    }
}

Window* mouseFocus() {
    SDL_Window* focus = SDL_GetMouseFocus();
    for (Window* w : windows()) {
        if (w->impl().window == focus) {
            return w;
        }
    }
    return nullptr;
}

bool firstWindowMinimized() {
    return !windows().empty() && windows().front()->minimized();
}

bool firstWindowFocused() {
    return !windows().empty() && (SDL_GetWindowFlags(sdlWindow(*windows().front())) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

bool firstWindowUnseen() {
    if (windows().empty()) {
        return false;
    }
    if ((SDL_GetWindowFlags(sdlWindow(*windows().front())) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED)) != 0) {
        return true;
    }
#ifdef _WIN32
    if (const auto window = static_cast<HWND>(windows().front()->nativeHandle())) {
        return coveredByAnother(window);
    }
#endif
    return false;
}

void firstWindowSize(int& width, int& height) {
    width = height = 0;
    if (!windows().empty()) {
        windows().front()->size(width, height);
    }
}

float firstWindowDisplayScale() {
    const float scale = windows().empty() ? 0.0f : SDL_GetWindowDisplayScale(windows().front()->impl().window);
    return scale > 0 ? scale : 1.0f;
}

void resizeFirstWindow(int width, int height) {
    if (windows().empty()) {
        return;
    }
    SDL_Window* window = sdlWindow(*windows().front());
    restoreMaximized(window);
    if (const WindowRoom room = windowRoom(window); room.width > 0 && (width > room.width || height > room.height)) {
        fitScreen(window);
        return;
    }
    SDL_SetWindowSize(window, width, height);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_SyncWindow(window);
}

void setFirstWindowFullscreen(bool on) {
    if (windows().empty()) {
        return;
    }
    SDL_Window* window = sdlWindow(*windows().front());
    SDL_SetWindowFullscreen(window, on);
    SDL_SyncWindow(window);
}

bool firstWindowFullscreen() {
    return !windows().empty() && (SDL_GetWindowFlags(sdlWindow(*windows().front())) & SDL_WINDOW_FULLSCREEN) != 0;
}

void showFirstWindow() {
    if (!windows().empty()) {
        SDL_Window* window = sdlWindow(*windows().front());
        SDL_ShowWindow(window);
        // Some systems go fullscreen a little later, and the window's size must be right after this.
        SDL_SyncWindow(window);
    }
}

std::vector<DisplayMode> firstWindowDisplayModes() {
    std::vector<DisplayMode> modes;
    if (windows().empty()) {
        return modes;
    }
    int count = 0;
    SDL_DisplayMode** found = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(sdlWindow(*windows().front())), &count);
    for (int i = 0; found != nullptr && i < count; ++i) {
        modes.push_back({found[i]->w, found[i]->h});
    }
    SDL_free(found);
    std::sort(modes.begin(), modes.end(), [](const DisplayMode& a, const DisplayMode& b) { return a.width != b.width ? a.width < b.width : a.height < b.height; });
    modes.erase(std::unique(modes.begin(), modes.end(), [](const DisplayMode& a, const DisplayMode& b) { return a.width == b.width && a.height == b.height; }), modes.end());
    return modes;
}

WindowRoom firstWindowRoom() {
    return windows().empty() ? WindowRoom{} : windowRoom(sdlWindow(*windows().front()));
}

namespace {

std::function<void()>& resizeRedraw() {
    static std::function<void()> redraw;
    return redraw;
}

bool SDLCALL redrawWhileResized(void*, SDL_Event* event) {
    if (event->type == SDL_EVENT_WINDOW_EXPOSED && SDL_IsMainThread() && resizeRedraw() && !windows().empty() &&
        event->window.windowID == SDL_GetWindowID(sdlWindow(*windows().front()))) {
        resizeRedraw()();
    }
    return true;
}

} // namespace

void setResizeRedraw(std::function<void()> redraw) {
    SDL_RemoveEventWatch(redrawWhileResized, nullptr);
    resizeRedraw() = std::move(redraw);
    if (resizeRedraw()) {
        SDL_AddEventWatch(redrawWhileResized, nullptr);
    }
}

WindowState firstWindowState() {
    WindowState state;
    if (windows().empty()) {
        return state;
    }
    SDL_Window* window = sdlWindow(*windows().front());
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    state.maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
    state.fullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
    SDL_Rect screen{};
    state.screen = SDL_GetDisplayForWindow(window);
    if (SDL_GetDisplayBounds(state.screen, &screen)) {
        state.screenWidth = screen.w;
        state.screenHeight = screen.h;
    }
    return state;
}

void waitForEvent(int ms) {
    SDL_WaitEventTimeout(nullptr, ms);
}

std::optional<ScreenRefreshes> screenRefreshes() {
    if (const auto counted = countedRefreshes()) {
        return ScreenRefreshes{counted->count, counted->rate};
    }
    return std::nullopt;
}

bool waitForScreenRefresh() {
    return waitForRefresh();
}

void* glProcAddress(const char* name) {
    return reinterpret_cast<void*>(SDL_GL_GetProcAddress(name));
}

CursorPtr createCursor(const std::uint8_t* rgba, unsigned width, unsigned height, unsigned hotX, unsigned hotY) {
    SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32,
                                                 const_cast<std::uint8_t*>(rgba), static_cast<int>(width * 4));
    if (!surface) {
        return nullptr;
    }
    SDL_Cursor* made = SDL_CreateColorCursor(surface, static_cast<int>(hotX), static_cast<int>(hotY));
    SDL_DestroySurface(surface);
    return CursorPtr(reinterpret_cast<Cursor*>(made));
}

void setCursor(const Cursor* cursor) {
    SDL_SetCursor(cursor ? reinterpret_cast<SDL_Cursor*>(const_cast<Cursor*>(cursor)) : SDL_GetDefaultCursor());
}

void showCursor() {
    SDL_ShowCursor();
}

void hideCursor() {
    // Real pointer moves, not the raw relative input SDL would switch to (that skips the system's
    // pointer speed and acceleration).
    SDL_SetHint(SDL_HINT_MOUSE_EMULATE_WARP_WITH_RELATIVE, "0");
    SDL_HideCursor();
}

void CursorDeleter::operator()(Cursor* cursor) const {
    SDL_DestroyCursor(reinterpret_cast<SDL_Cursor*>(cursor));
}

void showMessageBox(MessageKind kind, const std::string& title, const std::string& text, Window* parent) {
    const SDL_MessageBoxFlags flags = kind == MessageKind::Error     ? SDL_MESSAGEBOX_ERROR
                                      : kind == MessageKind::Warning ? SDL_MESSAGEBOX_WARNING
                                                                     : SDL_MESSAGEBOX_INFORMATION;
    SDL_ShowSimpleMessageBox(flags, title.c_str(), text.c_str(), parent ? parent->impl().window : nullptr);
}

bool askYesNo(const std::string& title, const std::string& text, const std::string& yes, const std::string& no) {
    constexpr int kYes = 1, kNo = 0;
    const SDL_MessageBoxButtonData buttons[] = {{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, kYes, yes.c_str()},
                                                {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, kNo, no.c_str()}};
    const SDL_MessageBoxFlags flags = SDL_MESSAGEBOX_ERROR | SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT;
    const SDL_MessageBoxData box{flags, nullptr, title.c_str(), text.c_str(), SDL_arraysize(buttons), buttons, nullptr};
    int pressed = kNo;
    if (!SDL_ShowMessageBox(&box, &pressed)) {
        diag::warning(std::string("a question can't be shown, so its answer is yes: ") + SDL_GetError());
        return true;
    }
    return pressed == kYes;
}

std::filesystem::path basePath() {
    const char* base = SDL_GetBasePath();
    return base ? utf8Path(base) : std::filesystem::path();
}

std::filesystem::path prefPath(const char* application) {
    std::filesystem::path folder;
    if (char* data = SDL_GetPrefPath(nullptr, application)) {
        folder = utf8Path(data);
        SDL_free(data);
    }
    return folder;
}

std::filesystem::path documentsFolder() {
    const char* documents = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
    return documents ? utf8Path(documents) : std::filesystem::path();
}

SystemInfo systemInfo() {
    SystemInfo info;
    info.name = SDL_GetPlatform();
    info.cores = SDL_GetNumLogicalCPUCores();
    info.memoryMb = SDL_GetSystemRAM();
    return info;
}

bool savePng(const std::filesystem::path& path, const std::uint8_t* rgba, unsigned width, unsigned height) {
    SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32,
                                                 const_cast<std::uint8_t*>(rgba), static_cast<int>(width * 4));
    const bool saved = surface != nullptr && SDL_SavePNG(surface, diag::utf8(path).c_str());
    SDL_DestroySurface(surface);
    return saved;
}

} // namespace ts2::platform
