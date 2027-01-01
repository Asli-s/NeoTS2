// The platform layer on SDL 1.2, for systems with no SDL 3 (Mac OS X 10.4 and 10.5 on PowerPC).
// SDL 1.2 has one window with one OpenGL context, no keys by where they are, no hidden windows
// and cursors of black and white only. The folders, message boxes and system details it doesn't have
// are in system_unix.cpp, and the PNG files in png.cpp.
#include "platform/platform.hpp"

#include <SDL.h>

#include <algorithm>
#include <csignal>
#include <iterator>
#include <stdexcept>
#include <thread>
#include <vector>

namespace ts2::platform {

namespace {

struct KeyInfo {
    Key key;
    SDLKey sym;
};

constexpr KeyInfo kKeys[] = {
    {Key::A, SDLK_a},
    {Key::C, SDLK_c},
    {Key::D, SDLK_d},
    {Key::E, SDLK_e},
    {Key::G, SDLK_g},
    {Key::H, SDLK_h},
    {Key::I, SDLK_i},
    {Key::J, SDLK_j},
    {Key::L, SDLK_l},
    {Key::N, SDLK_n},
    {Key::P, SDLK_p},
    {Key::Q, SDLK_q},
    {Key::R, SDLK_r},
    {Key::S, SDLK_s},
    {Key::T, SDLK_t},
    {Key::U, SDLK_u},
    {Key::W, SDLK_w},
    {Key::V, SDLK_v},
    {Key::X, SDLK_x},
    {Key::Y, SDLK_y},
    {Key::Z, SDLK_z},
    {Key::F, SDLK_f},
    {Key::Num1, SDLK_1},
    {Key::Num2, SDLK_2},
    {Key::Num3, SDLK_3},
    {Key::Num4, SDLK_4},
    {Key::Num5, SDLK_5},
    {Key::Num6, SDLK_6},
    {Key::Num7, SDLK_7},
    {Key::Num8, SDLK_8},
    {Key::Num9, SDLK_9},
    {Key::Pad0, SDLK_KP0},
    {Key::Pad1, SDLK_KP1},
    {Key::Pad2, SDLK_KP2},
    {Key::Pad3, SDLK_KP3},
    {Key::PadPlus, SDLK_KP_PLUS},
    {Key::PadMinus, SDLK_KP_MINUS},
    {Key::Comma, SDLK_COMMA},
    {Key::Period, SDLK_PERIOD},
    {Key::Minus, SDLK_MINUS},
    {Key::Equals, SDLK_EQUALS},
    {Key::Grave, SDLK_BACKQUOTE},
    {Key::OpenBracket, SDLK_LEFTBRACKET},
    {Key::CloseBracket, SDLK_RIGHTBRACKET},
    {Key::Backslash, SDLK_BACKSLASH},
    {Key::Tab, SDLK_TAB},
    {Key::Escape, SDLK_ESCAPE},
    {Key::Pause, SDLK_PAUSE},
    {Key::Backspace, SDLK_BACKSPACE},
    {Key::Insert, SDLK_INSERT},
    {Key::Delete, SDLK_DELETE},
    {Key::Return, SDLK_RETURN},
    {Key::Return, SDLK_KP_ENTER},
    {Key::Space, SDLK_SPACE},
    {Key::PageUp, SDLK_PAGEUP},
    {Key::PageDown, SDLK_PAGEDOWN},
    {Key::Home, SDLK_HOME},
    {Key::End, SDLK_END},
    {Key::F1, SDLK_F1},
    {Key::F2, SDLK_F2},
    {Key::F3, SDLK_F3},
    {Key::F5, SDLK_F5},
    {Key::F6, SDLK_F6},
    {Key::F7, SDLK_F7},
    {Key::F8, SDLK_F8},
    {Key::F9, SDLK_F9},
    {Key::F10, SDLK_F10},
    {Key::Up, SDLK_UP},
    {Key::Down, SDLK_DOWN},
    {Key::Left, SDLK_LEFT},
    {Key::Right, SDLK_RIGHT},
    {Key::Shift, SDLK_LSHIFT},
    {Key::Shift, SDLK_RSHIFT},
};

Key keyOf(SDLKey sym) {
    for (const KeyInfo& k : kKeys) {
        if (k.sym == sym) {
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

// SDL 1.2's button masks are one bit for each button, from the left: the layout the game's is.
std::uint8_t buttonsOf(Uint8 state) {
    return static_cast<std::uint8_t>((state & SDL_BUTTON(SDL_BUTTON_LEFT) ? 1u << static_cast<unsigned>(MouseButton::Left) : 0u) |
                                     (state & SDL_BUTTON(SDL_BUTTON_MIDDLE) ? 1u << static_cast<unsigned>(MouseButton::Middle) : 0u) |
                                     (state & SDL_BUTTON(SDL_BUTTON_RIGHT) ? 1u << static_cast<unsigned>(MouseButton::Right) : 0u));
}

void mouseModifiers(Event& out, SDLMod mod) {
    out.shift = (mod & KMOD_SHIFT) != 0;
    out.ctrl = (mod & KMOD_CTRL) != 0;
    out.alt = (mod & KMOD_ALT) != 0;
}

Window* gWindow = nullptr;            // the only one
SDL_Cursor* gDefaultCursor = nullptr; // the arrow the window started with
bool gContextMade = false;
bool gKeyDown[SDLK_LAST] = {};          // the keys held, to tell a press from its repeats
GlContext* gContext = nullptr;          // the context made with the window
std::thread::id gDrawingThread;         // the one that made it, where it is current
bool gTextInput = false;                // typing makes text events

// A character as UTF-8.
std::string utf8(Uint16 c) {
    std::string s;
    if (c < 0x80) {
        s += static_cast<char>(c);
    } else if (c < 0x800) {
        s += static_cast<char>(0xC0 | c >> 6);
        s += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        s += static_cast<char>(0xE0 | c >> 12);
        s += static_cast<char>(0x80 | (c >> 6 & 0x3F));
        s += static_cast<char>(0x80 | (c & 0x3F));
    }
    return s;
}

} // namespace

struct GlContext {};  // stands for the one context SDL makes with the window

struct Window::Impl {
    bool glWindow = false;
};

bool init() {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        return false;
    }
    // As a Quit event, an interrupt could be answered with No.
    std::signal(SIGINT, SIG_DFL);
    std::signal(SIGTERM, SIG_DFL);
    return true;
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
        case SDL_QUIT:
            out.type = Event::Type::Quit;
            return true;
        case SDL_KEYDOWN:
        case SDL_KEYUP:
            // SDL 1.2 gives a key press its character, which is the text typed while text input is on.
            // Characters past 0xFFFF come as two halves of a UTF-16 pair, which aren't text alone and
            // are left out.
            if (const Uint16 c = e.key.keysym.unicode;
                gTextInput && e.type == SDL_KEYDOWN && c >= 0x20 && c != 0x7F && (c < 0xD800 || c > 0xDFFF)) {
                out.type = Event::Type::Text;
                out.text = utf8(e.key.keysym.unicode);
                return true;
            }
            out.type = e.type == SDL_KEYDOWN ? Event::Type::KeyDown : Event::Type::KeyUp;
            // SDL 1.2 knows a key by its symbol only, and sends a held key's repeats as presses again.
            out.key = out.scancode = keyOf(e.key.keysym.sym);
            if (const auto sym = static_cast<std::size_t>(e.key.keysym.sym); sym < std::size(gKeyDown)) {
                out.repeat = e.type == SDL_KEYDOWN && gKeyDown[sym];
                gKeyDown[sym] = e.type == SDL_KEYDOWN;
            }
            out.shift = (e.key.keysym.mod & KMOD_SHIFT) != 0;
            out.ctrl = (e.key.keysym.mod & KMOD_CTRL) != 0;
            out.alt = (e.key.keysym.mod & KMOD_ALT) != 0;
            return true;
        case SDL_MOUSEMOTION:
            out.type = Event::Type::MouseMotion;
            out.x = e.motion.x;
            out.y = e.motion.y;
            out.xrel = e.motion.xrel;
            out.yrel = e.motion.yrel;
            out.buttons = buttonsOf(e.motion.state);
            mouseModifiers(out, SDL_GetModState());
            return true;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            // The wheel is two more buttons here, pressed once a notch.
            if (e.button.button == SDL_BUTTON_WHEELUP || e.button.button == SDL_BUTTON_WHEELDOWN) {
                if (e.type == SDL_MOUSEBUTTONDOWN) {
                    out.type = Event::Type::MouseWheel;
                    out.wheel = e.button.button == SDL_BUTTON_WHEELUP ? 1.0f : -1.0f;
                    return true;
                }
                break;
            }
            out.type = e.type == SDL_MOUSEBUTTONDOWN ? Event::Type::MouseDown : Event::Type::MouseUp;
            out.button = buttonOf(e.button.button);
            out.x = e.button.x;
            out.y = e.button.y;
            mouseModifiers(out, SDL_GetModState());
            return true;
        default:
            break;
        }
    }
    return false;
}

bool keyHeld(Key key) {
    const Uint8* state = SDL_GetKeyState(nullptr);
    for (const KeyInfo& k : kKeys) {
        if (k.key == key && state[k.sym] != 0) {
            return true;
        }
    }
    return false;
}

bool ctrlHeld() {
    return (SDL_GetModState() & KMOD_CTRL) != 0;
}

bool altHeld() {
    return (SDL_GetModState() & KMOD_ALT) != 0;
}

// SDL 1.2 knows joysticks but not which button is which, so it has no controller support.
void useGamepads() {}

GamepadFrame takeGamepadFrame() {
    return {};
}

void startTextInput() {
    gTextInput = true;
    SDL_EnableUNICODE(1);
}

void stopTextInput() {
    gTextInput = false;
    SDL_EnableUNICODE(0);
}

// SDL 1.2 has no clipboard.
std::string clipboardText() {
    return {};
}

void setClipboardText(const std::string&) {}

void mousePosition(float& x, float& y) {
    int ix = 0, iy = 0;
    SDL_GetMouseState(&ix, &iy);
    x = static_cast<float>(ix);
    y = static_cast<float>(iy);
}

Window::Window() : impl_(std::make_unique<Impl>()) {}

Window::~Window() {
    if (gWindow == this) {
        gWindow = nullptr;
    }
    // SDL 1.2's window goes with SDL_Quit.
}

std::unique_ptr<Window> Window::create(const WindowOptions& options) {
    if (gWindow != nullptr) {
        throw std::runtime_error("this system has one window only");
    }
    int width = options.width, height = options.height;
    // Larger than the screen isn't any use: take the screen's size less its menu bar and title bar.
    if (const SDL_VideoInfo* screen = SDL_GetVideoInfo(); screen != nullptr && screen->current_w > 0 && screen->current_h > 0) {
        width = std::min(width, screen->current_w);
        height = std::min(height, std::max(240, screen->current_h - 60));
    }
    Uint32 flags = 0;
    if (options.gl) {
        const GlRequest& gl = *options.gl;
        // The version and the profile aren't asked of SDL 1.2: the system gives the context it has.
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, gl.doubleBuffer ? 1 : 0);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, gl.depthBits);
        SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
        // Shown with the display, as the other platforms' are. This can't be asked after the window is made.
        SDL_GL_SetAttribute(SDL_GL_SWAP_CONTROL, 1);
        flags |= SDL_OPENGL;
    }
    // A window that is resized is made again by SDL 1.2, and its OpenGL context with it, which would lose
    // everything in it. So it stays the size it was made.
    SDL_WM_SetCaption(options.title.c_str(), options.title.c_str());
    SDL_Surface* screen = SDL_SetVideoMode(width, height, 0, flags);
    if (screen == nullptr && options.gl) {
        // A Mac set to "Thousands" of colours has no 8 bits for each: ask for what it has.
        const GlRequest& gl = *options.gl;
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, gl.doubleBuffer ? 1 : 0);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, gl.depthBits);
        SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 5);
        SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 5);
        SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 5);
        SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
        screen = SDL_SetVideoMode(width, height, 0, flags);
        if (screen == nullptr) {
            SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 16);
            screen = SDL_SetVideoMode(width, height, 0, flags);
        }
    }
    if (screen == nullptr) {
        throw std::runtime_error(SDL_GetError());
    }
    // Held keys repeat as they do on the other platforms (the camera keys turn for as long as they are held).
    SDL_EnableKeyRepeat(SDL_DEFAULT_REPEAT_DELAY, SDL_DEFAULT_REPEAT_INTERVAL);
    gDefaultCursor = SDL_GetCursor();
    std::unique_ptr<Window> window(new Window);
    window->impl_->glWindow = options.gl.has_value();
    gWindow = window.get();
    // It can't be made hidden. A picture taken to a file shows the window for as long as it takes.
    return window;
}

