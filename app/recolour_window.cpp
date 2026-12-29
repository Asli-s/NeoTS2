#include "recolour_window.hpp"

#include "content/recolour_package.hpp"
#include "content/ui_meters.hpp"
#include "face_slider_component.hpp"
#include "key_commands.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <utility>

namespace app {

namespace pf = ts2::platform;
using ts2::tga::Pixels;

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x8C159280, kImages = 0x499DB772;
constexpr std::uint32_t kOk = 0xA000, kCancel = 0xA001, kView = 0xACB91188, kHairTab = 0x4CEDF125;
// Change Appearance's frame, since Bon Voyage and before it.
constexpr std::uint32_t kFrameArt = 0xACDC0100, kOlderFrameArt = 0xCF090905;
constexpr std::uint32_t kGripArt = 0xA9200846;
constexpr std::uint32_t kPanelArt = 0xCF090915, kCodeArt = 0xCCB00235;
constexpr std::uint32_t kSwatchFrame = 0xCA200865, kSwatchMask = 0xCA200870;
constexpr std::uint32_t kPartFrame = 0xCF090960, kPartBack = 0xCF090965;
// The three dots came with Bon Voyage. The base game has the Design tool's fan of swatches.
constexpr std::uint32_t kDots = 0xACDC0103, kFan = 0xA9200420;
constexpr std::uint32_t kFolder = 0xAC76E220, kUndoArt = 0xA9200510, kRedoArt = 0xA9200475;
constexpr std::uint32_t kResetArt = 0xE9F50065;
constexpr std::uint32_t kPlusArt = 0xA9200117, kMinusArt = 0xA9200119;
constexpr std::uint32_t kClickSound = 0xFF33902E, kTabSound = 0xFF4A5202;

struct Box {
    int x = 0, y = 0, w = 0, h = 0;
};

constexpr Box kFrame{0, 0, 658, 523}, kFill{25, 40, 608, 433}, kTitle{37, 14, 584, 27}, kViewPane{34, 49, 233, 412};
constexpr Box kUpperPane{34, 49, 233, 264}, kStripPlace{32, 335, 233, 51};
constexpr int kHoleTop = 48, kHoleEnd = 463, kHoleEdge = 16, kDividerY = 313, kListY = 325, kDividerColumn = 276;
constexpr int kStripRow = 65, kStripColumns = 4;
constexpr std::uint32_t kPrevious = 0x1004, kFollowing = 0x1005, kStripArea = 0x1006;
constexpr std::uint32_t kPreviousArt = 0xAC76D990, kFollowingArt = 0xAC76D995;
constexpr Box kOkButton{266, 470, 40, 40}, kCancelButton{346, 470, 40, 40};
constexpr Box kPanel{377, 55, 241, 403};
constexpr Box kGrip{142, -22, 373, 46};
constexpr Box kPage{377, 60, 241, 335};
constexpr Box kBar{396, 267, 204, 20}, kCode{442, 359, 112, 30}, kCodeText{442, 361, 112, 28};
constexpr int kGlossY = 298, kMirrorY = 329;
constexpr int kMarker = 17, kHandle = 28;
constexpr int kHolderEdge = 5, kHolderGrip = 13;
constexpr int kPartsMiddle = 335, kPartsY = 58, kOlderPartsY = 107, kPartsEnd = 448, kTallestPart = 75, kPartGap = 13, kPictureEdge = 10;
constexpr int kPartArtSide = 71;
constexpr Box kLock{388, 403, 24, 26};
constexpr int kPartLockWide = 15, kPartLockTall = 17, kSquareLockWide = 13, kSquareLockTall = 15;
constexpr int kSquareStep = 37, kSwatchSide = 30;
constexpr int kSquareEdge = 2;
constexpr int kPageMiddle = 498, kSquaresY = 61, kDiscEnd = 257, kDiscSide = 162;
constexpr Box kFewer{400, 68, 30, 16}, kMore{566, 64, 30, 23};
constexpr int kSmallSwatchStep = 27, kSmallSwatchSide = 28, kSwatchesY = 96;
constexpr std::size_t kShades = 7;
constexpr int kTopEdge = 46;
constexpr const char *kCreateTitle = "Create a Recolor", *kEditTitle = "Edit Recolor";

constexpr float kTurnPerUnit = 0.01f, kNearest = 0.36f, kFurthest = 1.25f, kZoomPerNotch = 0.06f;
constexpr std::size_t kCodeLength = 7;

constexpr std::array<std::array<std::uint32_t, kShades>, 11> kPresets{{
    {0xF4C6C0, 0xE8877C, 0xD24A41, 0xA62A2C, 0x701B1E, 0x40100F, 0xFFFFFF},
    {0xFCD9B4, 0xF5B06A, 0xE8853A, 0xBD5F1F, 0x85400F, 0x4E260C, 0xE8E6E1},
    {0xEAD5BF, 0xD0A988, 0xB2683A, 0x8A5230, 0x5E3822, 0x36200F, 0xD0CEC9},
    {0xFDF2C2, 0xF5DC68, 0xDDB52E, 0xA98422, 0x735A18, 0x41330F, 0xB7B5B0},
    {0xE4ECB4, 0xBDCF62, 0x93A834, 0x6C7E27, 0x485619, 0x282F10, 0x9D9B97},
    {0xC9E6BE, 0x8FC777, 0x57994C, 0x38703A, 0x26502C, 0x142C18, 0x83817E},
    {0xBCE7E0, 0x74C8BC, 0x379C94, 0x23706E, 0x184D4E, 0x0E2D30, 0x6A6866},
    {0xC2E2F0, 0x7EBBDC, 0x4190BF, 0x286892, 0x1B4766, 0x10293C, 0x525150},
    {0xC5D0F2, 0x8A9EE0, 0x5470C4, 0x384E9A, 0x26356C, 0x161E40, 0x3B3B3A},
    {0xE4CBEE, 0xC28FD2, 0x9857AE, 0x6E3A84, 0x4A285C, 0x2A1636, 0x252525},
    {0xFBD8E3, 0xF3A3BE, 0xDE668F, 0xB03E68, 0x7A2A49, 0x471829, 0x0C0C0C},
}};

wheel::Rgb rgbOf(std::uint32_t colour) {
    return {static_cast<std::uint8_t>(colour >> 16), static_cast<std::uint8_t>(colour >> 8), static_cast<std::uint8_t>(colour)};
}

std::array<float, 4> tintOf(const wheel::Rgb& c) {
    return {static_cast<float>(c[0]) / 255, static_cast<float>(c[1]) / 255, static_cast<float>(c[2]) / 255, 1};
}

bool whole(const Pixels& p) {
    return p.width > 0 && p.height > 0 && p.rgba.size() == static_cast<std::size_t>(p.width) * p.height * 4;
}

ts2::ui::Window windowOf(const char* kind, const Box& at) {
    return {{{"iid", kind}, {"winflag_visible", "yes"}, {"area", std::format("({},{},{},{})", at.x, at.y, at.x + at.w, at.y + at.h)}}, {}};
}

int addPicture(ts2::ui::Screen& screen, int parent, const Box& at) {
    auto made = windowOf("IGZWinGen", at);
    made.attributes.emplace_back("paint", "yes");
    made.attributes.emplace_back("winflag_ignoremouse", "yes");
    return screen.addWindows({made}, at.x, at.y, parent);
}

int addPage(ts2::ui::Screen& screen, int parent) {
    return screen.addWindows({windowOf("IGZWinGen", kPage)}, kPage.x, kPage.y, parent);
}

int addButton(ts2::ui::Screen& screen, int parent, const Box& at, std::uint32_t image, const char* tip, std::uint32_t sound) {
    auto made = windowOf("IGZWinBtn", at);
    made.attributes.insert(made.attributes.end(), {{"showcaption", "no"}, {"tips", "yes"}, {"tiptext", tip},
                                                   {"btnclicksnd", std::format("{{00000000,{:08x}}}", sound)}});
    if (image != 0) {
        made.attributes.emplace_back("image", std::format("{{{:08x},{:08x}}}", kImages, image));
    }
    return screen.addWindows({made}, at.x, at.y, parent);
}

constexpr Box inPage(const Box& at) {
    return {at.x - kPage.x, at.y - kPage.y, at.w, at.h};
}

int handleX(float value) {
    return inPage(kBar).x + static_cast<int>(std::lround(wheel::handleCentre(value, static_cast<float>(kBar.w), kHandle) - kHandle / 2.0f));
}

constexpr Box discIn(int side) {
    return inPage({kPageMiddle - side / 2, kDiscEnd - side, side, side});
}

Pixels plainBox(int w, int h, const std::array<std::uint8_t, 4>& line, const std::array<std::uint8_t, 4>& fill) {
    Pixels out;
    out.width = static_cast<std::uint32_t>(w);
    out.height = static_cast<std::uint32_t>(h);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const auto& colour = x == 0 || y == 0 || x == w - 1 || y == h - 1 ? line : fill;
            out.rgba.insert(out.rgba.end(), colour.begin(), colour.end());
        }
    }
    return out;
}

Pixels plainPanel() {
    return plainBox(kPanel.w, kPanel.h, {48, 57, 155, 255}, {121, 182, 201, 255});
}

