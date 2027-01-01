#pragma once

#include "content/ui_data.hpp"
#include "ui/fonts.hpp"
#include "ui/tip_layout.hpp"
#include "ui/world_tip.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ts2::ui {

// The texture of a quad that shows the scene's second view.
constexpr int kSecondViewTexture = -2;

// A textured rectangle to draw, in screen pixels from the top left. Texture -1 is a plain color.
struct Quad {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    int texture = -1;
    std::array<float, 4> color{1, 1, 1, 1};
    // The edges it shares with another piece of the same picture: 1 left, 2 top, 4 right, 8 bottom.
    std::uint8_t joined = 0;
    bool moving = false;  // a video's frame
};

// The windows on screen, built from UI scripts: what each draws (its image, its frame of a
// button's image strip, its text) and which button the mouse is over or pressing.
class Screen {
public:
    Screen(content::UiData& data, Fonts& fonts);

    // The game's UI scripts, pictures and texts the windows come from.
    content::UiData& data() { return data_; }
    Fonts& fonts() { return fonts_; }

    // Adds a script's windows. The top window's area is moved to (x, y) (inside `parent`'s area when
    // given). Returns the top window, or -1 when the script is missing.
    int load(std::uint32_t group, std::uint32_t instance, int x, int y, int parent = -1);
    // The same for windows described in code the way a script describes them.
    int addWindows(const std::vector<ui::Window>& windows, int x, int y, int parent = -1);