void Window::setTitle(const std::string& title) {
    SDL_WM_SetCaption(title.c_str(), title.c_str());
}

void Window::show() {}

void Window::hide() {}

void Window::size(int& width, int& height) const {
    width = height = 0;
    if (const SDL_Surface* surface = SDL_GetVideoSurface()) {
        width = surface->w;
        height = surface->h;
    }
}

void Window::sizeInPixels(int& width, int& height) const {
    size(width, height);
}

bool Window::minimized() const {
    return (SDL_GetAppState() & SDL_APPACTIVE) == 0;
}

void Window::warpMouse(float x, float y) {
    SDL_WarpMouse(static_cast<Uint16>(std::max(0.0f, x)), static_cast<Uint16>(std::max(0.0f, y)));
}

void* Window::nativeHandle() const {
    return nullptr;
}

GlContextPtr Window::createGlContext(bool shared) {
    // The context is made with the window, once, and there is no making another to share with.
    if (shared || !impl_->glWindow || gContextMade) {
        return nullptr;
    }
    gContextMade = true;
    gContext = new GlContext;
    gDrawingThread = std::this_thread::get_id();
    return GlContextPtr(gContext);
}

bool Window::makeCurrent(GlContext* context) {
    // The one context is current on the thread that made the window, and stays: no other thread can have it,
    // and nothing releases it.
    return context != nullptr && context == gContext && std::this_thread::get_id() == gDrawingThread;
}