Pixels cornersOf(const Pixels& art, int side, int states) {
    Pixels out;
    const int own = static_cast<int>(art.width) / states;
    if (!whole(art) || own < side || static_cast<int>(art.height) < side) {
        return out;
    }
    out.width = static_cast<std::uint32_t>(side * states);
    out.height = static_cast<std::uint32_t>(side);
    const int skippedX = own - side, skippedY = static_cast<int>(art.height) - side;
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side * states; ++x) {
            const int in = x % side, fromX = x / side * own + in + (in < side / 2 ? 0 : skippedX), fromY = y + (y < side / 2 ? 0 : skippedY);
            const auto from = art.rgba.begin() + (static_cast<std::ptrdiff_t>(fromY) * static_cast<std::ptrdiff_t>(art.width) + fromX) * 4;
            out.rgba.insert(out.rgba.end(), from, from + 4);
        }
    }
    return out;
}

std::optional<Pixels> gripArt(ts2::ui::Screen& screen) {
    auto art = screen.data().image(kImages, kGripArt);
    if (!art || !whole(*art) || art->width != static_cast<std::uint32_t>(kGrip.w) || art->height < static_cast<std::uint32_t>(kGrip.h)) {
        return std::nullopt;
    }
    return art;
}

Pixels holderArt(const Pixels& art, const std::array<std::uint8_t, 3>& line, int wide, int tall) {
    constexpr int kSolid = 128, kMiddle = 40, kPlainRow = 7, kGrooveRow = 9, kGrooveWide = 7, kGrooveEnd = 23, kGrooveIn = 7, kGrooveRight = 4;
    constexpr float kRound = 7;
    Pixels out{static_cast<std::uint32_t>(wide), static_cast<std::uint32_t>(tall), {}};
    const int width = static_cast<int>(art.width), last = static_cast<int>(art.height) - 1;
    const auto at = [&](int row, int column) { return art.rgba.begin() + (std::ptrdiff_t{std::clamp(row, 0, last)} * width + column) * 4; };
    int top = 0;
    while (top < last && at(top, kMiddle)[3] < kSolid) {
        ++top;
    }
    for (int y = 0; y < tall; ++y) {
        const int in = std::min(y, tall - 1 - y) - kGrooveIn;
        for (int x = 0; x < wide; ++x) {
            const float halfWide = static_cast<float>(wide) / 2, halfTall = static_cast<float>(tall) / 2;
            const float overX = std::abs(static_cast<float>(x) + 0.5f - halfWide) - halfWide + kRound;
            const float overY = std::abs(static_cast<float>(y) + 0.5f - halfTall) - halfTall + kRound;
            const float inside = kRound - std::hypot(std::max(overX, 0.0f), std::max(overY, 0.0f)) - std::min(std::max(overX, overY), 0.0f);
            const int groove = wide - 1 - x - kGrooveRight;
            const bool grooved = groove >= 0 && groove < kGrooveWide && in >= 0;
            const auto from = grooved ? at(top + kGrooveRow + groove, kGrooveEnd + in) : at(top + std::min(static_cast<int>(inside * 2), kPlainRow), kMiddle);
            const float inner = std::clamp(inside - 0.5f, 0.0f, 1.0f);
            for (std::size_t c = 0; c < 3; ++c) {
                out.rgba.push_back(static_cast<std::uint8_t>(std::lerp(static_cast<float>(line[c]), static_cast<float>(from[static_cast<std::ptrdiff_t>(c)]), inner)));
            }
            out.rgba.push_back(static_cast<std::uint8_t>(255 * std::clamp(inside + 0.5f, 0.0f, 1.0f)));
        }
    }
    return out;
}

Pixels lightened(Pixels frame) {
    constexpr int kPlainX = 4, kAlmostWhite = 210, kMost = 255;
    constexpr std::array<int, 3> kLightBlue{205, 228, 255}, kWhite{255, 255, 255};
    const std::size_t at = (std::size_t{frame.height / 2} * frame.width + kPlainX) * 4;
    if (at + 3 >= frame.rgba.size()) {
        return frame;
    }
    const std::array<int, 3> plain{std::max<int>(frame.rgba[at], 1), std::max<int>(frame.rgba[at + 1], 1), std::max<int>(frame.rgba[at + 2], 1)};
    const auto& to = plain[0] >= kAlmostWhite ? kWhite : kLightBlue;
    for (std::size_t y = 1; y + 1 < frame.height; ++y) {
        for (std::size_t x = 1; x + 1 < frame.width; ++x) {
            for (std::size_t c = 0; c < 3; ++c) {
                std::uint8_t& value = frame.rgba[(y * frame.width + x) * 4 + c];
                value = static_cast<std::uint8_t>(std::min(value * to[c] / plain[c], kMost));
            }
        }
    }
    return frame;
}

Pixels mirrored(Pixels art) {
    for (std::size_t y = 0; y < art.height; ++y) {
        for (std::size_t x = 0; x < art.width / 2; ++x) {
            const auto from = art.rgba.begin() + static_cast<std::ptrdiff_t>((y * art.width + x) * 4);
            std::copy_n(from, 4, art.rgba.begin() + static_cast<std::ptrdiff_t>((y * art.width + art.width - 1 - x) * 4));
        }
    }
    return art;
}

Pixels divided(Pixels frame) {
    const Pixels own = frame;
    const auto at = [&](int x, int y) { return (static_cast<std::size_t>(y) * own.width + static_cast<std::size_t>(x)) * 4; };
    const auto copyRow = [&](int from, int to) {
        const std::size_t shade = at(kDividerColumn, from), wanted = at(kDividerColumn, to);
        for (int x = kUpperPane.x; x < kUpperPane.x + kUpperPane.w; ++x) {
            const std::size_t source = at(x, from), target = at(x, to);
            const bool solid = own.rgba[source + 3] == 255;
            for (std::size_t c = 0; c < 4; ++c) {
                const int moved = solid && c < 3 ? own.rgba[wanted + c] - own.rgba[shade + c] : 0;
                frame.rgba[target + c] = static_cast<std::uint8_t>(std::clamp(own.rgba[source + c] + moved, 0, 255));
            }
        }
    };
    const int upper = kHoleEnd - kHoleEdge - 2, below = kDividerY - kHoleEdge;
    for (int y = 0; y < kHoleEdge + 2; ++y) {
        copyRow(upper + y, below + y);
    }
    for (int y = below + kHoleEdge + 2; y < kListY; ++y) {
        copyRow(kHoleTop - 2, y);
    }
    for (int y = 0; y < kHoleEdge; ++y) {
        copyRow(kHoleTop + y, kListY - 1 + y);
    }
    return frame;
}

std::array<std::uint8_t, 3> panelLine(ts2::ui::Screen& screen) {
    const auto art = screen.data().image(kImages, kPanelArt);
    const Pixels panel = art && whole(*art) && art->height > 0 && art->width > 0 ? *art : plainPanel();
    const std::size_t at = std::size_t{panel.height / 2} * panel.width * 4;
    return {panel.rgba[at], panel.rgba[at + 1], panel.rgba[at + 2]};
}

Pixels swatchShape(ts2::ui::Screen& screen, int side) {
    const Pixels shape = plainBox(side, side, {255, 255, 255, 255}, {255, 255, 255, 255});
    const auto mask = screen.data().image(kImages, kSwatchMask);
    return mask ? ts2::content::masked(shape, cornersOf(*mask, side, 1)) : shape;
}

std::optional<std::size_t> touched(const ts2::ui::Screen& screen, int window, std::span<const int> others) {
    constexpr int kLeast = 6;
    const auto [left, top] = screen.position(window);
    std::optional<std::size_t> found;
    int most = 0;
    for (std::size_t i = 0; i < others.size(); ++i) {
        if (others[i] == window || !screen.visible(others[i])) {
            continue;
        }
        const auto [x, y] = screen.position(others[i]);
        const int wide = std::min(left + screen.width(window), x + screen.width(others[i])) - std::max(left, x);
        const int tall = std::min(top + screen.height(window), y + screen.height(others[i])) - std::max(top, y);
        if (wide >= kLeast && tall >= kLeast && wide * tall > most) {
            most = wide * tall;
            found = i;
        }
    }
    return found;
}

int partStep(std::size_t parts, int from) {
    return std::min(kTallestPart, (kPartsEnd - from) / static_cast<int>(std::clamp<std::size_t>(parts, 1, RecolourWindow::kMostParts)));
}

std::uint32_t scaled(int pixels, float size) {
    return static_cast<std::uint32_t>(std::ceil(static_cast<float>(pixels) * std::max(1.0f, size)));
}

} // namespace

int RecolourWindow::pictureSide(std::size_t parts) {
    return partStep(parts, kPartsY) - kPartGap - kPictureEdge;
}

