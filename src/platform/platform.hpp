// What the game needs of the system under it: a window with an OpenGL context, the keyboard and
// mouse, cursors, message boxes, and the folders it keeps things in. Behind it is SDL 3, or SDL 1.2
// where there is no SDL 3 (Mac OS X on PowerPC), chosen when the game is built (NEOTS2_PLATFORM).
#pragma once

#include "platform/gamepad.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ts2::platform {

// Starts the video system. False, with lastError() saying why, when it can't.
[[nodiscard]] bool init();
void quit();
[[nodiscard]] std::string lastError();

// Nanoseconds from a start near the program's own (a count from the computer's start would be too large
// for the floats animations are timed in), and a pause for the thread.
[[nodiscard]] std::uint64_t ticksNs();
void delayMs(std::uint32_t milliseconds);

// The keys the game uses. A key it doesn't use is Unknown.
enum class Key : std::uint8_t {
    Unknown,
    A, C, D, E, F, G, H, I, J, L, N, P, Q, R, S, T, U, V, W, X, Y, Z,
    Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
    Pad0, Pad1, Pad2, Pad3, PadPlus, PadMinus,
    Comma, Period, Minus, Equals, Grave, OpenBracket, CloseBracket, Backslash,
    Tab, Escape, Pause, Backspace, Insert, Delete, Return, Space,
    PageUp, PageDown, Home, End,
    F1, F2, F3, F5, F6, F7, F8, F9, F10,
    Up, Down, Left, Right,
    Shift,  // either Shift key, as the game reads them
};

enum class MouseButton : std::uint8_t { Left, Middle, Right, Other };

struct Event {
    enum class Type : std::uint8_t { Quit, KeyDown, KeyUp, MouseMotion, MouseDown, MouseUp, MouseWheel, Text };
    Type type = Type::Quit;
    // A key event: the key by what is printed on it (so the Q key of a French keyboard is A), and by
    // where it is (so W is above S on every layout). The same where the system doesn't tell them apart.
    Key key = Key::Unknown;
    Key scancode = Key::Unknown;
    // The Windows virtual-key code the keyboard layout gives the key, which the game's keys are
    // matched by. 0 on other systems or when the layout gives none.
    std::uint16_t systemKey = 0;
    bool repeat = false;  // the key is held and this is not its first press
    bool shift = false, ctrl = false, alt = false;  // for a key or the mouse, the modifier keys held with it
    // A mouse event: the pointer in the window's own units, and for motion how far it moved.
    float x = 0, y = 0;
    float xrel = 0, yrel = 0;
    MouseButton button = MouseButton::Other; // for a button's press or release (no event but one of those is a click of Left)
    std::uint8_t buttons = 0;                // for motion, the buttons held: one bit for each MouseButton
    float wheel = 0;                         // for the wheel, notches (positive: away from the player)
    std::string text;                        // typed text (UTF-8), sent only while text input is on

    [[nodiscard]] bool held(MouseButton b) const { return (buttons >> static_cast<unsigned>(b)) & 1u; }
};

// How often pollEvent has run, so another thread can tell whether the program still responds.
inline std::atomic<std::uint32_t> eventPolls{0};

// The next event the game uses, false when there is none. Others are skipped.
[[nodiscard]] bool pollEvent(Event& out);
[[nodiscard]] bool keyHeld(Key key);
// Whether either Ctrl key is held. Ctrl is not one of the keys above, so its presses send no events.
[[nodiscard]] bool ctrlHeld();
// Whether either Alt key is held, the same way.
[[nodiscard]] bool altHeld();
// Text events for typing (with the system's keyboard layout and input methods), off until started.
void startTextInput();
void stopTextInput();
// The system clipboard's text (UTF-8). Empty when it holds none or the system has no clipboard.
[[nodiscard]] std::string clipboardText();
void setClipboardText(const std::string& text);
// The pointer's place in the window that has it.
void mousePosition(float& x, float& y);

// Starts listening to game controllers, plugged in now or later. Until then none is looked for.
// Does nothing where the system under the game has no support for them.
void useGamepads();
// What the controllers did since the last call. pollEvent must run first, as it reads them.
[[nodiscard]] GamepadFrame takeGamepadFrame();

// The OpenGL context a window was asked for.
struct GlRequest {
    int major = 2, minor = 1;
    bool compatibility = true;  // the old fixed-function entry points kept, as the oldest drivers have it
    int depthBits = 24;
    bool doubleBuffer = true;
};

struct WindowOptions {
    std::string title;
    int width = 1280, height = 800;
    bool resizable = true;
    int minWidth = 0, minHeight = 0;
    bool hidden = false;
    bool highDensity = true;      // as many pixels as the screen has, where it has more than points
    // Fill the screen's free area (all but the taskbar or dock), title bar included, instead of
    // taking width and height. Where the system can't say where that area is, width and height are kept.
    bool fitScreen = false;
    std::optional<GlRequest> gl;  // a window to draw in with OpenGL
};

// An OpenGL context. Made by a window, and dropped before it.
struct GlContext;
struct GlContextDeleter {
    void operator()(GlContext* context) const;
};
using GlContextPtr = std::unique_ptr<GlContext, GlContextDeleter>;