void Window::swapBuffers() {
    SDL_GL_SwapBuffers();
}

void Window::setSwapInterval(int) {}

void firstWindowSize(int& width, int& height) {
    width = height = 0;
}

float firstWindowDisplayScale() {
    return 1;
}

void resizeFirstWindow(int, int) {}

void setFirstWindowFullscreen(bool) {}

bool firstWindowFullscreen() { return false; }

WindowRoom firstWindowRoom() { return {}; }

WindowState firstWindowState() { return {}; }

void setResizeRedraw(std::function<void()>) {}

void showFirstWindow() {}

std::vector<DisplayMode> firstWindowDisplayModes() {
    return {};
}

void GlContextDeleter::operator()(GlContext* context) const {
    if (context == gContext) {
        gContext = nullptr;
    }
    delete context;
    gContextMade = false;
}

void warpMouseInFirstWindow(float x, float y) {
    if (gWindow != nullptr) {
        gWindow->warpMouse(x, y);
    }
}

Window* mouseFocus() {
    return (SDL_GetAppState() & SDL_APPMOUSEFOCUS) != 0 ? gWindow : nullptr;
}

bool firstWindowMinimized() {
    return gWindow != nullptr && gWindow->minimized();
}

bool firstWindowFocused() {
    return gWindow != nullptr && (SDL_GetAppState() & SDL_APPINPUTFOCUS) != 0;
}