    // A window by its id within the windows added from `root` (the first match), or -1.
    int find(int root, std::uint32_t id) const;
    // A top window by its id, the one drawn last when several match, or -1. A script can have more
    // than one top window, and load returns only its first.
    int findTop(std::uint32_t id) const;
    // The same among the windows shown in `root` (as if `root` were shown).
    int findShown(int root, std::uint32_t id) const;
    void setVisible(int window, bool visible);
    void setPassive(int window);  // the mouse goes through the window and its children
    void takeMouse(int window);
    bool visible(int window) const;
    void setTakesMouse(int window, bool takes);  // while it doesn't, neither do its children, and none shows a tip
    void setEnabled(int window, bool enabled);  // a disabled button shows its disabled frame and can't be pressed
    void setChecked(int window, bool checked);  // a checked button shows its pressed frame
    bool checked(int window) const;
    // Buttons in the same group (0 or more) act as one: the mouse over any of them lights them all,
    // and a press on one let go over another clicks it. -1 takes the button out of its group.
    void setButtonGroup(int window, int group);
    // Only the buttons of this window and the windows inside it respond to the mouse (-1: all). A
    // tip showing for a window outside it goes away. The window plays a dialog's opening sound the first
    // time, and remove or hideDialog plays the closing one.
    void setModal(int window);
    // The same for a window the game doesn't run as a dialog, or whose sounds play elsewhere.
    void setModalQuietly(int window);
    void hideDialog(int window);
    int modal() const { return modal_; }
    void setText(int window, const std::string& text);
    // A text box's selection (bytes `begin` to `end` of its text, shown in its highlight colour, none
    // when they are equal) and its caret (before byte `at`, none when not given).
    void setSelection(int window, std::size_t begin, std::size_t end);
    void setSelectionColors(int window, const std::array<float, 4>& highlight, const std::array<float, 4>& text);
    void setCaret(int window, std::optional<std::size_t> at);
    // Once a frame. Only the box with the keyboard blinks.
    void blinkCaret(std::uint64_t ms);
    void showCaret(int window);
    // The place in a window's text (a byte index between characters) nearest to screen x.
    std::size_t textIndexAt(int window, int x);
    // A wrapped text box's lines: how many it has, the step between them in pixels, where each
    // starts in its text, and the line shown at its top (kept within its lines).
    int lineCount(int window) const;
    int lineHeight(int window) const;
    // How many whole lines fit inside the window's gutters, at least 1.
    int visibleLines(int window) const;
    std::vector<std::size_t> lineStarts(int window) const;
    void setTopLine(int window, int line);
    int topLine(int window) const;
    // The place in a wrapped text box's text nearest to screen (x, y), as it is scrolled.
    std::size_t textIndexAt(int window, int x, int y);
    void setTextColor(int window, const std::array<float, 4>& color);
    // Drawn over the window's whole area. A moving picture (a video's frame) is enlarged on the GPU
    // by following its edges when the UI Size is above 100%. A still picture is smoothed the same
    // way in the background once it has stayed the same for a moment.
    void setImage(int window, tga::Pixels pixels, bool moving = false);
    // Gives the window the UI image (group, instance) as a script naming it would, magenta made
    // transparent in a window that keys it out. False, with the window unchanged, when there's no
    // such image.
    bool setImage(int window, std::uint32_t group, std::uint32_t instance);
    // Shows only the part of the window's image from (left, top) to (right, bottom) in pixels,
    // stretched over the window's area. An empty part shows the whole image again.
    void setImagePart(int window, const std::array<int, 4>& part);
    // Draws the window's image in nine pieces with corners `margin` pixels square, kept at their
    // size while the edges and middle stretch. 0 stretches the whole image again.
    void setImageMargin(int window, int margin);
    // Whether the window's image repeats across it from its top left. A script's generic window
    // with "blttype=tiled" already does.
    void setTiled(int window, bool tiled);
    // Inside a buffered window, the window takes the place of what was drawn under it before it,
    // instead of blending over it.
    void setCovers(int window, bool covers);
    // The window shows the scene's second view in place of its picture.
    void setSecondView(int window, bool on);
    // The mouse goes through the empty parts of the window's picture.
    void setSeeThrough(int window, bool seeThrough);
    // Multiplies the window's image by a colour (its alpha fades it).
    void setImageColor(int window, const std::array<float, 4>& color);
    // Draws the window and everything in it at `opacity` (0 to 1), as a window with fade effects
    // fades. Each piece is faded on its own, so overlapping pieces show through each other while
    // partly faded.
    void setOpacity(int window, float opacity);
    // Textures added or changed since the last call (a window's own picture or text keeps its
    // texture when it changes).
    std::vector<int> takeChangedTextures();
    void move(int window, int x, int y);  // its area's top left, relative to its parent
    void resize(int window, int w, int h);
    // Draws a top window (one a script was loaded as) over the others.
    void raise(int window);
    // Takes a window out of the one it is in and makes it a top window drawn just under `under`, at
    // the same place on screen.
    void detach(int window, int under);
    // Draws a window just under one of its sibling windows.
    void placeUnder(int window, int sibling);
    // Takes a window and the windows inside it off the screen for good, freeing their pictures and
    // text. Their numbers are given to windows added later.
    void remove(int window);
    // How wide a window's text is in its font, in pixels.
    int textWidth(int window);
    int textWidth(int window, const std::string& text);
    // Cuts the window's text to what fits its box and ends it with `ellipsis`. Text that fits, on one
    // line or wrapped into the box's lines, stays whole.
    void fitText(int window, const std::string& ellipsis);
    // Breaks the window's text into lines that fit its width (from now on).
    void setWrapped(int window, bool wrapped);
    // The height of the window's text as laid out (0 without text).
    int textHeight(int window) const;
    // The step between a wrapped window's text lines in pixels (its whole text height when it isn't
    // broken into lines), and where each of its lines starts in its text.
    int textLineStep(int window) const;
    std::vector<std::size_t> wrappedLineStarts(int window);
    // Makes the window as high as its text plus its top and bottom gutters (autosize). Our text image
    // is 2 pixels taller than its lines, so the last line's descenders aren't cut.
    void fitHeightToText(int window);
    // Makes the window as wide and high as its text plus its gutters.
    void fitToText(int window);
    void fitToCaption(int window);
    // How wide and high a text is in a font (by name or GUID), in pixels.
    std::array<int, 2> textSize(const std::string& font, const std::string& text);
    // A text broken into lines no wider than `width` in a font, as wrapped windows break theirs.
    std::vector<std::string> wrapText(const std::string& font, const std::string& text, int width);
    int x(int window) const;
    int y(int window) const;
    // A window's caption (its text).
    const std::string& text(int window) const;
    // The track id of the sound the window's script names for a press (btnclicksnd), 0 for none.
    std::uint32_t clickSound(int window) const;
    // The same for letting go of it (btnupsnd).
    std::uint32_t releaseSound(int window) const;
    // Called with the button the mouse presses down on, as the game plays a button's press sound then.
    void setPressHandler(std::function<void(int window)> handler) { onPress_ = std::move(handler); }
    // Called with the button the mouse lets go of while still over it.
    void setReleaseHandler(std::function<void(int window)> handler) { onRelease_ = std::move(handler); }
    // The texts of a window's children (a script's table of constants, written as captions).
    std::vector<std::string> childTexts(int window) const;
    // The whole number a table of constants (childTexts) gives `name` ("kName=value"), else `fallback`.
    static int constantOf(const std::vector<std::string>& lines, std::string_view name, int fallback);
    // The same for a color, written "name=red,green,blue" with each from 0 to 255.
    static std::array<float, 4> constantColorOf(const std::vector<std::string>& lines, std::string_view name, const std::array<float, 4>& fallback);
    int width(int window) const;
    int height(int window) const;
    // The size of the window's image (0 x 0 for none).
    std::array<int, 2> imageSize(int window) const;
    // The pixels of the UI image a window shows, or nothing when it has none or shows a painted one.
    std::optional<tga::Pixels> uiImageOf(int window);