bool RecolourWindow::open(ts2::ui::Screen& screen, int width, int height, Source source) {
    close(screen);
    modalBefore_ = screen.modal();
    const std::size_t parts = std::min({source.pictures.size(), source.colours.size(), kMostParts});
    root_ = parts > 0 ? screen.load(kScripts, kScript, 0, 0) : -1;
    view_ = root_ >= 0 ? screen.find(root_, kView) : -1;
    if (view_ < 0) {
        close(screen);
        return false;
    }
    size_ = {width, height};
    source_ = std::move(source);
    source_.recolours.names.resize(source_.recolours.strips.size());
    source_.recolours.files.resize(source_.recolours.strips.size());
    source_.recolours.worn.resize(source_.recolours.strips.size());
    now_.look.worn = source_.recolours.worn;
    source_.colours.resize(parts);
    for (auto& colours : source_.colours) {
        colours.resize(std::clamp<std::size_t>(colours.size(), 1, kMostColours));
        now_.look.counts.push_back(colours.size());
    }
    most_ = now_.look.counts;
    layOut();
    now_.look.colours.resize(own_.size());
    for (const Rgb& colour : own_) {
        now_.places.push_back(wheel::toHsv(colour));
    }
    source_.materials.resize(parts);
    source_.shine.resize(parts);
    now_.look.shine.resize(parts);
    kept_ = now_.look;
    toPaint_.assign(parts, false);
    toPolish_.assign(parts, false);
    locked_.assign(parts, false);
    coloursLocked_.assign(parts, {});
    rebase();
    opened_ = now_;
    history_.push(now_, markOf(0));

    // The base game's frame has a corner cut out where its tabs start lower.
    const int hairTab = screen.find(root_, kHairTab);
    partsY_ = hairTab >= 0 ? std::clamp(screen.y(hairTab) - 3, kPartsY, kPartsEnd / 2) : kPartsY;
    clearScript(screen);
    fitFrame(screen);
    buildRecolours(screen);
    buildGrip(screen);
    buildPanel(screen);
    buildParts(screen);
    buildSquares(screen);
    buildWheelPage(screen);
    buildSwatchPage(screen);
    screen.placeUnder(wheelPage_, squareFrames_.front());
    screen.placeUnder(swatchPage_, squareFrames_.front());
    buildButtons(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(-1);
    showSwatches(screen, false);
    showLocks(screen);
    pick(screen, 0);
    showHistory(screen);
    showView(screen);
    return true;
}

void RecolourWindow::close(ts2::ui::Screen& screen) {
    if (root_ >= 0) {
        code_.unfocus(screen);
        screen.remove(root_);
        screen.setModal(modalBefore_);
    }
    *this = {};
}

void RecolourWindow::clearScript(ts2::ui::Screen& screen) {
    for (const int child : std::vector<int>(screen.children(root_))) {
        const std::uint32_t id = screen.id(child);
        if (id != 0 && id != kView && id != kOk && id != kCancel) {
            screen.remove(child);
        } else if (id == 0 && !screen.text(child).empty()) {
            screen.setText(child, kCreateTitle);
        }
    }
}

// Mods widen Change Appearance and give it a frame to match. This window keeps the game's size.
void RecolourWindow::fitFrame(ts2::ui::Screen& screen) {
    if (screen.width(root_) == kFrame.w && screen.height(root_) == kFrame.h) {
        return;
    }
    const auto put = [&](int window, const Box& at) {
        screen.move(window, at.x, at.y);
        screen.resize(window, at.w, at.h);
    };
    screen.resize(root_, kFrame.w, kFrame.h);
    for (const int child : std::vector<int>(screen.children(root_))) {
        const std::uint32_t id = screen.id(child);
        if (id == kView) {
            put(child, kViewPane);
        } else if (id == kOk) {
            put(child, kOkButton);
        } else if (id == kCancel) {
            put(child, kCancelButton);
        } else if (!screen.text(child).empty()) {
            put(child, kTitle);
        } else if (screen.x(child) != 0 || screen.y(child) != 0) {
            put(child, kFill);
        } else {
            put(child, kFrame);
            partsY_ = kPartsY;
            if (!screen.setImage(child, kImages, kFrameArt) && screen.setImage(child, kImages, kOlderFrameArt)) {
                partsY_ = kOlderPartsY;
            }
        }
    }
}

void RecolourWindow::buildRecolours(ts2::ui::Screen& screen) {
    const std::size_t count = std::min(source_.recolours.strips.size(), strips_.size());
    if (count == 0) {
        return;
    }
    auto art = screen.data().image(kImages, partsY_ == kPartsY ? kFrameArt : kOlderFrameArt);
    if (art && whole(*art) && art->width == static_cast<std::uint32_t>(kFrame.w) && art->height == static_cast<std::uint32_t>(kFrame.h)) {
        for (const int child : screen.children(root_)) {
            if (screen.width(child) == kFrame.w && screen.height(child) == kFrame.h) {
                screen.setImage(child, divided(std::move(*art)));
                break;
            }
        }
    }
    screen.move(view_, kUpperPane.x, kUpperPane.y);
    screen.resize(view_, kUpperPane.w, kUpperPane.h);

    const int rows = count == 1 ? 2 : 1, height = kStripPlace.h + (rows - 1) * kStripRow;
    for (std::size_t k = 0; k < count; ++k) {
        const Box at{kStripPlace.x, kStripPlace.y + static_cast<int>(k) * kStripRow, kStripPlace.w, height};
        const int strip = screen.addWindows({windowOf("IGZWinGen", at)}, at.x, at.y, root_);
        const auto add = [&](std::uint32_t id, const Box& place, std::uint32_t image) {
            auto made = windowOf(image != 0 ? "IGZWinBtn" : "IGZWinFlatRect", place);
            made.attributes.emplace_back("id", std::format("0x{:08x}", id));
            if (image != 0) {
                made.attributes.insert(made.attributes.end(), {{"showcaption", "no"}, {"image", std::format("{{{:08x},{:08x}}}", kImages, image)},
                                                               {"btnclicksnd", std::format("{{00000000,{:08x}}}", kTabSound)}});
            }
            return screen.addWindows({made}, place.x, place.y, strip);
        };
        const int area = add(kStripArea, {15, 0, kStripColumns * 50, height}, 0);
        screen.setVisible(area, false);
        add(kPrevious, {0, (height - 32) / 2, 20, 32}, kPreviousArt);
        add(kFollowing, {211, (height - 32) / 2, 20, 32}, kFollowingArt);
        strips_[k].attach(screen, strip, kStripColumns * rows, kStripColumns, kStripRow);
    }
    if (count > 1) {
        const auto [red, green, blue] = panelLine(screen);
        const int line = addPicture(screen, root_, {kStripPlace.x + 18, kStripPlace.y + kStripPlace.h + 6, kStripColumns * 50 - 6, 1});
        screen.setImage(line, Pixels{1, 1, {red, green, blue, 255}});
    }
    listRecolours(screen, std::move(source_.recolours));
}

void RecolourWindow::listRecolours(ts2::ui::Screen&, Recolours recolours) {
    source_.recolours = std::move(recolours);
    auto& list = source_.recolours;
    list.names.resize(list.strips.size());
    list.files.resize(list.strips.size());
    for (std::size_t k = 0; k < strips_.size() && k < list.strips.size(); ++k) {
        if (strips_[k].count() == list.strips[k].pictures.size() && strips_[k].count() > 0) {
            strips_[k].setPictures(list.strips[k]);
        } else {
            if (k < now_.look.worn.size()) {
                list.strips[k].chosen = static_cast<std::size_t>(std::ranges::find(list.names[k], now_.look.worn[k]) - list.names[k].begin());
            }
            strips_[k].set(&list.strips[k]);
        }
    }
    markRecolours();
}

void RecolourWindow::markRecolours() {
    const auto& names = source_.recolours.names;
    for (std::size_t k = 0; k < strips_.size() && k < names.size() && k < now_.look.worn.size(); ++k) {
        const auto worn = std::ranges::find(names[k], now_.look.worn[k]);
        const auto at = static_cast<std::size_t>(worn - names[k].begin());
        const auto& files = source_.recolours.files[k];
        strips_[k].mark(edited() ? names[k].size() : at);
        strips_[k].markEdited(!editing_.empty() && at < files.size() && files[at] == editing_ ? at : names[k].size());
    }
}

void RecolourWindow::edit(ts2::ui::Screen& screen, const std::filesystem::path& file) {
    editing_ = file;
    for (const int child : screen.children(root_)) {
        if (screen.text(child) == kCreateTitle || screen.text(child) == kEditTitle) {
            screen.setText(child, file.empty() ? kCreateTitle : kEditTitle);
        }
    }
    screen.setTip(saveButton_, file.empty() || ts2::content::isUnsavedPlace(file) ? "Save to Recolors" : "Save This Recolor");
    markRecolours();
}

bool RecolourWindow::pressRecolour(ts2::ui::Screen& screen, int window) {
    const auto& names = source_.recolours.names;
    const auto& files = source_.recolours.files;
    for (std::size_t k = 0; k < strips_.size() && k < names.size(); ++k) {
        bool handled = false;
        const auto picked = strips_[k].clicked(window, handled);
        if (picked && *picked < names[k].size() && k < now_.look.worn.size()) {
            auto worn = now_.look.worn;
            worn[k] = names[k][*picked];
            const bool edits = strips_[k].takeEdit() && *picked < files[k].size();
            for (std::size_t other = 0; edits && other < files.size() && other < worn.size(); ++other) {
                const auto made = std::ranges::find(files[other], files[k][*picked]);
                if (other != k && made != files[other].end()) {
                    worn[other] = names[other][static_cast<std::size_t>(made - files[other].begin())];
                }
            }
            if ((edited() && !edits) || worn != now_.look.worn) {
                next_ = Next{std::move(worn), std::nullopt, markOf(0)};
            }
            edit(screen, edits ? files[k][*picked] : std::filesystem::path());
        }
        if (handled) {
            return true;
        }
    }
    return false;
}

std::optional<std::vector<std::string>> RecolourWindow::asksToWear() const { return next_ ? std::optional(next_->worn) : std::nullopt; }

void RecolourWindow::restart(ts2::ui::Screen& screen, Source source, bool worn) {
    Next next = next_ && worn ? std::move(*next_) : Next{now_.look.worn, now_, markOf(picked_), false};
    auto history = std::move(history_);
    auto saved = std::move(saved_);
    auto opened = std::move(opened_);
    const auto locked = std::move(locked_);
    const auto coloursLocked = std::move(coloursLocked_);
    const auto [width, height] = size_;
    const int x = screen.x(root_), y = screen.y(root_);
    const bool swatches = screen.visible(swatchPage_);
    const auto editing = std::exchange(editing_, {});
    const float turn = turn_, away = away_;
    if (!open(screen, width, height, std::move(source))) {
        return;
    }
    screen.move(root_, x, y);
    for (std::size_t k = 0; !editing.empty() && k < now_.look.worn.size(); ++k) {
        const auto& names = source_.recolours.names[k];
        const auto at = static_cast<std::size_t>(std::ranges::find(names, now_.look.worn[k]) - names.begin());
        if (at < source_.recolours.files[k].size() && source_.recolours.files[k][at] == editing) {
            edit(screen, editing);
        }
    }
    turn_ = turn;
    away_ = away;
    moved_ = true;
    opened_ = std::move(opened);
    saved_ = std::move(saved);
    history_ = std::move(history);
    if (locked.size() == locked_.size()) {
        locked_ = locked;
        coloursLocked_ = coloursLocked;
        showLocks(screen);
    }
    if (next.state && next.state->look.counts.size() == now_.look.counts.size()) {
        apply(std::move(*next.state));
    }
    const std::size_t part = std::min<std::size_t>(next.mark / kMostColours, now_.look.counts.size() - 1);
    pick(screen, first_[part] + std::min<std::size_t>(next.mark % kMostColours, now_.look.counts[part] - 1));
    if (next.step) {
        history_.push(now_, next.mark);
    }
    showSwatches(screen, swatches);
    showHistory(screen);
}

void RecolourWindow::buildGrip(ts2::ui::Screen& screen) {
    const auto art = gripArt(screen);
    if (!art) {
        return;
    }
    Pixels top{art->width, static_cast<std::uint32_t>(kGrip.h), {}};
    top.rgba.assign(art->rgba.begin(), art->rgba.begin() + std::ptrdiff_t{kGrip.w} * kGrip.h * 4);
    const int frame = screen.children(root_).front();
    grip_ = addPicture(screen, root_, kGrip);
    screen.setImage(grip_, std::move(top));
    screen.placeUnder(grip_, frame);
}

void RecolourWindow::buildPanel(ts2::ui::Screen& screen) {
    constexpr int kPanelMargin = 14;
    const int panel = addPicture(screen, root_, kPanel);
    if (screen.setImage(panel, kImages, kPanelArt)) {
        screen.setImageMargin(panel, kPanelMargin);
    } else {
        screen.setImage(panel, plainPanel());
    }
}

void RecolourWindow::buildParts(ts2::ui::Screen& screen) {
    const std::size_t parts = first_.size() - 1;
    const int step = partStep(parts, partsY_), side = step - kPartGap;
    const auto frame = screen.data().image(kImages, kPartFrame), back = screen.data().image(kImages, kPartBack);
    const auto grip = parts > 1 ? gripArt(screen) : std::nullopt;
    const int wide = side + kHolderEdge + kHolderGrip, tall = side + 2 * kHolderEdge;
    if (grip) {
        usualFrame_ = holderArt(*grip, panelLine(screen), wide, tall);
        litFrame_ = lightened(usualFrame_);
        framesLit_.assign(parts, false);
    }
    const int left = grip ? kPartsMiddle - wide / 2 + kHolderEdge : kPartsMiddle - side / 2 - 1;
    for (std::size_t i = 0; i < parts; ++i) {
        const Box at{left, partsY_ + static_cast<int>(i) * step + kHolderEdge, side, side};
        if (grip) {
            partGrips_.push_back(addPicture(screen, root_, {at.x - kHolderEdge, at.y - kHolderEdge, wide, tall}));
            screen.setImage(partGrips_.back(), usualFrame_);
            screen.setTip(partGrips_.back(), "Drag to Another Part to Copy Colors");
        }
        const int behind = addPicture(screen, root_, at);
        if (back && side < kPartArtSide) {
            screen.setImage(behind, cornersOf(*back, side, 1));
        } else {
            screen.setImage(behind, kImages, kPartBack);
        }
        constexpr int kEdge = kPictureEdge / 2;
        const int picture = addPicture(screen, root_, {at.x + kEdge, at.y + kEdge, side - kPictureEdge, side - kPictureEdge});
        if (whole(source_.pictures[i])) {
            screen.setImage(picture, std::move(source_.pictures[i]));
        }
        partButtons_.push_back(addButton(screen, root_, at, kPartFrame, "", kTabSound));
        if (frame && side < kPartArtSide) {
            screen.setImage(partButtons_.back(), cornersOf(*frame, side, 4));
        }
        const Box lock{at.x - 3, at.y - 4, kPartLockWide, kPartLockTall};
        partLocks_.push_back(addButton(screen, root_, lock, 0, "", kClickSound));
        auto& pieces = partPieces_.emplace_back();
        for (const int window : {grip ? partGrips_.back() : -1, behind, picture, partButtons_.back(), partLocks_.back()}) {
            if (window >= 0) {
                pieces.push_back({window, screen.x(window), screen.y(window)});
            }
        }
    }
    source_.pictures.clear();
}

void RecolourWindow::buildSquares(ts2::ui::Screen& screen) {
    const auto frame = screen.data().image(kImages, kSwatchFrame);
    const Pixels shape = swatchShape(screen, kSwatchSide);
    constexpr int kFramed = kSwatchSide + 2 * kSquareEdge;
    if (const auto grip = gripArt(screen)) {
        const Pixels holder = holderArt(*grip, panelLine(screen), kFramed, kFramed);
        usualSquare_ = mirrored(holder);
        litSquare_ = mirrored(lightened(holder));
    }
    for (std::size_t i = 0; i < kMostColours; ++i) {
        squareFrames_.push_back(addPicture(screen, root_, {0, 0, kFramed, kFramed}));
        if (whole(usualSquare_)) {
            screen.setImage(squareFrames_.back(), usualSquare_);
        }
    }
    squaresLit_.assign(kMostColours, false);
    for (std::size_t i = 0; i < kMostColours; ++i) {
        const Box at{0, 0, kSwatchSide, kSwatchSide};
        squareFills_.push_back(addPicture(screen, root_, at));
        screen.setImage(squareFills_.back(), shape);
        squares_.push_back({addButton(screen, root_, at, kSwatchFrame, own_.size() > 1 ? "Drag to Another Color or Part to Copy" : "", kClickSound), {}});
        if (frame) {
            screen.setImage(squares_.back().button, cornersOf(*frame, kSwatchSide, 4));
        }
        squareLocks_.push_back(addButton(screen, root_, {0, 0, kSquareLockWide, kSquareLockTall}, 0, "", kClickSound));
    }
    fewer_ = addButton(screen, root_, kFewer, kMinusArt, "Fewer Colors", kClickSound);
    more_ = addButton(screen, root_, kMore, kPlusArt, "More Colors", kClickSound);
}

void RecolourWindow::buildWheelPage(ts2::ui::Screen& screen) {
    wheelPage_ = addPage(screen, root_);
    disc_ = addPicture(screen, wheelPage_, discIn(kDiscSide));
    rim_ = addPicture(screen, wheelPage_, discIn(kDiscSide));
    marker_ = addPicture(screen, wheelPage_, {0, 0, kMarker, kMarker});
    ramp_ = addPicture(screen, wheelPage_, inPage(kBar));
    barRim_ = addPicture(screen, wheelPage_, inPage(kBar));
    handleFill_ = addPicture(screen, wheelPage_, {0, 0, kHandle, kHandle});
    handleRings_ = addPicture(screen, wheelPage_, {0, 0, kHandle, kHandle});
    screen.setTip(ramp_, "Brightness");
    addShineBar(screen, gloss_, kGlossY, "Shine");
    addShineBar(screen, mirror_, kMirrorY, "Reflection");
    drawWheel(screen);

    constexpr int kCodeMargin = 8;
    const int frame = addPicture(screen, wheelPage_, inPage(kCode));
    if (screen.setImage(frame, kImages, kCodeArt)) {
        screen.setImageMargin(frame, kCodeMargin);
    } else {
        screen.setImage(frame, plainBox(kCode.w, kCode.h, {96, 104, 140, 255}, {174, 189, 255, 255}));
    }
    auto box = windowOf("IGZWinTextEdit", inPage(kCodeText));
    box.attributes.insert(box.attributes.end(), {{"font", "TextNotificationHeader"}, {"align", "center"}, {"gutters", "(5,5,5,5)"},
                                                 {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(255,255,255)"},
                                                 {"highlightcolor", "(5,6,113)"}, {"caretcolor", "(5,6,113)"}});
    codeBox_ = screen.addWindows({box}, kCodeText.x - kPage.x, kCodeText.y - kPage.y, wheelPage_);
    code_.attach(screen, codeBox_, kCodeLength, true);
}

void RecolourWindow::addShineBar(ts2::ui::Screen& screen, ShineBar& bar, int y, const char* tip) {
    const Box at = inPage({kBar.x, y, kBar.w, kBar.h}), handle{0, at.y + (kBar.h - kHandle) / 2, kHandle, kHandle};
    for (int* const piece : {&bar.fill, &bar.light, &bar.rim}) {
        *piece = addPicture(screen, wheelPage_, at);
    }
    for (int* const piece : {&bar.handleFill, &bar.handleLight, &bar.handleRings}) {
        *piece = addPicture(screen, wheelPage_, handle);
    }
    screen.setTip(bar.light, tip);
}

void RecolourWindow::drawWheel(ts2::ui::Screen& screen) {
    drawnSize_ = screen.uiSize();
    const std::uint32_t disc = scaled(kDiscSide, drawnSize_), marker = scaled(kMarker, drawnSize_), handle = scaled(kHandle, drawnSize_);
    const std::uint32_t barWidth = scaled(kBar.w, drawnSize_), barHeight = scaled(kBar.h, drawnSize_);
    screen.setImage(disc_, wheel::wheelDisc(disc));
    screen.setImage(rim_, wheel::wheelRim(disc));
    screen.setImage(marker_, wheel::wheelMarker(marker));
    screen.setImage(ramp_, wheel::barRamp(barWidth, barHeight));
    screen.setImage(barRim_, wheel::barRim(barWidth, barHeight));
    screen.setImage(gloss_.light, wheel::barGloss(barWidth, barHeight));
    screen.setImage(mirror_.light, wheel::barMirror(barWidth, barHeight));
    screen.setImage(handleFill_, wheel::handleFill(handle));
    screen.setImage(handleRings_, wheel::handleRings(handle));
    for (ShineBar* const bar : {&gloss_, &mirror_}) {
        screen.setImage(bar->fill, wheel::barFill(barWidth, barHeight));
        screen.setImage(bar->rim, wheel::barRim(barWidth, barHeight));
        screen.setImage(bar->handleFill, wheel::handleFill(handle));
        screen.setImage(bar->handleRings, wheel::handleRings(handle));
        bar->drawn.reset();
    }
}

void RecolourWindow::buildSwatchPage(ts2::ui::Screen& screen) {
    swatchPage_ = addPage(screen, root_);
    const auto frame = screen.data().image(kImages, kSwatchFrame);
    constexpr int side = kSmallSwatchSide, step = kSmallSwatchStep, top = kSwatchesY;
    constexpr int left = kPageMiddle - (static_cast<int>(kShades - 1) * step + side) / 2;
    const Pixels shape = swatchShape(screen, side);
    for (std::size_t row = 0; row < kPresets.size(); ++row) {
        for (std::size_t shade = 0; shade < kShades; ++shade) {
            const Box at = inPage({left + static_cast<int>(shade) * step, top + static_cast<int>(row) * step, side, side});
            const Rgb colour = rgbOf(kPresets[row][shade]);
            const int fill = addPicture(screen, swatchPage_, at);
            screen.setImage(fill, shape);
            screen.setImageColor(fill, tintOf(colour));
            swatches_.push_back({addButton(screen, swatchPage_, at, kSwatchFrame, "", kClickSound), colour});
            if (frame) {
                screen.setImage(swatches_.back().button, cornersOf(*frame, side, 4));
            }
        }
    }
}

void RecolourWindow::buildButtons(ts2::ui::Screen& screen) {
    const auto dots = screen.data().image(kImages, kDots);
    if (dots && whole(*dots)) {
        swatchButton_ = addButton(screen, root_, {422, 403, 30, 30}, kDots, "", kClickSound);
    } else {
        const auto fan = screen.data().image(kImages, kFan);
        const int w = fan ? static_cast<int>(fan->width / 4) : 30, h = fan ? static_cast<int>(fan->height) : 30;
        swatchButton_ = addButton(screen, root_, {437 - w / 2, 418 - h / 2, w, h}, kFan, "", kClickSound);
    }
    lockButton_ = addButton(screen, root_, kLock, 0, "", kClickSound);
    undoButton_ = addButton(screen, root_, {462, 402, 30, 30}, kUndoArt, "Undo", kClickSound);
    redoButton_ = addButton(screen, root_, {502, 403, 30, 30}, kRedoArt, "Redo", kClickSound);
    resetButton_ = addButton(screen, root_, {542, 404, 30, 27}, kResetArt, "Reset", kClickSound);
    saveButton_ = addButton(screen, root_, {582, 405, 24, 25}, kFolder, "Save to Recolors", kClickSound);
    front_ = addPicture(screen, root_, {0, 0, 0, 0});
}

std::size_t RecolourWindow::partOf(std::size_t colour) const {
    return static_cast<std::size_t>(std::ranges::upper_bound(first_, colour) - first_.begin()) - 1;
}

void RecolourWindow::pick(ts2::ui::Screen& screen, std::size_t colour) {
    picked_ = colour;
    showMarked(screen);
    showColour(screen);
}

void RecolourWindow::showMarked(ts2::ui::Screen& screen) {
    const std::size_t part = partOf(picked_);
    for (std::size_t i = 0; i < partButtons_.size(); ++i) {
        screen.setChecked(partButtons_[i], i == part || (isLocked(part) && isLocked(i)));
    }
    for (std::size_t i = 0; i < squareLocks_.size(); ++i) {
        const bool locked = lockedColours(part)[i];
        screen.setImage(squareLocks_[i], wheel::padlock(kSquareLockWide, kSquareLockTall, !locked));
        screen.setChecked(squareLocks_[i], locked);
        screen.setTip(squareLocks_[i], locked ? "Unlock This Color" : "Lock This Color");
    }
}

void RecolourWindow::lightFrames(ts2::ui::Screen& screen) {
    for (std::size_t i = 0; i < partGrips_.size(); ++i) {
        const bool lit = (drag_ == Drag::Copy && i == copyFrom_) || (drag_ != Drag::None && i == copyTo_);
        if (lit != framesLit_[i]) {
            framesLit_[i] = lit;
            screen.setImage(partGrips_[i], lit ? litFrame_ : usualFrame_);
        }
    }
}

void RecolourWindow::carryPart(ts2::ui::Screen& screen, std::size_t part, int byX, int byY) {
    for (const PartPiece& piece : partPieces_[part]) {
        screen.placeUnder(piece.window, front_);
        screen.move(piece.window, piece.x + byX, piece.y + byY);
    }
}

void RecolourWindow::copyColours(ts2::ui::Screen& screen, std::size_t from, std::size_t to) {
    for (std::size_t i = 0; i < std::min(now_.look.counts[from], now_.look.counts[to]); ++i) {
        change(first_[to] + i, now_.places[first_[from] + i]);
    }
    rebase();
    pick(screen, first_[to]);
    keepStep(screen);
}

void RecolourWindow::carrySquare(ts2::ui::Screen& screen, int byX, int byY) {
    showSquares(screen);
    const int button = squares_[*colourFrom_].button;
    const std::array<int, 4> dragged{squareFrames_[*colourFrom_], squareFills_[*colourFrom_], button, squareLocks_[*colourFrom_]};
    for (const int window : dragged) {
        screen.placeUnder(window, front_);
        screen.move(window, screen.x(window) + byX, screen.y(window) + byY);
    }
    std::vector<int> buttons;
    for (const Swatch& square : squares_) {
        buttons.push_back(square.button);
    }
    const std::size_t part = partOf(picked_);
    colourTo_ = touched(screen, button, buttons);
    copyTo_ = colourTo_ ? std::nullopt : touched(screen, button, partFrames());
    if (copyTo_ == part) {
        copyTo_.reset();
    }
    lightSquares(screen);
    lightFrames(screen);
}

void RecolourWindow::lightSquares(ts2::ui::Screen& screen) {
    for (std::size_t i = 0; i < squareFrames_.size(); ++i) {
        const bool lit = drag_ == Drag::CopyColour && (i == colourFrom_ || i == colourTo_);
        if (lit != squaresLit_[i] && whole(litSquare_)) {
            squaresLit_[i] = lit;
            screen.setImage(squareFrames_[i], lit ? litSquare_ : usualSquare_);
        }
    }
}

void RecolourWindow::copyColour(ts2::ui::Screen& screen, std::size_t from, std::size_t to) {
    change(to, now_.places[from]);
    rebase();
    pick(screen, to);
    keepStep(screen);
}

void RecolourWindow::showLocks(ts2::ui::Screen& screen) {
    const bool all = allLocked();
    screen.setImage(lockButton_, wheel::padlock(kLock.w, kLock.h, !all));
    screen.setChecked(lockButton_, all);
    screen.setTip(lockButton_, all ? "Color Parts Separately" : "Color Everything Together");
    for (std::size_t i = 0; i < partLocks_.size(); ++i) {
        screen.setVisible(partLocks_[i], partLocks_.size() > 1);
        screen.setImage(partLocks_[i], wheel::padlock(kPartLockWide, kPartLockTall, !locked_[i]));
        screen.setChecked(partLocks_[i], locked_[i]);
        screen.setTip(partLocks_[i], locked_[i] ? "Unlock This Part" : "Lock This Part");
    }
}

void RecolourWindow::showSquares(ts2::ui::Screen& screen) {
    const std::size_t part = partOf(picked_), count = first_[part + 1] - first_[part];
    Numbers picked{};
    picked[picked_ - first_[part]] = true;
    const Numbers together = withLocked(part, picked);
    const int left = kPageMiddle - (static_cast<int>(count - 1) * kSquareStep + kSwatchSide) / 2;
    for (std::size_t i = 0; i < squares_.size(); ++i) {
        const bool shown = i < count;
        const int x = left + static_cast<int>(i) * kSquareStep;
        for (const int window : {squareFrames_[i], squareFills_[i], squares_[i].button}) {
            screen.setVisible(window, shown);
            screen.move(window, x, kSquaresY);
        }
        screen.move(squareFrames_[i], x - kSquareEdge, kSquaresY - kSquareEdge);
        screen.setVisible(squareLocks_[i], shown && count > 1);
        screen.move(squareLocks_[i], x - kSquareEdge - 3, kSquaresY - kSquareEdge - 3);
        if (shown) {
            screen.setImageColor(squareFills_[i], tintOf(colourOf(first_[part] + i)));
            screen.setChecked(squares_[i].button, together[i]);
        }
    }
    screen.setEnabled(fewer_, count > 1);
    screen.setEnabled(more_, count < most_[part]);
}

void RecolourWindow::layOut() {
    own_.clear();
    first_.clear();
    for (const auto& colours : source_.colours) {
        first_.push_back(own_.size());
        own_.insert(own_.end(), colours.begin(), colours.end());
    }
    first_.push_back(own_.size());
}

std::uint32_t RecolourWindow::markOf(std::size_t colour) const {
    const std::size_t part = partOf(colour);
    return static_cast<std::uint32_t>(part * kMostColours + colour - first_[part]);
}

void RecolourWindow::split(ts2::ui::Screen& screen, bool more) {
    const std::size_t part = partOf(picked_), at = picked_ - first_[part], had = now_.look.counts[part];
    if (!source_.split || (more ? had >= most_[part] : had <= 1)) {
        return;
    }
    auto colours = source_.split(part, more ? had + 1 : had - 1);
    const std::size_t count = colours.size();
    if (more ? count <= had : count >= had || count == 0) {
        most_[part] = more ? had : most_[part];
        source_.split(part, had);
        showSquares(screen);
        return;
    }
    const std::size_t kept = std::min(count, had), from = first_[part];
    const auto change = [&](auto& list) {
        const auto start = list.begin() + static_cast<std::ptrdiff_t>(from);
        list.erase(start + static_cast<std::ptrdiff_t>(kept), start + static_cast<std::ptrdiff_t>(had));
        list.insert(list.begin() + static_cast<std::ptrdiff_t>(from + kept), count - kept, {});
    };
    change(now_.look.colours);
    change(now_.places);
    source_.colours[part] = std::move(colours);
    now_.look.counts[part] = count;
    layOut();
    for (std::size_t i = from; i < from + count; ++i) {
        now_.places[i] = wheel::toHsv(colourOf(i), now_.places[i]);
    }
    rebase();
    toPaint_[part] = true;
    pick(screen, from + (more ? count - 1 : std::min(at, count - 1)));
    keepStep(screen);
}

void RecolourWindow::showSwatches(ts2::ui::Screen& screen, bool shown) {
    screen.setVisible(swatchPage_, shown);
    screen.setVisible(wheelPage_, !shown);
    screen.setChecked(swatchButton_, shown);
    code_.unfocus(screen);
    screen.setTip(swatchButton_, shown ? "Color Wheel" : "Swatches");
}

void RecolourWindow::showColour(ts2::ui::Screen& screen) {
    const wheel::Hsv& place = now_.places[picked_];
    const Rgb colour = colourOf(picked_);
    screen.setImageColor(disc_, {place.value, place.value, place.value, 1});
    screen.setImageColor(ramp_, tintOf(wheel::toRgb({place.hue, place.saturation, 1})));
    screen.setImageColor(handleFill_, tintOf(colour));

    const Box disc = discIn(kDiscSide), bar = inPage(kBar);
    const wheel::Place at = wheel::placeOf(place);
    const auto along = [&](int start, float offset) {
        return start + static_cast<int>(std::lround((1 + offset) * (static_cast<float>(disc.w) / 2) - kMarker / 2.0f));
    };
    screen.move(marker_, along(disc.x, at.x), along(disc.y, at.y));
    for (const int piece : {handleFill_, handleRings_}) {
        screen.move(piece, handleX(place.value), bar.y + (kBar.h - kHandle) / 2);
    }
    showShine(screen);
    code_.setText(screen, wheel::toHex(colour));
    for (const Swatch& swatch : swatches_) {
        screen.setChecked(swatch.button, swatch.colour == colour);
    }
    showSquares(screen);
}

float RecolourWindow::shineOn(const ShineBar& bar, std::size_t part) const {
    const auto& own = source_.shine[part];
    return (now_.look.shine[part].*bar.change).value_or(own ? (*own).*bar.value : 0);
}

void RecolourWindow::showShine(ts2::ui::Screen& screen) {
    const std::size_t part = partOf(picked_);
    const bool shown = source_.shine[part].has_value();
    for (ShineBar* const bar : {&gloss_, &mirror_}) {
        for (const int piece : {bar->fill, bar->light, bar->rim, bar->handleFill, bar->handleLight, bar->handleRings}) {
            screen.setVisible(piece, shown);
        }
        if (!shown) {
            continue;
        }
        const float value = shineOn(*bar, part);
        for (const int fill : {bar->fill, bar->handleFill}) {
            screen.setImageColor(fill, tintOf(colourOf(picked_)));
        }
        if (bar->drawn != value) {
            const bool gloss = bar == &gloss_;
            screen.setImage(bar->handleLight, wheel::handleShine(scaled(kHandle, drawnSize_), gloss ? value : 0, gloss ? 0 : value));
            bar->drawn = value;
        }
        for (const int piece : {bar->handleFill, bar->handleLight, bar->handleRings}) {
            screen.move(piece, handleX(1 - value), screen.y(piece));
        }
    }
}

void RecolourWindow::setShine(ts2::ui::Screen& screen, const ShineBar& bar, float value) {
    const std::size_t part = partOf(picked_);
    if (handleX(1 - value) == handleX(1 - shineOn(bar, part))) {
        return;
    }
    for (std::size_t from = 0; from < toPolish_.size(); ++from) {
        if (from != part && !(isLocked(part) && isLocked(from) && source_.shine[from])) {
            continue;
        }
        for (std::size_t i = 0; i < now_.look.shine.size(); ++i) {
            if (source_.materials[i] == source_.materials[from]) {
                now_.look.shine[i].*bar.change = value;
            }
        }
        toPolish_[from] = true;
    }
    showShine(screen);
}

bool RecolourWindow::edited() const {
    return std::ranges::any_of(now_.look.colours, [](const auto& colour) { return colour.has_value(); }) ||
           std::ranges::any_of(now_.look.shine, &ts2::content::ShineChange::any);
}

void RecolourWindow::showHistory(ts2::ui::Screen& screen) {
    screen.setEnabled(undoButton_, history_.canUndo());
    screen.setEnabled(redoButton_, history_.canRedo());
    screen.setEnabled(resetButton_, now_.look != opened_.look);
    screen.setEnabled(saveButton_, (edited() || source_.unsaved) && changed());
    markRecolours();
}

void RecolourWindow::change(std::size_t colour, const wheel::Hsv& place) {
    now_.places[colour] = place;
    if (const Rgb changed = wheel::toRgb(place); changed != colourOf(colour)) {
        now_.look.colours[colour] = changed;
        toPaint_[partOf(colour)] = true;
    }
}

void RecolourWindow::rebase() {
    now_.bases.clear();
    for (std::size_t i = 0; i < own_.size(); ++i) {
        now_.bases.push_back({now_.places[i].hue, now_.places[i].saturation, wheel::lightOf(colourOf(i))});
    }
}

RecolourWindow::Numbers RecolourWindow::lockedColours(std::size_t part) const {
    Numbers locked = coloursLocked_[part];
    if (first_[part + 1] - first_[part] == 2) {
        locked[0] = locked[1] = locked[0] || locked[1];
    }
    return locked;
}

RecolourWindow::Numbers RecolourWindow::withLocked(std::size_t part, Numbers changed) const {
    const Numbers locked = lockedColours(part);
    bool any = false;
    for (std::size_t i = 0; i < kMostColours; ++i) {
        any = any || (changed[i] && locked[i]);
    }
    for (std::size_t i = 0; any && i < kMostColours; ++i) {
        changed[i] = changed[i] || locked[i];
    }
    return changed;
}

void RecolourWindow::setPlace(ts2::ui::Screen& screen, const wheel::Hsv& place, bool brightnessOnly) {
    change(picked_, place);
    const std::size_t pickedPart = partOf(picked_), number = picked_ - first_[pickedPart];
    Numbers changed{};
    changed[number] = true;
    changed = withLocked(pickedPart, changed);
    if (!isLocked(pickedPart) && !lockedColours(pickedPart)[number]) {
        rebase();
        showColour(screen);
        return;
    }
    Base& picked = now_.bases[picked_];
    picked.hue = place.hue;
    picked.saturation = place.saturation;
    const float light = wheel::lightOf(colourOf(picked_));
    for (std::size_t i = 0; i < own_.size(); ++i) {
        const std::size_t part = partOf(i);
        if (i == picked_ || (part != pickedPart && !(isLocked(part) && isLocked(pickedPart))) || !withLocked(part, changed)[i - first_[part]]) {
            continue;
        }
        Base& base = now_.bases[i];
        if (!brightnessOnly) {
            base.hue = place.hue;
            base.saturation = place.saturation;
        }
        change(i, base == picked ? place : wheel::ofLight(base.hue, base.saturation, wheel::lightAlong(base.light, picked.light, light)));
    }
    showColour(screen);
}

void RecolourWindow::setColour(ts2::ui::Screen& screen, const Rgb& colour) {
    setPlace(screen, wheel::toHsv(colour, now_.places[picked_]));
    keepStep(screen);
}

void RecolourWindow::keepStep(ts2::ui::Screen& screen) {
    if (now_.look != kept_) {
        kept_ = now_.look;
        history_.push(now_, markOf(picked_));
    }
    showHistory(screen);
}

void RecolourWindow::step(ts2::ui::Screen& screen, bool back) {
    if (drag_ != Drag::None || colourFrom_) {
        return;
    }
    auto to = back ? history_.undo() : history_.redo();
    if (!to) {
        return;
    }
    if (to->state.look.worn != now_.look.worn) {
        auto worn = to->state.look.worn;
        next_ = Next{std::move(worn), std::move(to->state), to->changed, false};
        return;
    }
    apply(std::move(to->state));
    const std::size_t part = to->changed / kMostColours;
    pick(screen, first_[part] + std::min<std::size_t>(to->changed % kMostColours, now_.look.counts[part] - 1));
    showHistory(screen);
}

void RecolourWindow::reset(ts2::ui::Screen& screen) {
    if (now_.look == opened_.look) {
        return;
    }
    if (now_.look.worn != opened_.look.worn) {
        next_ = Next{opened_.look.worn, opened_, markOf(0)};
        return;
    }
    const std::size_t part = partOf(picked_);
    apply(opened_);
    pick(screen, first_[part]);
    history_.push(now_, markOf(picked_));
    showHistory(screen);
}

void RecolourWindow::apply(State state) {
    const Look& look = state.look;
    for (std::size_t part = 0, from = 0; part < look.counts.size(); from += look.counts[part++]) {
        const auto had = std::span(now_.look.colours).subspan(first_[part], now_.look.counts[part]);
        const auto has = std::span(look.colours).subspan(from, look.counts[part]);
        toPaint_[part] = toPaint_[part] || !std::ranges::equal(had, has);
        if (look.counts[part] != now_.look.counts[part] && source_.split) {
            source_.colours[part] = source_.split(part, look.counts[part]);
        }
    }
    for (std::size_t i = 0; i < toPolish_.size(); ++i) {
        toPolish_[i] = toPolish_[i] || look.shine[i] != now_.look.shine[i];
    }
    now_ = std::move(state);
    kept_ = now_.look;
    layOut();
}

bool RecolourWindow::paintNext() {
    for (std::size_t i = 0; i < toPolish_.size(); ++i) {
        if (toPolish_[i] && source_.polish) {
            source_.polish(i, now_.look.shine[i]);
            moved_ = true;
        }
        toPolish_[i] = false;
    }
    const std::size_t parts = toPaint_.size();
    std::size_t waited = 0;
    while (waited < parts && !toPaint_[(nextPaint_ + waited) % parts]) {
        ++waited;
    }
    if (waited == parts) {
        return false;
    }
    const std::size_t part = (nextPaint_ + waited) % parts;
    nextPaint_ = part + 1;
    toPaint_[part] = false;
    if (source_.paint) {
        source_.paint(part, std::span(now_.look.colours).subspan(first_[part], first_[part + 1] - first_[part]));
    }
    moved_ = true;
    return true;
}

void RecolourWindow::paintAll() {
    while (paintNext()) {
    }
}

void RecolourWindow::save() {
    paintAll();
    if (source_.save) {
        source_.save();
    }
}

void RecolourWindow::saved(ts2::ui::Screen& screen) {
    saved_.push_back(now_.look);
    showHistory(screen);
}

std::optional<std::size_t> RecolourWindow::savedAs() const {
    const auto found = std::ranges::find(saved_, now_.look);
    return found != saved_.end() ? std::optional(static_cast<std::size_t>(found - saved_.begin())) : std::nullopt;
}

std::optional<RecolourWindow::Answer> RecolourWindow::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0 || drag_ != Drag::None) {
        return std::nullopt;
    }
    leaveCode(screen);
    const std::uint32_t id = screen.id(window);
    if (id == kOk) {
        paintAll();
        return Answer::Accept;
    }
    if (id == kCancel) {
        return Answer::Cancel;
    }
    if (pressRecolour(screen, window)) {
        return std::nullopt;
    }
    if (window == swatchButton_) {
        showSwatches(screen, !screen.visible(swatchPage_));
    } else if (window == fewer_ || window == more_) {
        split(screen, window == more_);
    } else if (window == lockButton_) {
        locked_.assign(locked_.size(), !allLocked());
        showLocks(screen);
        pick(screen, picked_);
    } else if (const auto lock = std::ranges::find(partLocks_, window); lock != partLocks_.end()) {
        locked_[static_cast<std::size_t>(lock - partLocks_.begin())].flip();
        showLocks(screen);
        pick(screen, picked_);
    } else if (const auto own = std::ranges::find(squareLocks_, window); own != squareLocks_.end()) {
        const std::size_t part = partOf(picked_), number = static_cast<std::size_t>(own - squareLocks_.begin());
        const bool locked = !lockedColours(part)[number];
        Numbers& locks = coloursLocked_[part];
        locks[number] = locked;
        if (first_[part + 1] - first_[part] == 2) {
            locks[0] = locks[1] = locked;
        }
        pick(screen, picked_);
    } else if (window == saveButton_) {
        save();
    } else if (window == undoButton_ || window == redoButton_) {
        step(screen, window == undoButton_);
    } else if (window == resetButton_) {
        reset(screen);
    } else if (const auto picked = std::ranges::find(partButtons_, window); picked != partButtons_.end()) {
        pick(screen, first_[static_cast<std::size_t>(picked - partButtons_.begin())]);
    } else if (const auto square = std::ranges::find(squares_, window, &Swatch::button); square != squares_.end()) {
        pick(screen, first_[partOf(picked_)] + static_cast<std::size_t>(square - squares_.begin()));
    } else if (const auto swatch = std::ranges::find(swatches_, window, &Swatch::button); swatch != swatches_.end()) {
        setColour(screen, swatch->colour);
    }
    return std::nullopt;
}

