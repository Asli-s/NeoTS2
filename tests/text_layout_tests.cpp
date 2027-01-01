// Text windows and button captions laid out by Screen, with our own tiny Type 1 font
// (tests/data/neots2_test.pfa, made by make_test_font.py) in place of the game's fonts.
#include "test_resources.hpp"
#include "test_support.hpp"

#include "content/ui_data.hpp"
#include "ui/edge_upscale.hpp"
#include "ui/font_metrics.hpp"
#include "ui/line_breaks.hpp"
#include "ui/fonts.hpp"
#include "ui/screen.hpp"

#include <array>
#include <climits>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <set>

namespace {

namespace fs = std::filesystem;
using ts2::ui::Fonts;
using ts2::ui::Screen;

std::vector<std::uint8_t> testFont() {
    std::ifstream in(fs::path(NEOTS2_SOURCE_DIR) / "tests" / "data" / "neots2_test.pfa", std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// The test font's lines as the game measures them: its 'f' is 714 units tall and its 'g' 230 deep.
ts2::ui::LineMetrics measures(int size) {
    return ts2::ui::typeOneLine(714, -230, 1000, size);
}

// A screen with no game data, drawing with the test font in the given FontStyle.ini styles.
struct Rig {
    explicit Rig(const std::string& styles)
        : data(emptyFolder()), fonts("[Font Styles]\n" + styles, {testFont()}), screen(data, fonts) {}
    static fs::path emptyFolder() {
        const fs::path folder = fs::temp_directory_path() / "neots2_text_layout_tests";
        fs::create_directories(folder);
        return folder;
    }
    ts2::content::UiData data;
    Fonts fonts;
    Screen screen;
};

ts2::ui::Window window(const std::string& iid, const std::string& area, const std::string& font, const std::string& align,
                       const std::string& caption, bool wrapped = false) {
    return {{{"iid", iid},
             {"winflag_visible", "yes"},
             {"area", area},
             {"font", font},
             {"align", align},
             {"gutters", "(2,2)"},
             {"caption", caption},
             {"showcaption", "yes"},
             {"wrapped", wrapped ? "yes" : "no"}},
            {}};
}

// The rows and columns of the screen where the text's glyphs are inked (half covered or more).
struct Ink {
    std::vector<int> rows;
    int left = INT_MAX, right = INT_MIN;
    // The last row of each run of inked rows: the row above each line's baseline for our glyphs.
    std::vector<int> lineBottoms() const {
        std::vector<int> out;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (i + 1 == rows.size() || rows[i + 1] != rows[i] + 1) {
                out.push_back(rows[i]);
            }
        }
        return out;
    }
};

Ink ink(const Screen& screen) {
    std::set<int> rows;
    Ink out;
    for (const auto& q : screen.quads()) {
        const auto& t = screen.textures()[static_cast<std::size_t>(q.texture)];
        const float u = q.u0 * static_cast<float>(t.width), v = q.v0 * static_cast<float>(t.height);
        for (int y = static_cast<int>(q.y0); y < static_cast<int>(q.y1); ++y) {
            for (int x = static_cast<int>(q.x0); x < static_cast<int>(q.x1); ++x) {
                const int ix = static_cast<int>(u + static_cast<float>(x) - q.x0), iy = static_cast<int>(v + static_cast<float>(y) - q.y0);
                if (ix < 0 || iy < 0 || ix >= static_cast<int>(t.width) || iy >= static_cast<int>(t.height) ||
                    t.rgba[(static_cast<std::size_t>(iy) * t.width + static_cast<std::size_t>(ix)) * 4 + 3] < 128) {
                    continue;
                }
                rows.insert(y);
                out.left = std::min(out.left, x);
                out.right = std::max(out.right, x);
            }
        }
    }
    out.rows.assign(rows.begin(), rows.end());
    return out;
}

// A text window's first baseline is its top gutter plus the font's line spacing plus the game's
// ascent below the window's top, and its text starts at the left gutter.
void textLinesSitOnTheGameBaseline() {
    Rig rig("Plain = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    rig.screen.addWindows({window("IGZWinText", "(0,0,200,40)", "Plain", "lefttop", "H")}, 10, 20);
    const Ink plain = ink(rig.screen);
    CHECK(!plain.rows.empty() && plain.rows.back() == 20 + 2 + measures(20).ascent - 1);
    CHECK(plain.rows.size() == 14);  // 'H' is 700 units tall
    CHECK(plain.left == 12);

    Rig spaced("Spaced = \"NeoTS2 Test\", \"22\", \"bold|linespacing=3\"\n");
    spaced.screen.addWindows({window("IGZWinText", "(0,0,200,40)", "Spaced", "lefttop", "H")}, 0, 0);
    const Ink s = ink(spaced.screen);
    CHECK(!s.rows.empty() && s.rows.back() == 2 + 3 + measures(22).ascent - 1);
}

// A wrapped text box breaks its text between words where a line would get too wide, keeping it as
// typed, and a click finds the place nearest to it on the line under it, counting the box's scroll.
void textBoxesKeepTheirLines() {
    Rig rig("Plain = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    const std::string text = "HH HH HH\nHHHH";
    // Room inside the gutters for "HH HH" and half of another "HH".
    const int hh = rig.fonts.width(rig.fonts.style("Plain"), "HH");
    const int room = rig.fonts.width(rig.fonts.style("Plain"), "HH HH") + hh / 2;
    const std::string area = "(0,0," + std::to_string(room + 4) + ",40)";
    const int box = rig.screen.addWindows({window("IGZWinTextEdit", area, "Plain", "lefttop", text, true)}, 0, 0);
    rig.screen.setText(box, text);
    CHECK(hh > 0);
    const auto starts = rig.screen.lineStarts(box);
    CHECK((starts == std::vector<std::size_t>{0, 6, 9}));
    const int step = rig.screen.lineHeight(box);
    CHECK(step > 0);
    CHECK(rig.screen.textIndexAt(box, 2, 2) == 0);
    CHECK(rig.screen.textIndexAt(box, 2 + hh, 2 + step) == 8);
    rig.screen.setTopLine(box, 1);
    CHECK(rig.screen.textIndexAt(box, 2, 2) == 6);
    rig.screen.setTopLine(box, 9);
    CHECK(rig.screen.topLine(box) == 2);
    // A wrapped text window breaks the same way, and its lines step evenly.
    const int plain = rig.screen.addWindows({window("IGZWinText", area, "Plain", "lefttop", text, true)}, 0, 0);
    CHECK((rig.screen.wrappedLineStarts(plain) == std::vector<std::size_t>{0, 6, 9}));
    const int lineStep = rig.screen.textLineStep(plain);
    CHECK(lineStep > 0 && rig.screen.textHeight(plain) == 3 * lineStep);
}

void textBoxesCutWideWords() {
    Rig rig("Plain = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    const int h = rig.fonts.width(rig.fonts.style("Plain"), "H");
    CHECK(h > 2);
    const auto startsIn = [&](const std::string& iid, const std::string& text, int room) {
        const std::string area = "(0,0," + std::to_string(room + 4) + ",200)";
        const int box = rig.screen.addWindows({window(iid, area, "Plain", "lefttop", text, true)}, 0, 0);
        rig.screen.setText(box, text);
        return rig.screen.wrappedLineStarts(box);
    };
    using Starts = std::vector<std::size_t>;
    CHECK((startsIn("IGZWinTextEdit", "HHHHHH HH", 2 * h + h / 2) == Starts{0, 2, 4, 7}));
    CHECK((startsIn("IGZWinTextEdit", "H\nHHHHHH", 2 * h + h / 2) == Starts{0, 2, 4, 6}));
    CHECK((startsIn("IGZWinTextEdit", "HHHH", 2 * h) == Starts{0, 1, 2}));
    CHECK((startsIn("IGZWinTextEdit", "HHH", h / 2) == Starts{0, 1, 2}));
    CHECK((startsIn("IGZWinText", "HHHHHH HH", 2 * h + h / 2) == Starts{0, 7}));
    CHECK((startsIn("IGZWinTextEdit", "HHHH\xE0\xB8\x81", h) == Starts{0}));
}

void textBoxesStepByTheFontsHeight() {
    Rig rig("Tall = \"NeoTS2 Test\", \"40\", \"bold|linespacing=3\"\n");
    const int box = rig.screen.addWindows({window("IGZWinTextEdit", "(0,0,200,100)", "Tall", "lefttop", "", true)}, 0, 0);
    rig.screen.setText(box, "H\nH");
    CHECK(measures(40).height == 41 && rig.screen.lineHeight(box) == 44);
    const auto bottoms = ink(rig.screen).lineBottoms();
    CHECK(bottoms.size() == 2 && bottoms[1] - bottoms[0] == 44);
}

void addedStylesNeedTheirFont() {
    Rig rig("Default = \"NeoTS2 Test\", \"11\", \"bold\"\n");
    CHECK(!rig.fonts.addStyle("Extra = \"No Such Font\", \"17\", \"\", 0x00000000"));
    CHECK(rig.fonts.style("Extra").size == 11);
    CHECK(rig.fonts.addStyle("Extra = \"NeoTS2 Test\", \"17\", \"\", 0x00000000"));
    CHECK(rig.fonts.style("Extra").size == 17 && rig.fonts.style("Default").size == 11);
}

// Lines step by the font's line height plus its spacing, and each is centred on its own: half the
// area's width less half the line's (trailing spaces not counted), each half rounded toward zero.
void textLinesStepAndCentreOneByOne() {
    Rig rig("Spaced = \"NeoTS2 Test\", \"20\", \"bold|linespacing=2\"\n");
    rig.screen.addWindows({window("IGZWinText", "(0,0,201,120)", "Spaced", "centertop", "H\nHH   \nH", true)}, 0, 0);
    const auto bottoms = ink(rig.screen).lineBottoms();
    const int step = measures(20).height + 2;
    CHECK(bottoms.size() == 3 && bottoms[1] - bottoms[0] == step && bottoms[2] - bottoms[1] == step);

    Rig one("Plain = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    one.screen.addWindows({window("IGZWinText", "(0,0,201,40)", "Plain", "centertop", "HH   ")}, 0, 0);
    const int width = one.fonts.width(one.fonts.style("Plain"), "HH");
    CHECK(ink(one.screen).left == 2 + (199 - 2) / 2 - width / 2);
}

// Centred text sits at half the height its lines leave in the window (gutters not counted), and
// bottom text that far up from the bottom gutter.
void textCentresAndSinksAsTheGame() {
    const auto m = measures(20);
    Rig middle("Plain = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    middle.screen.addWindows({window("IGZWinText", "(0,0,200,41)", "Plain", "leftcenter", "H")}, 0, 0);
    const Ink a = ink(middle.screen);
    CHECK(!a.rows.empty() && a.rows.back() == (41 - m.height) / 2 + m.ascent - 1);

    Rig bottom("Plain = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    bottom.screen.addWindows({window("IGZWinText", "(0,0,200,41)", "Plain", "leftbottom", "H")}, 0, 0);
    const Ink b = ink(bottom.screen);
    CHECK(!b.rows.empty() && b.rows.back() == 41 - 2 - m.height + m.ascent - 1);
}

// A button's caption is centred between its gutters by the font's line height, and its baseline
// is the line spacing plus the ascent below that.
void buttonCaptionsTakeTheLineSpacing() {
    Rig rig("Button = \"NeoTS2 Test\", \"20\", \"bold|linespacing=3\"\n");
    // A button's caption comes from a string resource or from code.
    const int button = rig.screen.addWindows({window("IGZWinBtn", "(0,0,100,34)", "Button", "center", "")}, 0, 0);
    rig.screen.setText(button, "H");
    const auto m = measures(20);
    const Ink caption = ink(rig.screen);
    CHECK(!caption.rows.empty() && caption.rows.back() == 2 + (34 - 4 - m.height) / 2 + 3 + m.ascent - 1);
}

void buttonsFitTheirCaption() {
    Rig rig("Button = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    Screen& s = rig.screen;
    const int button = s.addWindows({window("IGZWinBtn", "(0,0,100,34)", "Button", "center", "")}, 0, 0);
    s.setText(button, "H");
    s.fitToCaption(button);
    const int narrow = s.width(button);
    CHECK(narrow == s.textWidth(button) + 4 && s.height(button) == measures(20).height + 4);
    s.setText(button, "HHH");
    s.fitToCaption(button);
    CHECK(s.width(button) > narrow);
    s.fitToCaption(-1);
}

// Styles with the same face, size and marks share their font as in the game: the last style that
// sets a line spacing sets it for all, a style without one changes nothing, and a private style
// or another size keeps its own.
void fontStylesShareTheirFont() {
    Rig rig("A = \"NeoTS2 Test\", \"16\", \"bold\"\n"
            "B = \"NeoTS2 Test\", \"16\", \"bold|linespacing=3\"\n"
            "C = \"NeoTS2 Test\", \"16\", \"bold|private\"\n"
            "D = \"NeoTS2 Test\", \"18\", \"bold\"\n"
            "E = \"NeoTS2 Test\", \"16\", \"bold|underline\"\n"
            "F = \"NeoTS2 Test\", \"20\", \"bold|linespacing=2\"\n"
            "G = \"NeoTS2 Test\", \"20\", \"bold\"\n"
            "H = \"NeoTS2 Test\", \"22\", \"bold|xscale=0.8\"\n"
            "I = \"NeoTS2 Test\", \"22\", \"bold\"\n");
    const auto& f = rig.fonts;
    CHECK(f.style("A").lineSpacing == 3 && f.style("B").lineSpacing == 3);
    CHECK(f.style("C").lineSpacing == 0 && f.style("D").lineSpacing == 0 && f.style("E").lineSpacing == 0);
    CHECK(f.style("F").lineSpacing == 2 && f.style("G").lineSpacing == 2);
    CHECK(f.style("I").xScale == 0.8f);
}

// Guards for broken text and fonts: a cleared text has no height, lines never step upward, and a
// text picture never grows past the largest the GPU takes.
void textGuardsHold() {
    Rig rig("Plain = \"NeoTS2 Test\", \"20\", \"bold\"\nBroken = \"NeoTS2 Test\", \"21\", \"bold|linespacing=-2048\"\n");
    const int plain = rig.screen.addWindows({window("IGZWinText", "(0,0,200,40)", "Plain", "lefttop", "H")}, 0, 0);
    CHECK(rig.screen.textHeight(plain) == measures(20).height);
    rig.screen.setText(plain, "");
    CHECK(rig.screen.textHeight(plain) == 0);

    const int broken = rig.screen.addWindows({window("IGZWinText", "(0,0,200,40)", "Broken", "lefttop", "H\nH\nH", true)}, 0, 0);
    CHECK(rig.screen.textHeight(broken) == 3);

    std::string many;
    for (int i = 0; i < 5000; ++i) {
        many += "H\n";
    }
    rig.screen.addWindows({window("IGZWinText", "(0,0,200,40)", "Plain", "lefttop", many, true)}, 0, 0);
    for (const auto& t : rig.screen.textures()) {
        CHECK(t.height <= static_cast<std::uint32_t>(ts2::ui::kMaxTextImage) + 2 && t.width <= static_cast<std::uint32_t>(ts2::ui::kMaxTextImage));
    }
    const auto wide = rig.fonts.draw(rig.fonts.style("Plain"), std::string(5000, 'H'));
    CHECK(wide.pixels.width == static_cast<std::uint32_t>(ts2::ui::kMaxTextImage));
}

// A window removed twice frees its slot once, so the next two windows get slots of their own.
void removedWindowsFreeTheirSlotOnce() {
    Rig rig("Plain = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    const int gone = rig.screen.addWindows({window("IGZWinText", "(0,0,200,40)", "Plain", "lefttop", "A")}, 0, 0);
    rig.screen.remove(gone);
    rig.screen.remove(gone);
    const int first = rig.screen.addWindows({window("IGZWinText", "(0,0,200,40)", "Plain", "lefttop", "B")}, 0, 0);
    const int second = rig.screen.addWindows({window("IGZWinText", "(0,0,200,40)", "Plain", "lefttop", "C")}, 0, 0);
    CHECK(first != second);
    rig.screen.remove(first);
    CHECK(rig.screen.textHeight(second) == measures(20).height);
}

// The mouse goes to the button drawn on top, also after an earlier window is raised over a later one.
void theMouseGoesToTheWindowOnTop() {
    Rig rig("Button = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    const int under = rig.screen.addWindows({window("IGZWinBtn", "(0,0,100,34)", "Button", "center", "")}, 0, 0);
    const int over = rig.screen.addWindows({window("IGZWinBtn", "(0,0,100,34)", "Button", "center", "")}, 50, 0);
    CHECK(rig.screen.buttonAt(60, 10) == over && rig.screen.buttonAt(10, 10) == under);
    rig.screen.raise(under);
    CHECK(rig.screen.buttonAt(60, 10) == under && rig.screen.buttonAt(120, 10) == over);
}

// The game's mouse rules: a window on top keeps the mouse, also on its bare parts, unless it is
// disabled, ignores the mouse or is a container away from its children. A disabled button lets the
// mouse through too.
void windowsKeepTheMouseAsInTheGame() {
    Rig rig("Button = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    auto panel = [](std::vector<std::pair<std::string, std::string>> extra) {
        ts2::ui::Window w{{{"iid", "IGZWinGen"}, {"winflag_visible", "yes"}, {"area", "(0,0,100,100)"}}, {}};
        w.attributes.insert(w.attributes.end(), extra.begin(), extra.end());
        return w;
    };
    const int button = rig.screen.addWindows({window("IGZWinBtn", "(0,0,100,34)", "Button", "center", "")}, 0, 0);
    const int cover = rig.screen.addWindows({panel({})}, 0, 0);
    CHECK(!rig.screen.buttonAt(10, 10) && rig.screen.mouseWindow(10, 10) == cover);
    rig.screen.remove(cover);
    for (const auto& flag : {std::pair<std::string, std::string>{"winflag_enabled", "no"}, {"winflag_ignoremouse", "yes"}}) {
        const int through = rig.screen.addWindows({panel({flag})}, 0, 0);
        CHECK(rig.screen.buttonAt(10, 10) == button);
        rig.screen.takeMouse(through);
        CHECK((rig.screen.mouseWindow(10, 10) == through) == (flag.first == "winflag_ignoremouse"));
        rig.screen.remove(through);
    }
    // A container, and a generic window of the child-only class with winflag_mousetrans, take the
    // mouse only over a shown child, and the child gets it there.
    for (const auto& kind : {std::vector<std::pair<std::string, std::string>>{{"winflag_container", "yes"}},
                             {{"clsid", "0x49495E7F"}, {"winflag_mousetrans", "yes"}}}) {
        auto box = panel(kind);
        box.children.push_back(window("IGZWinBtn", "(0,50,100,84)", "Button", "center", ""));
        const int holder = rig.screen.addWindows({box}, 0, 0);
        const auto child = rig.screen.buttonAt(10, 60);
        CHECK(rig.screen.buttonAt(10, 10) == button && child && *child != button && rig.screen.mouseWindow(10, 90) != holder);
        rig.screen.remove(holder);
    }
    const int top = rig.screen.addWindows({window("IGZWinBtn", "(0,0,100,34)", "Button", "center", "")}, 0, 0);
    CHECK(rig.screen.buttonAt(10, 10) == top);
    rig.screen.setEnabled(top, false);
    CHECK(rig.screen.buttonAt(10, 10) == button);
}

// A buffered window with winflag_mousetrans and winflag_premulalpha, or a key colour
// (winflag_pbufftrans), lets the mouse through where its picture is see-through. Without either it
// takes the mouse all over.
void seeThroughWindowsLetTheMouseThrough() {
    for (const char* flag : {"winflag_premulalpha", "winflag_pbufftrans", "winflag_alphablend"}) {
        Rig rig("Button = \"NeoTS2 Test\", \"20\", \"bold\"\n");
        const int button = rig.screen.addWindows({window("IGZWinBtn", "(0,0,100,34)", "Button", "center", "")}, 0, 0);
        ts2::ui::Window w{{{"iid", "IGZWinBMP"}, {"winflag_visible", "yes"}, {"area", "(0,0,100,100)"}, {"winflag_pbuff", "yes"},
                           {"winflag_mousetrans", "yes"}, {flag, "yes"}},
                          {}};
        const int picture = rig.screen.addWindows({w}, 0, 0);
        ts2::tga::Pixels half;
        half.width = 100;
        half.height = 100;
        half.rgba.assign(std::size_t{100} * 100 * 4, 255);
        for (std::size_t y = 0; y < 100; ++y) {
            for (std::size_t x = 0; x < 50; ++x) {
                half.rgba[(y * 100 + x) * 4 + 3] = 0;
            }
        }
        rig.screen.setImage(picture, std::move(half));
        const bool through = std::string_view(flag) != "winflag_alphablend";
        CHECK(rig.screen.mouseWindow(60, 10) == picture);
        CHECK((rig.screen.buttonAt(10, 10) == button) == through);
        // The same once the pixels went to the GPU.
        bool taken = false;
        for (std::size_t t = 0; t < rig.screen.textures().size(); ++t) {
            taken = !rig.screen.takePixels(static_cast<int>(t)).rgba.empty() || taken;
        }
        CHECK(taken && std::all_of(rig.screen.textures().begin(), rig.screen.textures().end(), [](const auto& t) { return t.rgba.empty(); }));
        CHECK(rig.screen.mouseWindow(60, 10) == picture);
        CHECK((rig.screen.buttonAt(10, 10) == button) == through);
    }
}

// A detached window keeps its place on screen and is drawn just under the window given.
void detachedWindowsKeepTheirPlace() {
    Rig rig("Button = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    ts2::ui::Window box{{{"iid", "IGZWinGen"}, {"winflag_visible", "yes"}, {"area", "(0,0,200,200)"}}, {}};
    box.children.push_back(window("IGZWinBtn", "(10,10,60,40)", "Button", "center", ""));
    const int parent = rig.screen.addWindows({box}, 100, 100);
    const int cover = rig.screen.addWindows({window("IGZWinBtn", "(0,0,30,30)", "Button", "center", "")}, 110, 110);
    const auto child = rig.screen.buttonAt(150, 130);
    CHECK(child.has_value());
    rig.screen.detach(*child, cover);
    rig.screen.move(parent, 0, 0);
    CHECK(rig.screen.buttonAt(150, 130) == child && rig.screen.buttonAt(115, 115) == cover);
}

// A picture drawn in nine pieces with 16 pixel corners, as the neighborhood's lot tag is: the corners
// keep their size and only the edges and middle stretch.
void marginedImagesKeepTheirCorners() {
    Rig rig("Button = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    ts2::ui::Window window{{{"iid", "IGZWinGen"}, {"paint", "yes"}, {"winflag_visible", "yes"}, {"area", "(0,0,200,56)"}}, {}};
    const int tag = rig.screen.addWindows({window}, 0, 0);
    ts2::tga::Pixels box;
    box.width = box.height = 60;
    box.rgba.assign(60 * 60 * 4, 255);
    rig.screen.setImage(tag, box);
    rig.screen.setImageMargin(tag, 16);
    const auto quads = rig.screen.quads();
    CHECK(quads.size() == 9);
    if (quads.size() != 9) {
        return;
    }
    CHECK(quads.front().x0 == 0 && quads.front().x1 == 16 && quads.front().y1 == 16 && quads.front().u1 * 60 == 16);
    CHECK(quads.back().x0 == 184 && quads.back().y0 == 40 && quads.back().x1 == 200 && quads.back().u0 * 60 == 44);
    // A new picture is stretched whole again until a margin is set.
    rig.screen.setImage(tag, box);
    CHECK(rig.screen.quads().size() == 1);
}

// A tiled picture repeats from the window's top left, the last copies cut at the right and bottom,
// as the Buy panel's strip middle is drawn.
void tiledImagesRepeat() {
    Rig rig("Button = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    ts2::ui::Window window{{{"iid", "IGZWinGen"}, {"paint", "yes"}, {"winflag_visible", "yes"}, {"area", "(0,0,50,30)"}}, {}};
    const int strip = rig.screen.addWindows({window}, 0, 0);
    ts2::tga::Pixels tile;
    tile.width = 21;
    tile.height = 30;
    tile.rgba.assign(21 * 30 * 4, 255);
    rig.screen.setImage(strip, tile);
    rig.screen.setTiled(strip, true);
    const auto quads = rig.screen.quads();
    CHECK(quads.size() == 3);
    if (quads.size() != 3) {
        return;
    }
    CHECK(quads[0].x0 == 0 && quads[0].x1 == 21 && quads[0].u1 == 1);
    CHECK(quads[2].x0 == 42 && quads[2].x1 == 50 && std::abs(quads[2].u1 * 21 - 8) < 1e-4f && quads[2].v1 == 1);
}

void smallScreensTakeTheSmallLayouts() {
    using ts2::content::UiData;
    static_assert(UiData::isSmall(1023, 768) && UiData::isSmall(1024, 767) && !UiData::isSmall(1024, 768));
    const auto script = [](const std::string& id) {
        const std::string text = "<LEGACY clsid=GZWinGen iid=IGZWinGen id=" + id + " area=(0,0,9,9) >\n";
        return std::vector<std::uint8_t>(text.begin(), text.end());
    };
    const fs::path root = testres::gameFolder("neots2_small_layout_tests", {});
    testres::writeFile(root / "base" / "TSData" / "Res" / "UI" / "ui.package",
                       testres::package({{{ts2::types::kUiScript, UiData::kScripts, 1, 0}, script("1")},
                                         {{ts2::types::kUiScript, UiData::kScripts, 2, 0}, script("2")},
                                         {{ts2::types::kUiScript, UiData::kSmallScripts, 1, 0}, script("3")}}));
    UiData data(root);
    const auto idOf = [&](std::uint32_t instance) {
        const auto windows = data.script(UiData::kScripts, instance);
        return windows && !windows->empty() ? windows->front().text("id") : std::string();
    };
    CHECK(idOf(1) == "1");
    data.setScreenSize(800, 600);
    CHECK(idOf(1) == "3" && idOf(2) == "2");
    data.setScreenSize(1024, 768);
    CHECK(idOf(1) == "1");
}

// A script's generic window repeats its picture, stretches it with the blttype "normal", and a
// script's bitmap shows it once.
void scriptPicturesFollowTheirBlttype() {
    constexpr std::uint32_t kImages = 0x499DB772, kPicture = 0x5;
    // An uncompressed TGA of 10 x 4 pixels, 32 bits each.
    std::vector<std::uint8_t> picture{0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 10, 0, 4, 0, 32, 8};
    picture.resize(picture.size() + 10 * 4 * 4, 255);
    const fs::path root = testres::gameFolder("neots2_blttype_tests", {});
    testres::writeFile(root / "base" / "TSData" / "Res" / "UI" / "ui.package", testres::package({{{ts2::types::kImage, kImages, kPicture, 0}, picture}}));
    ts2::content::UiData data(root);
    Fonts fonts("[Font Styles]\n", {testFont()});
    Screen screen(data, fonts);
    const auto quadsOf = [&](const std::string& iid, const std::string& blttype) {
        const int added = screen.addWindows({{{{"iid", iid},
                                               {"paint", "yes"},
                                               {"winflag_visible", "yes"},
                                               {"area", "(0,0,25,4)"},
                                               {"image", "{499db772,00000005}"},
                                               {"blttype", blttype}},
                                              {}}},
                                            0, 0);
        const auto quads = screen.quads();
        screen.remove(added);
        return quads;
    };
    const auto tiled = quadsOf("IGZWinGen", "tiled"), normal = quadsOf("IGZWinGen", "normal"), bitmap = quadsOf("IGZWinBMP", "tiled");
    CHECK(tiled.size() == 3 && tiled.back().x0 == 20 && tiled.back().x1 == 25 && tiled.back().u1 == 0.5f);
    CHECK(normal.size() == 1 && normal[0].x1 == 25 && normal[0].u1 == 1);
    CHECK(bitmap.size() == 1 && bitmap[0].x1 == 10);

    const auto bitmapOf = [](const std::string& image) {
        return ts2::ui::Window{{{"iid", "IGZWinBMP"}, {"area", "(0,0,10,4)"}, {"image", image}}, {}};
    };
    const int shown = screen.addWindows({bitmapOf("{499db772,00000005}")}, 0, 0);
    const int missing = screen.addWindows({bitmapOf("{499db772,00000006}")}, 0, 0);
    const auto pixels = screen.uiImageOf(shown);
    CHECK(pixels && pixels->width == 10 && pixels->height == 4);
    CHECK(!screen.uiImageOf(missing) && !screen.uiImageOf(-1) && !screen.uiImageOf(100000));
    screen.setImage(shown, ts2::tga::Pixels{1, 1, {1, 2, 3, 255}});
    CHECK(!screen.uiImageOf(shown));
}

void windowsFollowTheScreensSize() {
    Rig rig("");
    auto& screen = rig.screen;
    const auto add = [&](int x, int y, int w, int h) {
        return screen.addWindows({{{{"iid", "IGZWinGen"}, {"area", std::format("(0,0,{},{})", w, h)}}, {}}}, x, y);
    };
    screen.setSize(1600, 900);
    const int middle = add(600, 300, 400, 300), corner = add(0, 700, 300, 200), right = add(1300, 0, 300, 100), whole = add(0, 0, 1600, 900);
    const int away = add(-500, 50, 400, 100), moved = add(700, 500, 100, 100), low = add(100, 790, 300, 100);
    const auto before = screen.places();
    screen.move(moved, 10, 20);
    const auto refit = [&](int w, int h, const std::vector<Screen::Place>& places) {
        const auto was = screen.size();
        screen.setSize(w, h);
        screen.refit(places, was);
    };
    const auto at = [&](int window) { return std::array{screen.x(window), screen.y(window)}; };
    refit(800, 600, before);
    CHECK((at(middle) == std::array{200, 150} && at(corner) == std::array{0, 400} && at(right) == std::array{500, 0}));
    CHECK(screen.width(whole) == 800 && screen.height(whole) == 600);
    CHECK((at(away) == std::array{-500, 50} && at(moved) == std::array{10, 20} && at(low) == std::array{100, 490}));
    refit(1600, 900, screen.places());
    CHECK((at(middle) == std::array{600, 300} && at(right) == std::array{1300, 0} && screen.width(whole) == 1600));
}

void largeTipsStayWhileTheMouseDoes() {
    Rig rig("HoverTipTitle = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    auto& screen = rig.screen;
    const int window = screen.addWindows({{{{"iid", "IGZWinBtn"},
                                            {"clsid", "GZWinBtn"},
                                            {"winflag_visible", "yes"},
                                            {"winflag_enabled", "yes"},
                                            {"area", "(0,0,50,30)"}},
                                           {}}},
                                         0, 0);
    const auto shownAt = [&](const std::string& tip, double seconds) {
        (void)screen.mouse(500, 500, false, 0);
        screen.setTip(window, tip);
        const std::size_t bare = screen.quads(0).size();
        (void)screen.mouse(10, 10, false, 0);
        return screen.quads(seconds).size() > bare;
    };
    CHECK(shownAt("H", 1) && !shownAt("H", 4));
    CHECK(shownAt("H||||L", 1) && shownAt("H||||L", 4));
}

void dialogsSoundAsTheyOpenAndClose() {
    using Sounds = std::vector<std::string>;
    Rig rig("");
    auto& screen = rig.screen;
    const auto add = [&](const std::string& fades) {
        const ts2::ui::Window dialog{{{"iid", "IGZWinGen"}, {"winflag_visible", "yes"}, {"winflag_fadeeffects", fades}, {"area", "(0,0,9,9)"}}, {}};
        return screen.addWindows({dialog}, 0, 0);
    };
    const int soft = add("yes"), hard = add("no"), quiet = add("no");
    screen.setModal(soft);
    CHECK((screen.takeSounds() == Sounds{"ui_softwindow_open"}));
    screen.setModal(hard);
    CHECK((screen.takeSounds() == Sounds{"ui_hardwindow_open"}));
    screen.remove(hard);
    screen.setModal(soft);
    CHECK((screen.takeSounds() == Sounds{"ui_hardwindow_close"}) && screen.modal() == soft);
    screen.setModalQuietly(quiet);
    screen.setModal(quiet);
    screen.setModal(-1);
    screen.remove(quiet);
    screen.setModal(quiet);
    CHECK(screen.takeSounds().empty());
    screen.hideDialog(soft);
    screen.hideDialog(soft);
    screen.hideDialog(-1);
    CHECK((screen.takeSounds() == Sounds{"ui_softwindow_close"}) && !screen.visible(soft));
    screen.setModal(soft);
    CHECK((screen.takeSounds() == Sounds{"ui_softwindow_open"}));
}

void screensHandOverTheirSoundsOnce() {
    Rig rig("");
    auto& screen = rig.screen;
    screen.queueSound("ui_softwindow_open");
    screen.queueSound("");
    CHECK((screen.takeSounds() == std::vector<std::string>{"ui_softwindow_open"}) && screen.takeSounds().empty());
}

void scriptButtonsFollowTheirPressRules() {
    Rig rig("Button = \"NeoTS2 Test\", \"20\", \"bold\"\n");
    auto& screen = rig.screen;
    const auto button = [&](int x, const std::string& onPress, const std::string& shift) {
        return screen.addWindows({{{{"iid", "IGZWinBtn"},
                                    {"clsid", "GZWinBtn"},
                                    {"winflag_visible", "yes"},
                                    {"winflag_enabled", "yes"},
                                    {"area", "(0,0,50,30)"},
                                    {"font", "Button"},
                                    {"caption", "H"},
                                    {"showcaption", "yes"},
                                    {"align", "lefttop"},
                                    {"btnupsnd", "{00000000,ffb4424c}"},
                                    {"triggerondown", onPress},
                                    {"shiftcaption", shift}},
                                   {}}},
                                 x, 0);
    };
    const int plain = button(0, "off", "yes"), quick = button(100, "on", "no");
    CHECK(screen.releaseSound(plain) == 0xFFB4424C && screen.clickSound(plain) == 0 && screen.releaseSound(-1) == 0);
    std::vector<int> released;
    screen.setReleaseHandler([&](int window) { released.push_back(window); });
    CHECK(!screen.mouse(10, 10, true) && screen.held(plain));
    CHECK(!screen.mouse(110, 10, true) && !screen.mouse(110, 10, false) && released.empty());
    CHECK(!screen.mouse(10, 10, true) && screen.mouse(10, 10, false) == std::optional<int>(plain));
    CHECK(released == std::vector<int>({plain}));
    CHECK(screen.mouse(110, 10, true) == std::optional<int>(quick));
    CHECK(!screen.mouse(111, 10, true) && !screen.mouse(111, 10, false) && released.size() == 2);
    CHECK(!screen.mouse(80, 10, true) && !screen.mouse(110, 10, true));
    CHECK(screen.mouse(110, 10, false) == std::optional<int>(quick));
    CHECK(screen.click(10, 10) == std::optional<int>(plain) && screen.click(110, 10) == std::optional<int>(quick));

    released.clear();
    std::vector<int> pressed;
    screen.setPressHandler([&](int window) { pressed.push_back(window); });
    CHECK(!screen.rightMouse(10, 10, true) && pressed == std::vector<int>({plain}));
    CHECK(screen.rightMouse(12, 10, false) == std::optional<int>(plain) && released == std::vector<int>({plain}));
    CHECK(!screen.rightMouse(10, 10, true) && !screen.rightMouse(80, 10, false) && !screen.rightMouse(10, 10, false));
    CHECK(screen.rightMouse(110, 10, true) == std::optional<int>(quick));
    CHECK(!screen.mouse(110, 10, false) && screen.held(quick) && !screen.rightMouse(110, 10, false));
    CHECK(!screen.mouse(110, 10, false) && !screen.held(quick));
    CHECK(!screen.mouse(10, 10, true) && !screen.rightMouse(10, 10, true) && screen.mouse(10, 10, false) == std::optional<int>(plain));
    pressed.clear();
    CHECK(!screen.mouse(80, 10, true) && !screen.mouse(10, 10, true) && pressed.empty());
    (void)screen.mouse(80, 10, false);

    screen.setText(plain, "H");
    screen.setText(quick, "H");
    const auto captionAt = [&](int from) {
        for (const auto& q : screen.quads()) {
            if (q.x0 >= static_cast<float>(from) && q.x0 < static_cast<float>(from + 50)) {
                return std::array<float, 2>{q.x0, q.y0};
            }
        }
        return std::array<float, 2>{-1, -1};
    };
    const auto rest = captionAt(0), quickRest = captionAt(100);
    CHECK(rest[0] >= 0 && quickRest[0] >= 0);
    (void)screen.mouse(10, 10, true);
    CHECK(captionAt(0)[0] == rest[0] + 1 && captionAt(0)[1] == rest[1] + 1);
    (void)screen.mouse(10, 10, false);
    (void)screen.mouse(110, 10, true);
    CHECK(captionAt(0) == rest && captionAt(100) == quickRest);
}

void scriptConstantsGiveColors() {
    using Color = std::array<float, 4>;
    const Color other{0.5f, 0.5f, 0.5f, 1};
    const std::vector<std::string> lines{"kTextColorNormal=7,42,127", "kText=255, 0,256", "kShort=51", "kEmpty="};
    const auto of = [&](std::string_view name) { return ts2::ui::Screen::constantColorOf(lines, name, other); };
    CHECK(of("kTextColorNormal") == (Color{7 / 255.0f, 42 / 255.0f, 127 / 255.0f, 1}));
    CHECK(of("kText") == (Color{1, 0, 0, 1}));
    CHECK(of("kShort") == (Color{51 / 255.0f, 0, 0, 1}));
    CHECK(of("kEmpty") == (Color{0, 0, 0, 1}));
    CHECK(of("kMissing") == other);
}

// An enlarged picture is twice as wide and tall, keeps a flat colour flat and a clear area clear,
// and takes on only the picture's own colours or halfway mixes of two of them.
void edgeEnlargingKeepsFlatAreas() {
    using ts2::tga::Pixels;
    CHECK(ts2::ui::edgeUpscale2x(Pixels{}).rgba.empty());
    CHECK(ts2::ui::edgeUpscale2x(Pixels{2, 2, {1, 2, 3}}).rgba.empty());  // too few bytes
    Pixels flat{3, 2, {}};
    for (int i = 0; i < 6; ++i) {
        flat.rgba.insert(flat.rgba.end(), {40, 80, 120, 255});
    }
    const Pixels big = ts2::ui::edgeUpscale2x(flat);
    CHECK(big.width == 6 && big.height == 4 && big.rgba.size() == 6u * 4 * 4);
    bool same = true;
    for (std::size_t i = 0; i + 3 < big.rgba.size(); i += 4) {
        same = same && big.rgba[i] == 40 && big.rgba[i + 1] == 80 && big.rgba[i + 2] == 120 && big.rgba[i + 3] == 255;
    }
    CHECK(same);
    // A dark staircase on a clear ground: the clear texels far from it stay clear, and every texel
    // is dark, clear or halfway.
    Pixels stairs{6, 6, std::vector<std::uint8_t>(6 * 6 * 4, 0)};
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x <= y; ++x) {
            stairs.rgba[static_cast<std::size_t>(y * 6 + x) * 4 + 3] = 255;
        }
    }
    const Pixels smooth = ts2::ui::edgeUpscale2x(stairs);
    CHECK(smooth.width == 12 && smooth.height == 12);
    CHECK(smooth.rgba[(0 * 12 + 11) * 4 + 3] == 0);
    bool known = true, mixed = false;
    for (std::size_t i = 3; i < smooth.rgba.size(); i += 4) {
        known = known && (smooth.rgba[i] == 0 || smooth.rgba[i] == 128 || smooth.rgba[i] == 255);
        mixed = mixed || smooth.rgba[i] == 128;
    }
    CHECK(known);
    CHECK(mixed);  // the staircase's corners are smoothed
}

// Lines break where the game's text engine breaks them, in every language.
void linesBreakAsTheGame() {
    using ts2::ui::lineBreaks;
    using Breaks = std::vector<std::size_t>;
    CHECK(lineBreaks("one two  three") == Breaks({4, 9}));  // spaces stay with the word before
    CHECK(lineBreaks("well-known") == Breaks({5}));
    CHECK(lineBreaks("end.") == Breaks{});
    CHECK(lineBreaks("\xE6\x97\xA5\xE6\x9C\xAC") == Breaks({3}));      // between ideographs
    CHECK(lineBreaks("\xE6\x97\xA5\xE3\x80\x82") == Breaks{});         // never before the full stop
    CHECK(lineBreaks("$\xE6\x97\xA5") == Breaks{});                    // never after a currency sign
    CHECK(lineBreaks("a\xE6\x97\xA5" "b") == Breaks({1, 4}));
    CHECK(lineBreaks("\xEA\xB0\x80\xEA\xB0\x80 \xEA\xB0\x80") == Breaks({7}));  // Hangul only at spaces
    CHECK(lineBreaks("\xE0\xB8\x81\xE2\x80\x8B\xE0\xB8\x82") == Breaks({6}));   // Thai at zero-width spaces
    CHECK(lineBreaks("\xE0\xB9\x86\xE0\xB8\x81") == Breaks({3}));               // after Thai's repeat mark
    CHECK(lineBreaks("a\nb") == Breaks({1}));
    CHECK(lineBreaks("\xFF\xFE ab") == Breaks({3}));  // broken bytes count one each
    CHECK(ts2::ui::withoutTrailingSpaces("ab \xE2\x80\x8B ") == "ab" && ts2::ui::withoutTrailingSpaces("   ").empty());
}

void caretsBlink() {
    Rig rig("Body = \"Test\", 12, \"\", 1\n");
    Screen& s = rig.screen;
    const int box = s.addWindows({window("IGZWinTextEdit", "(0,0,100,40)", "Body", "left", "ab")}, 0, 0);
    const auto drawn = [&] { return s.quads(0).size(); };
    const std::size_t without = drawn();
    s.setCaret(box, 1);
    s.blinkCaret(1000);
    s.blinkCaret(1499);
    CHECK(drawn() == without);
    s.blinkCaret(1500);
    CHECK(drawn() == without + 1);
    s.blinkCaret(2499);
    CHECK(drawn() == without);
    s.showCaret(box);
    CHECK(drawn() == without + 1);
    s.setCaret(box, std::nullopt);
    s.blinkCaret(2500);
    CHECK(drawn() == without);
    s.setCaret(box, 0);
    s.blinkCaret(9000);
    CHECK(drawn() == without + 1);
    s.blinkCaret(9500);
    CHECK(drawn() == without);
}

} // namespace

std::vector<Test> textLayoutTests() {
    return {
        {"lines break as the game", linesBreakAsTheGame},
        {"carets blink", caretsBlink},
        {"text lines sit on the game baseline", textLinesSitOnTheGameBaseline},
        {"text lines step and centre one by one", textLinesStepAndCentreOneByOne},
        {"text boxes keep their lines", textBoxesKeepTheirLines},
        {"text boxes cut wide words", textBoxesCutWideWords},
        {"text boxes step by the font's height", textBoxesStepByTheFontsHeight},
        {"added styles need their font", addedStylesNeedTheirFont},
        {"text centres and sinks as the game", textCentresAndSinksAsTheGame},
        {"button captions take the line spacing", buttonCaptionsTakeTheLineSpacing},
        {"buttons fit their caption", buttonsFitTheirCaption},
        {"font styles share their font", fontStylesShareTheirFont},
        {"text guards hold", textGuardsHold},
        {"removed windows free their slot once", removedWindowsFreeTheirSlotOnce},
        {"the mouse goes to the window on top", theMouseGoesToTheWindowOnTop},
        {"detached windows keep their place", detachedWindowsKeepTheirPlace},
        {"margined images keep their corners", marginedImagesKeepTheirCorners},
        {"tiled images repeat", tiledImagesRepeat},
        {"small screens take the small layouts", smallScreensTakeTheSmallLayouts},
        {"script pictures follow their blttype", scriptPicturesFollowTheirBlttype},
        {"windows keep the mouse as in the game", windowsKeepTheMouseAsInTheGame},
        {"see-through windows let the mouse through", seeThroughWindowsLetTheMouseThrough},
        {"edge enlarging keeps flat areas", edgeEnlargingKeepsFlatAreas},
        {"windows follow the screen's size", windowsFollowTheScreensSize},
        {"large tips stay while the mouse does", largeTipsStayWhileTheMouseDoes},
        {"screens hand over their sounds once", screensHandOverTheirSoundsOnce},
        {"dialogs sound as they open and close", dialogsSoundAsTheyOpenAndClose},
        {"script buttons follow their press rules", scriptButtonsFollowTheirPressRules},
        {"script constants give colors", scriptConstantsGiveColors},
    };
}