    // The mouse moved or a button changed (at `seconds`, for tooltips). Returns the button clicked, if
    // any: the one let go of over, or the one just pressed when it acts on the press (triggerondown).
    std::optional<int> mouse(int x, int y, bool down, double seconds = 0);
    // The right button went down or up. Returns the button right-clicked, if any. It makes the sounds of a left click.
    std::optional<int> rightMouse(int x, int y, bool down);
    // Presses and lets go at (x, y), for clicks no mouse makes. Returns the button clicked, if any.
    std::optional<int> click(int x, int y, double seconds = 0);
    // Whether a button is held down with the mouse still over it.
    bool held(int window) const;
    // The window the mouse at (x, y) goes to, as the game picks it, or -1. Among the top windows the
    // one drawn on top that takes the mouse there gets it, then the same among the windows inside it.
    // Nothing under it is tried, so a panel keeps clicks on its bare parts.
    int mouseWindow(int x, int y) const;
    // The button the mouse at (x, y) goes to, if it goes to one.
    std::optional<int> buttonAt(int x, int y) const;
    // Whether (x, y) is over a shown window that draws something.
    bool over(int x, int y) const;
    // A window's tooltip text (empty: none).
    void setTip(int window, const std::string& text);
    void hideTip();  // until the mouse moves again
    std::string tip(int window) const;
    // A tip pointing at a spot rather than a window, as the game's tip over a Sim in the world: its
    // text in the Default style, shown at once at the spot set by moveSpotTip, with the UI picture
    // `picture` left of it when not 0. Empty text takes it away.
    void setSpotTip(const std::string& text, std::uint32_t picture = 0);
    void moveSpotTip(int x, int y) { spotTip_.at = {x, y}; }
    // The balloon the game shows over a spot of the lot for a short message (see WorldTipLayout):
    // its text in the Default style, wrapped as a tooltip's, pointing at the spot set by
    // moveWorldTip. Empty text takes it away.
    void setWorldTip(const std::string& text);
    void moveWorldTip(int x, int y);
    void queueSound(const std::string& name) {
        constexpr std::size_t kMostWaiting = 16;
        if (!name.empty() && sounds_.size() < kMostWaiting) {
            sounds_.push_back(name);
        }
    }
    std::vector<std::string> takeSounds() { return std::exchange(sounds_, {}); }
    // Ask every frame: it stops in the first frame that doesn't.
    struct HeldSound {
        int window = -1;
        std::string name;
    };
    void holdSound(int window, const std::string& name) {
        constexpr std::size_t kMostHeld = 32;
        if (!name.empty() && heldSounds_.size() < kMostHeld) {
            heldSounds_.push_back({window, name});
        }
    }
    std::vector<HeldSound> takeHeldSounds() { return std::exchange(heldSounds_, {}); }
    std::uint32_t id(int window) const;
    bool isGrid(int window) const;
    int parent(int window) const;
    // Whether a window is `ancestor` or somewhere inside it.
    bool within(int window, int ancestor) const {
        while (window >= 0 && window != ancestor) {
            window = parent(window);
        }
        return window >= 0;
    }
    // A window's top left on screen, in UI pixels.
    std::array<int, 2> position(int window) const { return origin(window); }
    const std::vector<int>& children(int window) const;