bool RecolourWindow::event(ts2::ui::Screen& screen, const pf::Event& e, int x, int y) {
    using Type = pf::Event::Type;
    if (root_ < 0) {
        return false;
    }
    switch (e.type) {
    case Type::KeyDown: return keyDown(screen, e);
    case Type::Text: typeCode(screen, e.text); return true;
    case Type::MouseWheel:
        if (overWindow(screen, view_, x, y)) {
            zoom(-e.wheel * kZoomPerNotch);
        }
        return true;
    case Type::MouseDown:
        if (drag_ != Drag::None || code_.holdsMouse()) {
            return true;
        }
        return e.button == pf::MouseButton::Left && press(screen, e, x, y);
    case Type::MouseMotion:
    case Type::MouseUp: {
        const bool down = e.type == Type::MouseMotion ? e.held(pf::MouseButton::Left) : e.button != pf::MouseButton::Left;
        constexpr int kStartsDrag = 5;
        if (down && drag_ == Drag::None && (copyFrom_ || colourFrom_) && std::max(std::abs(x - dragFrom_[0]), std::abs(y - dragFrom_[1])) > kStartsDrag) {
            drag_ = copyFrom_ ? Drag::Copy : Drag::CopyColour;
            screen.hideTip();
        }
        const bool byButton = drag_ == Drag::CopyColour || (drag_ == Drag::Copy && !byGrip_);
        const bool selecting = code_.holdsMouse(), took = selecting || (drag_ != Drag::None && !byButton);
        if (selecting && down) {
            code_.mouseMove(screen, codeX(screen, x), y);
        } else if (selecting) {
            code_.mouseUp(screen, x, y);
        } else if (down) {
            drag(screen, x, y);
        } else {
            endDrag(screen);
        }
        return took;
    }
    default: return false;
    }
}