bool firstWindowUnseen() {
    return firstWindowMinimized();
}

void waitForEvent(int ms) {
    // SDL 1.2 has no wait with a time limit, so the game sleeps for it and the next poll takes
    // whatever came.
    SDL_Delay(static_cast<Uint32>(ms));
}

std::optional<ScreenRefreshes> screenRefreshes() {
    return std::nullopt;
}

bool waitForScreenRefresh() {
    return false;
}

void* glProcAddress(const char* name) {
    return SDL_GL_GetProcAddress(name);
}

CursorPtr createCursor(const std::uint8_t* rgba, unsigned width, unsigned height, unsigned hotX, unsigned hotY) {
    // A picture of two shades and what is clear: dark where the picture is dark, white where it is
    // light, and clear where it is more clear than not. Rows are a whole number of bytes long.
    const unsigned stride = (width + 7) / 8;
    std::vector<Uint8> data(std::size_t{stride} * height, 0), mask(std::size_t{stride} * height, 0);
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const std::uint8_t* pixel = rgba + (std::size_t{y} * width + x) * 4;
            if (pixel[3] < 128) {
                continue;
            }
            const unsigned light = (pixel[0] * 30u + pixel[1] * 59u + pixel[2] * 11u) / 100u;
            const Uint8 bit = static_cast<Uint8>(0x80u >> (x % 8));
            mask[std::size_t{y} * stride + x / 8] |= bit;
            if (light < 128) {
                data[std::size_t{y} * stride + x / 8] |= bit;
            }
        }
    }
    SDL_Cursor* made = SDL_CreateCursor(data.data(), mask.data(), static_cast<int>(stride * 8), static_cast<int>(height), static_cast<int>(hotX),
                                        static_cast<int>(hotY));
    return CursorPtr(reinterpret_cast<Cursor*>(made));
}

void setCursor(const Cursor* cursor) {
    SDL_Cursor* shown = cursor ? reinterpret_cast<SDL_Cursor*>(const_cast<Cursor*>(cursor)) : gDefaultCursor;
    if (shown != nullptr) {
        SDL_SetCursor(shown);
    }
}

void showCursor() {
    SDL_ShowCursor(SDL_ENABLE);
}

void hideCursor() {
    SDL_ShowCursor(SDL_DISABLE);
}

void CursorDeleter::operator()(Cursor* cursor) const {
    SDL_FreeCursor(reinterpret_cast<SDL_Cursor*>(cursor));
}

} // namespace ts2::platform