    // The screen's size, which tooltips stay inside (0: no limits).
    void setSize(int width, int height) {
        size_ = {width, height};
        data_.setScreenSize(width, height);
    }
    struct Place {
        int window = -1;
        int x = 0, y = 0, w = 0, h = 0;
    };
    [[nodiscard]] std::vector<Place> places() const;
    // Windows that haven't moved since `before` stay in the middle or by their nearest edge after the
    // screen's size changed from `was`.
    void refit(const std::vector<Place>& before, std::array<int, 2> was);
    // How many window pixels a UI pixel takes when the UI is enlarged (UI Size). Text is then also
    // drawn that much sharper for the GPU, laid out as before, and the game's UI pictures are
    // enlarged by following their edges (see edgeUpscale2x) instead of shown as blocks of pixels.
    void setTextSharpness(float sharpness);
    float uiSize() const { return textSharpness_; }
    std::array<int, 2> size() const { return size_; }

    // What to draw. A tooltip shows once the mouse has rested on a button for a while (at `seconds`).
    std::vector<Quad> quads(double seconds = 0) const;
    // The same into `out`, emptied first, so a caller can keep its storage between frames.
    void quads(double seconds, std::vector<Quad>& out) const;
    const std::vector<tga::Pixels>& textures() const { return textures_; }
    // Hands over a texture's pixels for the GPU. The screen keeps the texture's size and which of
    // its texels are visible, all that a mouse test reads after that.
    tga::Pixels takePixels(int texture);
    // The size of the sharper copy the GPU gets for a text texture, or 0 x 0 when it has none.
    std::array<std::uint32_t, 2> sharpSize(int texture) const;

private:
    enum class Kind { Generic, Bitmap, Button, Text, TextEdit, Rect, Other };
    enum class ButtonState { Normal, Hover, Pressed, Disabled };
    enum class HAlign { Left, Centre, Right };
    enum class VAlign { Top, Middle, Bottom };
    enum class ModalUse { None, Quiet, Dialog };
    struct Window {
        Kind kind = Kind::Other;
        std::uint32_t id = 0;
        int parent = -1;
        std::vector<int> children;
        int x = 0, y = 0, w = 0, h = 0;  // relative to the parent
        bool visible = true;
        int image = -1;                  // texture
        bool ownImage = false;           // the texture is this window's own (not a shared UI image)
        bool moving = false;             // its own image is a video's frame
        std::array<int, 4> imageRect{};  // part of the image shown (imagerect), when set
        std::array<int, 4> part{};       // part of the image stretched over the window (setImagePart), when set
        std::array<float, 4> imageColor{1, 1, 1, 1};
        float opacity = 1;
        bool edge = false;               // the image is stretched around its border (edgeimage)
        bool grid = false;               // a script's grid (IGZWinGrid)
        bool tiled = false;              // the image repeats across the window from its top left (see setTiled)
        int edgeMargin = 0;              // the corners' size in pixels when set, a third of the image otherwise
        bool mouseOff = false;
        bool passive = false;            // shown only: the mouse goes through it to what is under it
        // How the window takes the mouse. A disabled window or one with winflag_ignoremouse lets it
        // through, and buttons are enabled by their state instead. A container (winflag_container)
        // takes it only over a shown child, and so do generic windows and flat rectangles of the
        // classes 0x49495e7f and 0x0c683787 with winflag_mousetrans. A buffered window with
        // winflag_mousetrans lets it through where nothing it draws shows, when its buffer has a key
        // colour (winflag_pbufftrans) or winflag_premulalpha.
        bool enabled = true, ignoresMouse = false, container = false, overChildren = false, seeThrough = false;
        // A caption box (button class 0x4ca92f03, such as Simology's trait names) takes the mouse only
        // over its caption: one line high and the text's width, placed as the caption is drawn.
        bool captionHit = false;
        // Drawn through a buffer whose magenta (255, 0, 255) shows through (winflag_pbufftrans), as
        // is everything inside it.
        bool keyed = false;
        // Drawn through a buffer its own size (winflag_pbuff), so nothing in it shows outside its area.
        bool buffered = false;
        bool inBuffer = false;  // it or a window it is in is buffered
        bool covers = false;    // see setCovers
        bool secondView = false;  // see setSecondView
        bool blends = true;     // winflag_alphablend is not "no"
        bool fadeEffects = false;
        ModalUse modalUse = ModalUse::None;
        bool toggle = false;             // a toggle button (style=toggle): pressed frame only while checked
        bool holdsChecked = false;       // toggle=on: a toggle button that looks pressed while held too
        std::optional<std::array<float, 4>> background;  // a picture window's fill under its picture
        bool autosize = false;           // a button sized to its caption (autosize)
        bool checkBox = false;           // a check box or radio button (style=checkbox, radiobtn or radiocheck)
        bool radioCheck = false;         // a radio button drawn from an 8-frame picture (style=radiocheck)
        int group = -1;                  // see setButtonGroup
        std::string text, font;
        std::uint32_t clickSound = 0;  // btnclicksnd's track id
        std::uint32_t releaseSound = 0;  // btnupsnd's track id
        bool actsOnPress = false;    // triggerondown=on: a click counts when the mouse goes down
        bool shiftsCaption = false;  // shiftcaption: its caption moves a pixel right and down while held
        HAlign hAlign = HAlign::Left;  // the text's place in the window (align)
        VAlign vAlign = VAlign::Top;
        std::array<float, 4> textColor{1, 1, 1, 1};
        std::optional<std::array<float, 4>> disabledTextColor;  // a button's text while disabled
        // A button's text under the pointer or held down (colorfonthilited), as a stereo's station names
        // and the Game Tip Encyclopedia's rows light up.
        std::optional<std::array<float, 4>> hoverTextColor;
        std::array<int, 4> gutters{};  // left, top, right, bottom
        bool wrapped = false, showCaption = true;
        bool wrapCaption = false;  // a button's caption measured as wrapped lines (wrapcaption)
        // A button caption's lines as the game's font engine measures them (Type 1 and TrueType faces), and how
        // many lines it has. The caption is then placed as the game places it.
        std::optional<LineMetrics> captionLine;
        // A text box's first baseline below its top gutter, the font's line spacing plus its ascent
        // as the game's font engine measures them, where known.
        std::optional<int> editBaseline;
        int captionWidth = 0;  // a button caption's widest line, without trailing spaces
        int lines = 1;
        bool paint = true;  // a generic window draws its image
        int textImage = -1;
        std::string tip;
        // The tip's title and body drawn into one image, how far its text area's top is below the
        // image's, and the text area's width and height as the game measures them.
        int tipImage = -1, tipTop = 0, tipWidth = 0, tipHeight = 0;
        bool tipTimeout = true;  // the tip hides after a while (tipstimeout)
        int baseline = 0;
        // A text window in a Type 1 or TrueType font: each line's width without trailing spaces (empty for
        // other text), the height of a line's band in the text image, and, for it and a button
        // caption in such a font, the step between lines and the first baseline's distance below
        // the top of the text, all as the game measures them. `fontHeight` is the font's line
        // height without its spacing.
        std::vector<int> lineWidths;
        int band = 0, lineStep = 0, firstBaseline = 0, fontHeight = 0;
        ButtonState state = ButtonState::Normal;
        bool checked = false;
        // A text box: its selection in bytes, its caret's byte, and their colours (highlightcolor,
        // colorfonthilited, caretcolor).
        std::size_t selectionBegin = 0, selectionEnd = 0;
        std::optional<std::size_t> caret;
        bool caretShown = false;
        std::uint64_t caretFlipMs = 0;  // 0 before the first frame with the keyboard
        std::array<float, 4> highlightColor{0, 0, 1, 1}, selectedTextColor{1, 1, 1, 1}, caretColor{0, 0, 0, 1};
        // A wrapped text box: each line's first byte in its text, the step between its lines, and
        // the line shown at its top.
        std::vector<std::size_t> lineStarts;
        int lineHeight = 0, topLine = 0;
    };