bool RecolourWindow::keyDown(ts2::ui::Screen& screen, const pf::Event& e) {
    if (e.key == pf::Key::Escape || e.key == pf::Key::Return) {
        if (e.repeat) {
            return true;
        }
        if (e.key == pf::Key::Escape) {
            answer_ = Answer::Cancel;
        } else if (code_.focused()) {
            applyCode(screen);
        } else {
            endDrag(screen);
            paintAll();
            answer_ = Answer::Accept;
        }
        return true;
    }
    if (code_.focused()) {
        codeKey(screen, e);
        return true;
    }
    const std::uint32_t wanted = source_.commandOf               ? source_.commandOf(e)
                                 : e.ctrl && e.key == pf::Key::Z ? command::kUndo
                                 : e.ctrl && e.key == pf::Key::Y ? command::kRedo
                                                                 : 0;
    if (wanted == command::kUndo || wanted == command::kRedo) {
        step(screen, wanted == command::kUndo);
    }
    return true;
}

void RecolourWindow::codeKey(ts2::ui::Screen& screen, const pf::Event& e) {
    if (e.ctrl && e.key == pf::Key::C) {
        pf::setClipboardText(code_.text());
    } else if (e.ctrl && e.key == pf::Key::V) {
        typeCode(screen, pf::clipboardText());
    } else {
        code_.key(screen, e.key, e.shift, e.ctrl);
    }
}