class Window {
public:
    // Throws a runtime_error saying why when the window can't be made.
    [[nodiscard]] static std::unique_ptr<Window> create(const WindowOptions& options);
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    void setTitle(const std::string& title);
    void show();
    void hide();
    // The size in the window's own units (the mouse's), and in pixels (what is drawn into).
    void size(int& width, int& height) const;
    void sizeInPixels(int& width, int& height) const;
    [[nodiscard]] bool minimized() const;
    void warpMouse(float x, float y);
    // The system's handle for the window (a Windows HWND), null where it has none to give.
    [[nodiscard]] void* nativeHandle() const;

    // OpenGL. A context shares its objects with the one that is current when `shared`. Null when
    // none can be made (a system with one context only makes the first, and not a shared one).
    [[nodiscard]] GlContextPtr createGlContext(bool shared = false);
    // Makes `context` current on this thread (none: releases the thread's). False when it can't.
    bool makeCurrent(GlContext* context);
    void swapBuffers();
    void setSwapInterval(int interval);

    // What the backend keeps for the window.
    struct Impl;
    [[nodiscard]] Impl& impl() const { return *impl_; }

private:
    Window();
    std::unique_ptr<Impl> impl_;
};

// Puts the pointer at a point of the first window, in the window's own units.
void warpMouseInFirstWindow(float x, float y);
// The window the pointer is over, if it is one of the game's.
[[nodiscard]] Window* mouseFocus();
// True while the first window the game opened is minimized.
[[nodiscard]] bool firstWindowMinimized();
// True while the first window has the keyboard, so it is the one the player is using.
[[nodiscard]] bool firstWindowFocused();
// True while nothing of the first window can be seen: minimized, hidden, or covered by other windows
// where the system tells.
[[nodiscard]] bool firstWindowUnseen();
// The first window's size in its own units.
void firstWindowSize(int& width, int& height);
// How much the system scales things on the first window's display: 1.5 at 150%.
[[nodiscard]] float firstWindowDisplayScale();
// Gives the first window this size, in the middle of the screen, or the screen's whole free area
// when it wouldn't fit there.
void resizeFirstWindow(int width, int height);
// Whether the first window covers its whole screen, without a frame. Nothing changes where the
// system can't do it.
void setFirstWindowFullscreen(bool on);
[[nodiscard]] bool firstWindowFullscreen();
// Shows the first window if it was made hidden.
void showFirstWindow();
// A size the first window's screen can show.
struct DisplayMode {
    int width = 0, height = 0;
};
// The sizes its screen offers, each once, smallest first. Empty where the system can't say.
[[nodiscard]] std::vector<DisplayMode> firstWindowDisplayModes();
// All 0 where the system can't say.
struct WindowRoom {
    int width = 0, height = 0;
    int screenWidth = 0, screenHeight = 0;
};
[[nodiscard]] WindowRoom firstWindowRoom();
struct WindowState {
    bool maximized = false, fullscreen = false;
    std::uint32_t screen = 0;
    int screenWidth = 0, screenHeight = 0;
    bool operator==(const WindowState&) const = default;
};
[[nodiscard]] WindowState firstWindowState();
// Some systems keep pollEvent from returning while the player drags the window's edge, and call `redraw`
// meanwhile.
void setResizeRedraw(std::function<void()> redraw);
// Waits until the system has an event for the game, at most `ms` milliseconds.
void waitForEvent(int ms);
// The system's count of screen refreshes and their rate a second. Nullopt where it doesn't count them.
struct ScreenRefreshes {
    std::uint64_t count = 0;
    double rate = 0;
};
[[nodiscard]] std::optional<ScreenRefreshes> screenRefreshes();
// Waits for the screen's next refresh. False, at once, where the system can't.
bool waitForScreenRefresh();
// An OpenGL function of the current context, null if there is none by that name.
[[nodiscard]] void* glProcAddress(const char* name);

// A mouse cursor.
struct Cursor;
struct CursorDeleter {
    void operator()(Cursor* cursor) const;
};
using CursorPtr = std::unique_ptr<Cursor, CursorDeleter>;

// A cursor from RGBA pixels, rows from the top. Null when it can't be made. A system with only black
// and white cursors makes them from the picture's light and dark.
[[nodiscard]] CursorPtr createCursor(const std::uint8_t* rgba, unsigned width, unsigned height, unsigned hotX, unsigned hotY);
// Shows a cursor (none: the system's arrow).
void setCursor(const Cursor* cursor);
void showCursor();
// Hides the pointer. Moves are still the pointer's own, so the game can put it back after each one.
void hideCursor();

enum class MessageKind { Information, Warning, Error };

// A message in a box of the system's own, the player answers with OK. `parent` is the window it
// belongs to, if any. Waits until it is closed.
void showMessageBox(MessageKind kind, const std::string& title, const std::string& text, Window* parent);
// Closing the box means no. True where the system can't show one.
[[nodiscard]] bool askYesNo(const std::string& title, const std::string& text, const std::string& yes, const std::string& no);

// The folder the program is in (empty when that isn't known), with a separator at the end.
[[nodiscard]] std::filesystem::path basePath();
// The folder for the program's own files, made if it isn't there (empty when there is none).
[[nodiscard]] std::filesystem::path prefPath(const char* application);
// The player's Documents folder (empty when that isn't known).
[[nodiscard]] std::filesystem::path documentsFolder();

struct SystemInfo {
    std::string name;  // the system's name, as the log shows it
    int cores = 1;     // logical
    int memoryMb = 0;
};
[[nodiscard]] SystemInfo systemInfo();

// Writes RGBA pixels, rows from the top, as a PNG file.
[[nodiscard]] bool savePng(const std::filesystem::path& path, const std::uint8_t* rgba, unsigned width, unsigned height);

} // namespace ts2::platform