    int add(const ui::Window& w, int parent);
    // `sharp` is a larger copy the GPU gets in place of the pixels: text (see TextImage), shown one
    // texel to a window pixel, or with `text` false an enlarged picture, stretched as the pixels are.
    int texture(tga::Pixels pixels, tga::Pixels sharp = {}, bool text = true);
    // A UI image's pixels as the screen uses them, or nothing when there's no such image.
    std::optional<tga::Pixels> uiPixels(std::uint32_t group, std::uint32_t instance, bool keyed);
    // Starts making the enlarged copy of a UI picture the GPU gets in the background, when the UI is
    // enlarged. The picture shows as it is until the copy is taken in (see takeSmoothed).
    void startSmoothing(int texture, const tga::Pixels& pixels);
    // Takes in the enlarged copies made so far, for pictures that haven't changed meanwhile.
    void takeSmoothed();
    // Makes the smoothed copies of every UI image read so far again, after the UI's size changed.
    void resmoothPictures();
    // The texture of a UI image, read once and shared, or -1 when there's no such image.
    int uiImage(std::uint32_t group, std::uint32_t instance, bool keyed);
    // Gives a texture new pixels in place, with the same clear texel fix as texture().
    void replaceTexture(int texture, tga::Pixels pixels, tga::Pixels sharp = {}, bool text = true);
    void release(int texture);
    void layoutText(int window);
    std::vector<std::string> wrapLines(const Window& w, const FontStyle& style) const;
    std::vector<std::string> wrapAt(const std::string& text, const FontStyle& style, int room) const;
    // Where each line of a wrapped text box's text starts, breaking lines as wrapAt does.
    std::vector<std::size_t> wrapStarts(const Window& w, const FontStyle& style) const;
    // Where each line of `text` starts when it is broken into lines `room` pixels wide in a style,
    // as the game breaks them (see lineBreaks): 0, then each line's first byte. A word wider than a
    // line stays whole, or with `cutsWords` goes on in the next line, as in a text box.
    std::vector<std::size_t> breakLines(const std::string& text, const FontStyle& style, int room, bool cutsWords = false) const;
    // Each further line's first byte.
    std::vector<std::size_t> cutWord(std::string_view word, const FontStyle& style, int room) const;
    void emitLines(const Window& w, float x0, float y0, std::vector<Quad>& out) const;
    // Draws a window's tooltip text into an image, if it has a tip and none is drawn yet.
    void drawTip(Window& window);
    // Shows the tip of the window the mouse came to: its popup UI script when the tip names one
    // that loads, else the drawn box.
    void showTip(int window);
    // Loads, fills and places a tip's popup script. -1 when the script doesn't load.
    int loadTipPopup(const TipText& tip);
    // Lines of `text` wrapped in `style` as the game measures a tip's text: 240 pixels wide, wider
    // by 10 at a time while the lines are taller than 500. Gives the widest line as measured.
    std::vector<std::string> tipLines(const std::string& text, const FontStyle& style, int& widest);
    // Drawn lines put in one image, each with its baseline below the text area's top. `above` is how
    // far a glyph reaches above that top, where the image starts.
    struct PlacedLine {
        TextImage text;
        int baseline = 0;
    };
    // The lines' sharp pictures go into `sharp` the same way, `sharpness` times larger.
    static tga::Pixels stackLines(const std::vector<PlacedLine>& placed, int& above, float sharpness, tga::Pixels& sharp);
    // A tip's frame, w by h at (x, y), and its text image with its baseline at `baselineY`. The frame
    // is a dark blue border and a see-through beige inside on all but its last 2 columns and 3 rows,
    // which hold a soft shadow.
    void emitTip(int x, int y, int w, int h, int image, int baseline, int baselineY, std::vector<Quad>& out, int indent = 0) const;
    // All lines of a tip's text as one picture. `above` is how far it reaches over the first line's top.
    int tipTextImage(const std::string& text, int& width, int& height, int& above);
    // The topmost shown window with a tip under the mouse, or -1 when none. With `within`, only
    // windows inside that one count.
    bool mouseOff(int window) const;
    int tipWindowAt(int x, int y, int within = -1) const;
    // Every window in the order drawn, so the last one at a point is the one on top.
    std::vector<int> drawOrder() const;
    // Whether a window can get the mouse: shown, enabled and not letting it through.
    bool takesMouse(int window) const;
    // Whether (x, y) is a window's own for the mouse, by its area and the rules of its kind.
    bool holds(int window, int x, int y) const;
    // Whether a shown window inside `window`, or `window` itself, holds (x, y). With `ignoring`
    // false, windows that ignore the mouse don't count.
    bool shownHolds(int window, int x, int y, bool ignoring) const;
    // Whether anything `window` draws, itself or inside it, shows at (x, y).
    bool drawnAt(int window, int x, int y) const;
    bool overCaption(int window, int x, int y) const;
    // The window the mouse at (x, y) goes to among `windows` and those inside them, or -1.
    int mouseWindowIn(const std::vector<int>& windows, int x, int y) const;
    std::array<int, 2> origin(int window) const;
    bool shown(int window) const;
    bool inside(int window, int root) const;
    // Whether button `window` is `other` or in its group.
    bool sameButton(int window, int other) const;
    static constexpr std::size_t kNoBuffer = static_cast<std::size_t>(-1);
    // `bufferStart` is where the quads of the buffered window it is in begin, kNoBuffer outside one.
    void emit(int window, std::vector<Quad>& out, std::size_t bufferStart = kNoBuffer) const;
    static void cutOut(std::vector<Quad>& quads, std::size_t start, float x0, float y0, float x1, float y1);
    static void clip(std::vector<Quad>& quads, std::size_t start, float x0, float y0, float x1, float y1);