void RecolourWindow::typeCode(ts2::ui::Screen& screen, const std::string& typed) {
    // A pasted text can be of any length.
    constexpr std::size_t kMostRead = 64;
    if (const std::string text = wheel::hexOnly(std::string_view(typed).substr(0, kMostRead)); code_.focused() && !text.empty()) {
        code_.type(screen, text);
    }
}

bool RecolourWindow::applyCode(ts2::ui::Screen& screen) {
    const auto colour = wheel::fromHex(code_.text());
    if (colour) {
        setColour(screen, *colour);
    }
    return colour.has_value();
}

void RecolourWindow::leaveCode(ts2::ui::Screen& screen) {
    if (code_.focused() && !applyCode(screen)) {
        showColour(screen);
    }
}

void RecolourWindow::pressCode(ts2::ui::Screen& screen, int x, int y, bool shift) {
    const bool first = !code_.focused();
    code_.mouseDown(screen, codeX(screen, x), y, pf::ticksNs() / 1'000'000, shift && !first);
    if (first) {
        code_.mouseUp(screen, x, y);
        code_.selectAll(screen);
    }
}

// The box finds the place in its text as if the text began at its left, but it is centred.
int RecolourWindow::codeX(ts2::ui::Screen& screen, int x) const {
    constexpr int kGutter = 5;
    const int left = screen.position(codeBox_)[0], width = screen.width(codeBox_);
    return std::clamp(x - (width - screen.textWidth(codeBox_)) / 2 + kGutter, left, left + width - 1);
}

bool RecolourWindow::pressSlider(ts2::ui::Screen& screen, int handle, int bar, Drag slider, int x, int y) {
    const bool onHandle = overWindow(screen, handle, x, y);
    if (!onHandle && !overWindow(screen, bar, x, y)) {
        return false;
    }
    dragFrom_ = {onHandle ? x - screen.position(handle)[0] - kHandle / 2 : 0, 0};
    drag_ = slider;
    screen.hideTip();
    if (!onHandle) {
        drag(screen, x, y);
    }
    return true;
}

bool RecolourWindow::press(ts2::ui::Screen& screen, const pf::Event& e, int x, int y) {
    const bool wheelShown = screen.visible(wheelPage_);
    if (wheelShown && overWindow(screen, codeBox_, x, y)) {
        pressCode(screen, x, y, e.shift);
        return true;
    }
    leaveCode(screen);
    if (const auto button = screen.buttonAt(x, y)) {
        if (const auto part = std::ranges::find(partButtons_, *button); part != partButtons_.end() && partButtons_.size() > 1) {
            copyFrom_ = static_cast<std::size_t>(part - partButtons_.begin());
            byGrip_ = false;
            dragFrom_ = {x, y};
        } else if (const auto square = std::ranges::find(squares_, *button, &Swatch::button); square != squares_.end() && own_.size() > 1) {
            colourFrom_ = static_cast<std::size_t>(square - squares_.begin());
            dragFrom_ = {x, y};
        }
        return false;
    }
    if (const auto grip = std::ranges::find_if(partGrips_, [&](int g) { return overWindow(screen, g, x, y); }); grip != partGrips_.end()) {
        copyFrom_ = static_cast<std::size_t>(grip - partGrips_.begin());
        byGrip_ = true;
        dragFrom_ = {x, y};
        return true;
    }
    const auto [rootX, rootY] = screen.position(root_);
    const bool shines = source_.shine[partOf(picked_)].has_value();
    if (wheelShown && (pressSlider(screen, handleRings_, ramp_, Drag::Bar, x, y) ||
                       (shines && (pressSlider(screen, gloss_.handleRings, gloss_.light, Drag::Gloss, x, y) ||
                                   pressSlider(screen, mirror_.handleRings, mirror_.light, Drag::Mirror, x, y))))) {
        return true;
    }
    if (wheelShown && wheel::onWheel(onWheelAt(screen, x, y))) {
        drag_ = Drag::Wheel;
    } else if (overWindow(screen, view_, x, y)) {
        dragFrom_ = {x, y};
        drag_ = Drag::View;
        return true;
    } else if (onTop(screen, x, y)) {
        dragFrom_ = {x - rootX, y - rootY};
        drag_ = Drag::Window;
        return true;
    } else {
        return false;
    }
    drag(screen, x, y);
    return true;
}