    content::UiData& data_;
    Fonts& fonts_;
    std::vector<Window> windows_;
    std::vector<int> roots_;
    std::vector<tga::Pixels> textures_;
    std::vector<tga::Pixels> sharp_;  // by texture, the copy the GPU gets instead, or empty
    std::vector<std::array<std::uint32_t, 2>> sharpSize_;  // by texture, the size of that copy, kept once handed over
    float textSharpness_ = 1;
    std::vector<std::uint32_t> textureVersion_;  // by texture, counted up each time it changes
    struct Smoothing {
        int texture = -1;
        std::uint32_t version = 0;
        std::future<tga::Pixels> copy;
    };
    std::vector<Smoothing> smoothing_;
    // Pictures set by the game's code, smoothed once they have stayed the same for a moment, so a
    // picture changed every frame (a meter, an animation) isn't enlarged over and over.
    struct Still {
        std::uint32_t version = 0;
        std::chrono::steady_clock::time_point set;
        tga::Pixels pixels;
    };
    std::map<int, Still> stills_;
    // By texture, whether each texel is visible, kept once its pixels were handed over.
    std::vector<std::vector<bool>> visible_;
    std::map<std::uint64_t, int> images_;  // texture by image key
    std::map<std::uint64_t, int> keyedImages_;  // the same with their magenta made transparent
    int pressed_ = -1, rightPressed_ = -1;
    bool mouseDown_ = false, actedOnPress_ = false;
    std::function<void(int window)> onPress_, onRelease_;
    int modal_ = -1;
    void endDialog(int window);
    std::array<int, 2> size_{0, 0};
    int hover_ = -1;          // the button with a tip, or else the window with a tip, the mouse is over
    struct SpotTip {
        std::string text;
        int image = -1, width = 0, height = 0, above = 0;
        std::uint32_t pictureId = 0;
        int picture = -1;
        std::array<int, 2> at{0, 0};
    } spotTip_;
    struct WorldTip {
        std::string text;
        int textImage = -1, textWidth = 0, textHeight = 0, above = 0, image = -1;
        std::array<int, 2> at{0, 0};
        WorldTipLayout layout;
    } worldTip_;
    std::optional<tga::Pixels> worldTipCells_;  // the balloon's cell picture, read on first use
    void layWorldTip();
    double hoverSince_ = 0;
    bool largeTip_ = false;
    int tipPopup_ = -1;  // the hovered window's tip popup, while one is loaded
    int tipPopupOwner_ = -1;    // the window whose tip the popup shows
    double tipPopupSince_ = 0;  // when the mouse came to that window
    // A tip popup fading out after the mouse left its window: from the opacity it had then, at
    // `since`, down to nothing.
    struct {
        int window = -1;
        double since = 0;
        float from = 0;
    } fadingTip_;
    // Hides the tip popup, fading it out from where its own fade has reached at `seconds`.
    void fadeOutTipPopup(double seconds);
    std::vector<std::string> sounds_;
    std::vector<HeldSound> heldSounds_;
    int white_ = -1;          // a white texture for plain colors
    std::vector<int> changed_;
    std::vector<int> freeWindows_, freeTextures_;  // slots of removed windows and their pictures, for reuse
};

} // namespace ts2::ui