bool RecolourWindow::onTop(const ts2::ui::Screen& screen, int x, int y) const {
    return overWindow(screen, grip_, x, y) || (overWindow(screen, root_, x, y) && y < screen.position(root_)[1] + kTopEdge);
}

bool RecolourWindow::over(const ts2::ui::Screen& screen, int x, int y) const {
    return overWindow(screen, root_, x, y) || overWindow(screen, grip_, x, y);
}

RecolourWindow::Pointer RecolourWindow::pointer(const ts2::ui::Screen& screen, int x, int y) const {
    if (drag_ == Drag::View) {
        return Pointer::Turn;
    }
    if (drag_ == Drag::Window || drag_ == Drag::Copy || drag_ == Drag::CopyColour || (copyFrom_ && byGrip_)) {
        return Pointer::Holding;
    }
    if (drag_ != Drag::None || copyFrom_ || colourFrom_ || code_.holdsMouse() || screen.buttonAt(x, y)) {
        return Pointer::Arrow;
    }
    if (overWindow(screen, view_, x, y)) {
        return Pointer::Turn;
    }
    const bool onGrip = std::ranges::any_of(partGrips_, [&](int grip) { return overWindow(screen, grip, x, y); });
    return onGrip || onTop(screen, x, y) ? Pointer::Hand : Pointer::Arrow;
}

wheel::Place RecolourWindow::onWheelAt(const ts2::ui::Screen& screen, int x, int y) const {
    const float half = static_cast<float>(kDiscSide) / 2;
    const auto [left, top] = screen.position(disc_);
    return {static_cast<float>(x - left) / half - 1, static_cast<float>(y - top) / half - 1};
}

void RecolourWindow::drag(ts2::ui::Screen& screen, int x, int y) {
    const auto valueOn = [&](int bar) {
        return wheel::valueAt(static_cast<float>(x - dragFrom_[0] - screen.position(bar)[0]), static_cast<float>(kBar.w), kHandle);
    };
    switch (drag_) {
    case Drag::Wheel: setPlace(screen, wheel::pickOnWheel(now_.places[picked_], onWheelAt(screen, x, y))); break;
    case Drag::Bar: {
        wheel::Hsv place = now_.places[picked_];
        place.value = valueOn(ramp_);
        setPlace(screen, place, true);
        break;
    }
    case Drag::Gloss: setShine(screen, gloss_, 1 - valueOn(gloss_.light)); break;
    case Drag::Mirror: setShine(screen, mirror_, 1 - valueOn(mirror_.light)); break;
    case Drag::View:
        if (x != dragFrom_[0]) {
            turn_ += static_cast<float>(x - dragFrom_[0]) * kTurnPerUnit;
            dragFrom_ = {x, y};
            moved_ = true;
        }
        break;
    case Drag::Copy:
        carryPart(screen, *copyFrom_, x - dragFrom_[0], y - dragFrom_[1]);
        copyTo_ = touched(screen, partFrames()[*copyFrom_], partFrames());
        lightFrames(screen);
        break;
    case Drag::CopyColour: carrySquare(screen, x - dragFrom_[0], y - dragFrom_[1]); break;
    case Drag::Window: moveTo(screen, x - dragFrom_[0], y - dragFrom_[1]); break;
    case Drag::None: break;
    }
}

void RecolourWindow::endDrag(ts2::ui::Screen& screen) {
    const Drag ended = std::exchange(drag_, Drag::None);
    const auto from = std::exchange(copyFrom_, std::nullopt), to = std::exchange(copyTo_, std::nullopt);
    if (ended == Drag::Copy && from) {
        carryPart(screen, *from, 0, 0);
        lightFrames(screen);
        if (to) {
            copyColours(screen, *from, *to);
        }
    }
    const auto colour = std::exchange(colourFrom_, std::nullopt), onto = std::exchange(colourTo_, std::nullopt);
    if (ended == Drag::CopyColour && colour) {
        lightSquares(screen);
        lightFrames(screen);
        showSquares(screen);
        const std::size_t first = first_[partOf(picked_)];
        if (onto || to) {
            copyColour(screen, first + *colour, onto ? first + *onto : first_[*to]);
        }
    }
    if (ended == Drag::Wheel || ended == Drag::Bar || ended == Drag::Gloss || ended == Drag::Mirror) {
        keepStep(screen);
    }
}

void RecolourWindow::moveTo(ts2::ui::Screen& screen, int x, int y) {
    const auto now = screen.size();
    const std::array<int, 2> size = now[0] > 0 && now[1] > 0 ? now : size_;
    const int top = grip_ >= 0 ? -kGrip.y : 0;
    screen.move(root_, std::clamp(x, 0, std::max(0, size[0] - screen.width(root_))), std::clamp(y, top, std::max(top, size[1] - screen.height(root_))));
}

void RecolourWindow::zoom(float by) {
    const float away = std::clamp(away_ + by, kNearest, kFurthest);
    moved_ = moved_ || away != away_;
    away_ = away;
}

void RecolourWindow::update(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    if (screen.uiSize() != drawnSize_) {
        drawWheel(screen);
        showShine(screen);
        moved_ = true;
    }
    moveTo(screen, screen.x(root_), screen.y(root_));
    constexpr std::uint64_t kMostPaintNs = 6'000'000;
    for (const std::uint64_t start = pf::ticksNs(); paintNext() && pf::ticksNs() - start < kMostPaintNs;) {
    }
    if (moved_) {
        showView(screen);
    }
}

void RecolourWindow::showView(ts2::ui::Screen& screen) {
    moved_ = false;
    const int w = screen.width(view_), h = screen.height(view_);
    if (!source_.view || w <= 0 || h <= 0) {
        return;
    }
    if (auto picture = source_.view(scaled(w, screen.uiSize()), scaled(h, screen.uiSize()), turn_, away_); picture && whole(*picture)) {
        screen.setImage(view_, std::move(*picture));
    }
}

} // namespace app
