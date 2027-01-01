#include "ui/screen.hpp"

#include "ui/edge_upscale.hpp"
#include "ui/line_breaks.hpp"

#include <chrono>

#include "diag/log.hpp"
#include "ui/tip_layout.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <sstream>

namespace ts2::ui {

namespace {

// Whether a script window sets its property 0x030092AC (a wparam of that id) to true.
bool captionShownAsTip(const ts2::ui::Window& source) {
    for (const auto& [name, value] : source.attributes) {
        if (name == "wparam" && value.size() > 10 && (value.rfind("0x030092ac,", 0) == 0 || value.rfind("0x030092AC,", 0) == 0)) {
            const auto comma = value.rfind(',');
            return comma != std::string::npos && value.substr(comma + 1) != "0" && value.substr(comma + 1) != "false";
        }
    }
    return false;
}

// The sound a button's script names under `name`, its track id, 0 for none.
std::uint32_t soundOf(const ui::Window& source, std::string_view name) {
    const auto key = source.list(name);
    return key.size() < 2 ? 0 : static_cast<std::uint32_t>(key.back());
}

// Which frame of a button's four-frame image strip each state shows (as the game's main menu
// shows them: idle, hovered and pressed). Disabled takes the one left, a bare outline.
constexpr int kButtonFrame[4] = {1, 3, 2, 0};  // normal, hover, pressed, disabled
// A radio button's frame pair for each look (normal, hover, pressed, disabled): dark, light, green and grey.
constexpr int kRadioFrame[4] = {0, 1, 2, 3};
constexpr float kRadioFrames = 8;

// Part of an image (u0..u1 of an iw x ih image) drawn over a window in nine pieces: corners kept,
// edges and middle stretched. The corners are `margin` pixels square, or a third of the part when
// `margin` is 0. They are always drawn whole, overlapping in a window narrower or shorter than two of
// them, and the edges and middle between them only where there is room. Inside a buffered window
// (`buffered`) the overlap shows once, as the last corner drawn over the first, so a see-through
// picture doesn't come out darker where its corners meet.
void pushThirds(std::vector<Quad>& out, int texture, float x0, float y0, float x1, float y1, float u0, float u1, float iw, float ih,
                int margin = 0, bool buffered = false) {
    const float cw = margin > 0 ? std::min(static_cast<float>(margin), (u1 - u0) * iw / 2) : std::floor((u1 - u0) * iw / 3);
    const float ch = margin > 0 ? std::min(static_cast<float>(margin), ih / 2) : std::floor(ih / 3);
    float xs[4] = {x0, x0 + cw, x1 - cw, x1}, ys[4] = {y0, y0 + ch, y1 - ch, y1};
    float us[4] = {u0, u0 + cw / iw, u1 - cw / iw, u1}, vs[4] = {0, ch / ih, 1 - ch / ih, 1};
    if (buffered && xs[1] > xs[2]) {
        xs[1] = std::max(xs[2], x0);
        us[1] = us[0] + (xs[1] - x0) / iw;
    }
    if (buffered && ys[1] > ys[2]) {
        ys[1] = std::max(ys[2], y0);
        vs[1] = vs[0] + (ys[1] - y0) / ih;
    }
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            if ((r == 1 && ys[1] >= ys[2]) || (c == 1 && xs[1] >= xs[2]) || xs[c + 1] <= xs[c] || ys[r + 1] <= ys[r]) {
                continue;
            }
            Quad q{xs[c], ys[r], xs[c + 1], ys[r + 1], us[c], vs[r], us[c + 1], vs[r + 1], texture};
            q.joined = static_cast<std::uint8_t>((c > 0 ? 1 : 0) | (r > 0 ? 2 : 0) | (c < 2 ? 4 : 0) | (r < 2 ? 8 : 0));
            out.push_back(q);
        }
    }
}

// An iw x ih image repeated across a window from its top left, cut at the right and bottom edges.
// A window holding more than kMaxTiles copies, as a tiny image would, gets the image stretched
// instead so a broken script can't flood the quad list.
void pushTiles(std::vector<Quad>& out, int texture, float x0, float y0, float x1, float y1, float iw, float ih) {
    constexpr float kMaxTiles = 4096;
    const float columns = std::ceil((x1 - x0) / iw), rows = std::ceil((y1 - y0) / ih);
    if (columns * rows > kMaxTiles) {
        out.push_back({x0, y0, x1, y1, 0, 0, 1, 1, texture});
        return;
    }
    for (float y = y0; y < y1; y += ih) {
        const float ty = std::min(y + ih, y1);
        for (float x = x0; x < x1; x += iw) {
            const float tx = std::min(x + iw, x1);
            Quad q{x, y, tx, ty, 0, 0, (tx - x) / iw, (ty - y) / ih, texture};
            q.joined = static_cast<std::uint8_t>((x > x0 ? 1 : 0) | (y > y0 ? 2 : 0) | (tx < x1 ? 4 : 0) | (ty < y1 ? 8 : 0));
            out.push_back(q);
        }
    }
}

// A script's edge image: its corners a third of the picture each way, drawn at their own size, and
// the parts between them repeated at their own size, as the game draws it (a dotted line stays
// dotted however long). A window smaller than two corners, or one that would take more than
// kMaxTiles pieces, gets the stretched thirds instead.
// `cut` is the script's imagerect (left, top, right, bottom). Its nine pieces end at thirds of its right
// and bottom, so they stop short of them, which Create a Sim's name boxes need.
void pushEdgeTiled(std::vector<Quad>& out, int texture, float x0, float y0, float x1, float y1, float iw, float ih, bool buffered,
                   const std::array<int, 4>& cut) {
    constexpr float kMaxTiles = 4096;
    float left = 0, top = 0, right = iw, bottom = ih;
    float cw = std::floor(iw / 3), ch = std::floor(ih / 3);
    const int pieceW = cut[2] / 3 - cut[0], pieceH = cut[3] / 3 - cut[1];
    if (cut[0] >= 0 && cut[1] >= 0 && pieceW > 0 && pieceH > 0 && static_cast<float>(cut[2]) <= iw && static_cast<float>(cut[3]) <= ih) {
        left = static_cast<float>(cut[0]);
        top = static_cast<float>(cut[1]);
        cw = static_cast<float>(pieceW);
        ch = static_cast<float>(pieceH);
        right = left + 3 * cw;
        bottom = top + 3 * ch;
    }
    const float mw = right - left - 2 * cw, mh = bottom - top - 2 * ch;
    const float innerW = x1 - x0 - 2 * cw, innerH = y1 - y0 - 2 * ch;
    // Each axis counts as at least one piece, so a flat window can't hide a very long one.
    const auto tooMany = [&] { return std::max(1.0f, std::ceil(innerW / mw)) * std::max(1.0f, std::ceil(innerH / mh)) > kMaxTiles; };
    if (mw <= 0 || mh <= 0 || innerW < 0 || innerH < 0 || tooMany()) {
        pushThirds(out, texture, x0, y0, x1, y1, 0, 1, iw, ih, 0, buffered);
        return;
    }
    // Each axis in pieces: the first corner, the middle repeated, the last corner.
    struct Piece {
        float at, size, from;  // screen start, length, source start (pixels)
    };
    const auto pieces = [](float start, float end, float corner, float middle, float from, float to) {
        std::vector<Piece> list{{start, corner, from}};
        for (float p = start + corner; p < end - corner; p += middle) {
            list.push_back({p, std::min(middle, end - corner - p), from + corner});
        }
        list.push_back({end - corner, corner, to - corner});
        return list;
    };
    const auto columns = pieces(x0, x1, cw, mw, left, right), rows = pieces(y0, y1, ch, mh, top, bottom);
    for (const Piece& r : rows) {
        for (const Piece& c : columns) {
            if (c.size <= 0 || r.size <= 0) {
                continue;
            }
            Quad q{c.at, r.at, c.at + c.size, r.at + r.size, c.from / iw, r.from / ih, (c.from + c.size) / iw, (r.from + r.size) / ih, texture};
            q.joined = static_cast<std::uint8_t>((c.at > x0 ? 1 : 0) | (r.at > y0 ? 2 : 0) | (c.at + c.size < x1 ? 4 : 0) |
                                                 (r.at + r.size < y1 ? 8 : 0));
            out.push_back(q);
        }
    }
}

std::array<float, 4> color(const std::vector<std::int64_t>& rgb) {
    if (rgb.size() < 3) {
        return {1, 1, 1, 1};
    }
    return {static_cast<float>(rgb[0]) / 255, static_cast<float>(rgb[1]) / 255, static_cast<float>(rgb[2]) / 255, 1};
}

// Puts `from` into `to` with its top left at (x, y), keeping the texel of higher coverage where
// both have one, so a line reaching into the one above doesn't clear its descenders.
void mergeInto(const tga::Pixels& from, tga::Pixels& to, int x, int y) {
    if (from.rgba.size() != static_cast<std::size_t>(from.width) * from.height * 4) {
        return;
    }
    for (std::uint32_t row = 0; row < from.height; ++row) {
        const std::int64_t ty = std::int64_t{y} + row;
        if (ty < 0 || ty >= std::int64_t{to.height}) {
            continue;
        }
        for (std::uint32_t col = 0; col < from.width; ++col) {
            const std::int64_t tx = std::int64_t{x} + col;
            if (tx < 0 || tx >= std::int64_t{to.width}) {
                continue;
            }
            const auto src = from.rgba.begin() + static_cast<std::ptrdiff_t>((static_cast<std::size_t>(row) * from.width + col) * 4);
            const auto dst = to.rgba.begin() + static_cast<std::ptrdiff_t>((static_cast<std::size_t>(ty) * to.width + static_cast<std::size_t>(tx)) * 4);
            if (src[3] > dst[3]) {
                std::copy_n(src, 4, dst);
            }
        }
    }
}

// Each fully clear texel next to a visible one takes that neighbour's colour (side neighbours before
// corner ones), keeping its alpha of 0. A picture enlarged with the UI blends each texel with the next
// along its edge, and would otherwise show a fringe of whatever colour the clear texels hold (magenta
// in the game's art), such as an outline round every station button in Audio Options.
void colourClearTexels(tga::Pixels& p) {
    const std::size_t w = p.width, h = p.height;
    if (w == 0 || h == 0 || p.rgba.size() != w * h * 4) {
        return;
    }
    // Only clear texels change, and only visible ones are read, so no copy is needed.
    const std::vector<std::uint8_t>& was = p.rgba;
    constexpr int kNear[8][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
            const std::size_t at = (y * w + x) * 4;
            if (was[at + 3] != 0) {
                continue;
            }
            for (const auto& [dx, dy] : kNear) {
                const auto nx = static_cast<std::ptrdiff_t>(x) + dx, ny = static_cast<std::ptrdiff_t>(y) + dy;
                if (nx < 0 || ny < 0 || nx >= static_cast<std::ptrdiff_t>(w) || ny >= static_cast<std::ptrdiff_t>(h)) {
                    continue;
                }
                const std::size_t from = (static_cast<std::size_t>(ny) * w + static_cast<std::size_t>(nx)) * 4;
                if (was[from + 3] != 0) {
                    std::copy_n(was.begin() + static_cast<std::ptrdiff_t>(from), 3, p.rgba.begin() + static_cast<std::ptrdiff_t>(at));
                    break;
                }
            }
        }
    }
}

} // namespace

Screen::Screen(content::UiData& data, Fonts& fonts) : data_(data), fonts_(fonts) {
    white_ = texture({1, 1, {255, 255, 255, 255}});
}

int Screen::texture(tga::Pixels pixels, tga::Pixels sharp, bool text) {
    colourClearTexels(pixels);
    colourClearTexels(sharp);
    int index = static_cast<int>(textures_.size());
    if (!freeTextures_.empty()) {
        index = freeTextures_.back();
        freeTextures_.pop_back();
        textures_[static_cast<std::size_t>(index)] = std::move(pixels);
    } else {
        textures_.push_back(std::move(pixels));
    }
    sharp_.resize(textures_.size());
    textureVersion_.resize(textures_.size());
    ++textureVersion_[static_cast<std::size_t>(index)];
    sharpSize_.resize(textures_.size());
    sharpSize_[static_cast<std::size_t>(index)] = text ? std::array<std::uint32_t, 2>{sharp.width, sharp.height} : std::array<std::uint32_t, 2>{0, 0};
    sharp_[static_cast<std::size_t>(index)] = std::move(sharp);
    if (static_cast<std::size_t>(index) < visible_.size()) {
        visible_[static_cast<std::size_t>(index)] = {};
    }
    changed_.push_back(index);
    return index;
}

void Screen::replaceTexture(int texture, tga::Pixels pixels, tga::Pixels sharp, bool text) {
    colourClearTexels(pixels);
    colourClearTexels(sharp);
    textures_[static_cast<std::size_t>(texture)] = std::move(pixels);
    sharp_.resize(textures_.size());
    textureVersion_.resize(textures_.size());
    ++textureVersion_[static_cast<std::size_t>(texture)];
    sharpSize_.resize(textures_.size());
    sharpSize_[static_cast<std::size_t>(texture)] = text ? std::array<std::uint32_t, 2>{sharp.width, sharp.height} : std::array<std::uint32_t, 2>{0, 0};
    sharp_[static_cast<std::size_t>(texture)] = std::move(sharp);
    if (static_cast<std::size_t>(texture) < visible_.size()) {
        visible_[static_cast<std::size_t>(texture)] = {};
    }
    changed_.push_back(texture);
}

tga::Pixels Screen::takePixels(int texture) {
    if (texture < 0 || static_cast<std::size_t>(texture) >= textures_.size()) {
        return {};
    }
    tga::Pixels& kept = textures_[static_cast<std::size_t>(texture)];
    const std::size_t texels = static_cast<std::size_t>(kept.width) * kept.height;
    if (kept.rgba.size() != texels * 4) {
        // A picture already handed over can still get its enlarged copy.
        if (static_cast<std::size_t>(texture) < sharp_.size() && !sharp_[static_cast<std::size_t>(texture)].rgba.empty()) {
            return std::exchange(sharp_[static_cast<std::size_t>(texture)], {});
        }
        return {};
    }
    std::vector<bool> visible(texels);
    for (std::size_t i = 0; i < texels; ++i) {
        visible[i] = kept.rgba[i * 4 + 3] != 0;
    }
    if (visible_.size() < textures_.size()) {
        visible_.resize(textures_.size());
    }
    visible_[static_cast<std::size_t>(texture)] = std::move(visible);
    tga::Pixels out{kept.width, kept.height, std::move(kept.rgba)};
    kept.rgba = {};
    if (static_cast<std::size_t>(texture) < sharp_.size() && !sharp_[static_cast<std::size_t>(texture)].rgba.empty()) {
        out = std::exchange(sharp_[static_cast<std::size_t>(texture)], {});
    }
    return out;
}

std::array<std::uint32_t, 2> Screen::sharpSize(int texture) const {
    if (texture < 0 || static_cast<std::size_t>(texture) >= sharpSize_.size()) {
        return {0, 0};
    }
    return sharpSize_[static_cast<std::size_t>(texture)];
}

int Screen::uiImage(std::uint32_t group, std::uint32_t instance, bool keyed) {
    const std::uint64_t key = static_cast<std::uint64_t>(group) << 32 | instance;
    auto& cache = keyed ? keyedImages_ : images_;
    if (const auto known = cache.find(key); known != cache.end()) {
        return known->second;
    }
    auto px = uiPixels(group, instance, keyed);
    if (!px) {
        return -1;
    }
    const int made = texture(*px, {}, false);
    startSmoothing(made, *px);
    cache[key] = made;
    return made;
}

std::optional<tga::Pixels> Screen::uiImageOf(int window) {
    if (window < 0 || static_cast<std::size_t>(window) >= windows_.size()) {
        return std::nullopt;
    }
    const Window& w = windows_[static_cast<std::size_t>(window)];
    if (w.image < 0 || w.ownImage) {
        return std::nullopt;
    }
    for (const auto& [key, made] : w.keyed ? keyedImages_ : images_) {
        if (made == w.image) {
            return uiPixels(static_cast<std::uint32_t>(key >> 32), static_cast<std::uint32_t>(key), w.keyed);
        }
    }
    return std::nullopt;
}

std::optional<tga::Pixels> Screen::uiPixels(std::uint32_t group, std::uint32_t instance, bool keyed) {
    auto px = data_.image(group, instance);
    if (px && keyed) {
        // The buffer shows through where a pixel's colour is exactly magenta, whatever its alpha.
        for (std::size_t i = 0; i + 3 < px->rgba.size(); i += 4) {
            if (px->rgba[i] == 255 && px->rgba[i + 1] == 0 && px->rgba[i + 2] == 255) {
                px->rgba[i] = px->rgba[i + 1] = px->rgba[i + 2] = px->rgba[i + 3] = 0;
            }
        }
    }
    return px;
}

void Screen::startSmoothing(int texture, const tga::Pixels& pixels) {
    if (textSharpness_ <= 1 || texture < 0) {
        return;
    }
    // Doubled once up to a UI twice its size, twice past that.
    const bool twice = textSharpness_ > 2;
    smoothing_.push_back({texture, textureVersion_[static_cast<std::size_t>(texture)], std::async(std::launch::async, [pixels, twice] {
                              tga::Pixels out = edgeUpscale2x(pixels);
                              // A picture too large to double again keeps its first copy.
                              if (twice && !out.rgba.empty()) {
                                  if (tga::Pixels again = edgeUpscale2x(out); !again.rgba.empty()) {
                                      out = std::move(again);
                                  }
                              }
                              return out;
                          })});
}

void Screen::takeSmoothed() {
    constexpr auto kStill = std::chrono::milliseconds(250);
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(stills_, [&](auto& entry) {
        auto& [texture, still] = entry;
        const auto t = static_cast<std::size_t>(texture);
        if (t >= textureVersion_.size() || textureVersion_[t] != still.version) {
            return true;  // changed or freed since, and set again if it's still shown
        }
        if (now - still.set < kStill) {
            return false;
        }
        startSmoothing(texture, still.pixels);
        return true;
    });
    std::erase_if(smoothing_, [&](Smoothing& s) {
        if (s.copy.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return false;
        }
        tga::Pixels copy = s.copy.get();
        const auto t = static_cast<std::size_t>(s.texture);
        if (t < textures_.size() && textureVersion_[t] == s.version && textures_[t].width != 0 && !copy.rgba.empty()) {
            colourClearTexels(copy);
            sharp_[t] = std::move(copy);
            changed_.push_back(s.texture);
        }
        return true;
    });
}

void Screen::resmoothPictures() {
    for (const bool keyed : {false, true}) {
        for (const auto& [key, made] : keyed ? keyedImages_ : images_) {
            if (auto px = uiPixels(static_cast<std::uint32_t>(key >> 32), static_cast<std::uint32_t>(key), keyed)) {
                replaceTexture(made, *px, {}, false);
                startSmoothing(made, *px);
            }
        }
    }
}

bool Screen::setImage(int window, std::uint32_t group, std::uint32_t instance) {
    if (window < 0 || static_cast<std::size_t>(window) >= windows_.size()) {
        return false;
    }
    Window& w = windows_[static_cast<std::size_t>(window)];
    const int found = uiImage(group, instance, w.keyed);
    if (found < 0) {
        return false;
    }
    if (w.ownImage) {
        release(w.image);
        w.ownImage = false;
    }
    w.image = found;
    w.imageRect = {};
    w.edge = false;
    w.edgeMargin = 0;
    return true;
}

void Screen::release(int texture) {
    if (texture >= 0 && texture != white_) {
        textures_[static_cast<std::size_t>(texture)] = {};
        if (static_cast<std::size_t>(texture) < sharp_.size()) {
            sharp_[static_cast<std::size_t>(texture)] = {};
            sharpSize_[static_cast<std::size_t>(texture)] = {};
            ++textureVersion_[static_cast<std::size_t>(texture)];
        }
        if (static_cast<std::size_t>(texture) < visible_.size()) {
            visible_[static_cast<std::size_t>(texture)] = {};
        }
        freeTextures_.push_back(texture);
    }
}

int Screen::add(const ui::Window& source, int parent) {
    Window w;
    const std::string iid = source.text("iid");
    w.kind = iid == "IGZWinGen" ? Kind::Generic
             : iid == "IGZWinBMP" ? Kind::Bitmap
             : iid == "IGZWinBtn" ? Kind::Button
             : iid == "IGZWinText" ? Kind::Text
             : iid == "IGZWinTextEdit" ? Kind::TextEdit
             : iid == "IGZWinFlatRect" ? Kind::Rect
                                      : Kind::Other;
    w.id = source.number("id").value_or(0);
    w.grid = iid == "IGZWinGrid";
    w.parent = parent;
    const auto area = source.list("area");
    if (area.size() == 4) {
        w.x = static_cast<int>(area[0]);
        w.y = static_cast<int>(area[1]);
        w.w = static_cast<int>(area[2] - area[0]);
        w.h = static_cast<int>(area[3] - area[1]);
    }
    w.visible = source.flag("winflag_visible");
    w.enabled = source.get("winflag_enabled") != "no";
    w.ignoresMouse = source.flag("winflag_ignoremouse");
    w.container = source.flag("winflag_container");
    std::string clsid = source.text("clsid");
    std::transform(clsid.begin(), clsid.end(), clsid.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    w.captionHit = clsid == "0x4ca92f03";
    if (source.flag("winflag_mousetrans")) {
        w.overChildren = clsid == "0x49495e7f" || clsid == "0x0c683787";
        w.seeThrough = source.flag("winflag_pbuff") && (source.flag("winflag_pbufftrans") || source.flag("winflag_premulalpha"));
    }
    w.buffered = source.flag("winflag_pbuff");
    w.blends = source.get("winflag_alphablend") != "no";
    w.fadeEffects = source.flag("winflag_fadeeffects");
    w.inBuffer = w.buffered ||
                 (parent >= 0 && static_cast<std::size_t>(parent) < windows_.size() && windows_[static_cast<std::size_t>(parent)].inBuffer);
    w.keyed = source.flag("winflag_pbufftrans") ||
              (parent >= 0 && static_cast<std::size_t>(parent) < windows_.size() && windows_[static_cast<std::size_t>(parent)].keyed);
    const auto image = source.list("image");
    if (image.size() >= 2) {
        if (const int found = uiImage(static_cast<std::uint32_t>(image[image.size() - 2]), static_cast<std::uint32_t>(image.back()), w.keyed); found >= 0) {
            w.image = found;
        }
    }
    const auto rect = source.list("imagerect");
    if (rect.size() == 4) {
        w.imageRect = {static_cast<int>(rect[0]), static_cast<int>(rect[1]), static_cast<int>(rect[2]), static_cast<int>(rect[3])};
    }
    // A generic window's picture drawn by its blttype "edge" is stretched around its border too.
    w.edge = source.flag("edgeimage") || source.get("blttype") == "edge";
    // With "tiled" the script's picture repeats across it.
    w.tiled = w.kind == Kind::Generic && w.image >= 0 && source.get("blttype") == "tiled";
    const auto style = source.text("style");
    w.toggle = style == "toggle";
    w.holdsChecked = source.get("toggle") == std::optional<std::string_view>("on");
    w.checkBox = style == "checkbox" || style == "radiobtn" || style == "radiocheck";
    w.radioCheck = style == "radiocheck";
    w.autosize = source.flag("autosize");
    // A picture window with transparentbkg=no fills its area with its fillcolor. Its picture is
    // copied over the fill and replaces it, so the fill shows only in a window without a picture,
    // as the Game Tip Encyclopedia's line beside its tabs.
    if (w.kind == Kind::Bitmap && source.get("transparentbkg") == std::optional<std::string_view>("no")) {
        w.background = color(source.list("fillcolor"));
    }
    const auto res = source.list("captionres");
    if (res.size() == 2 && res[0] != 0) {
        w.text = data_.text(static_cast<std::uint32_t>(res[0]), static_cast<std::uint32_t>(res[1]));
    } else if (w.kind == Kind::Text || w.kind == Kind::Rect || w.kind == Kind::Generic) {
        // A flat rectangle's or generic window's caption isn't drawn. Some name the window their
        // panel anchors to, and the options panels name a settings group's setting.
        w.text = source.text("caption");
    } else if (w.kind == Kind::TextEdit) {
        w.text = source.text("initvalue");
    }
    w.font = source.text("font");
    w.clickSound = soundOf(source, "btnclicksnd");
    w.releaseSound = soundOf(source, "btnupsnd");
    w.actsOnPress = source.get("triggerondown") == std::optional<std::string_view>("on");
    w.shiftsCaption = w.kind == Kind::Button && source.get("shiftcaption") != std::optional<std::string_view>("no");
    // Align names run from "lefttop" to "rightbottom", and "center" centres both ways.
    const std::string align = source.text("align");
    w.hAlign = align.rfind("center", 0) == 0 ? HAlign::Centre : align.rfind("right", 0) == 0 ? HAlign::Right : HAlign::Left;
    w.vAlign = align.size() >= 6 && align.compare(align.size() - 6, 6, "center") == 0 ? VAlign::Middle
               : align.find("bottom") != std::string::npos                          ? VAlign::Bottom
                                                                                       : VAlign::Top;
    w.textColor = color(source.list(w.kind == Kind::Text ? "forecolor" : "colorfontnormal"));
    if (const auto disabled = source.list("colorfontdisabled"); w.kind == Kind::Button && disabled.size() >= 3) {
        w.disabledTextColor = color(disabled);
    }
    if (const auto hilited = source.list("colorfonthilited"); w.kind == Kind::Button && hilited.size() >= 3) {
        w.hoverTextColor = color(hilited);
    }
    if (w.kind == Kind::TextEdit) {
        w.highlightColor = color(source.list("highlightcolor"));
        w.selectedTextColor = color(source.list("colorfonthilited"));
        w.caretColor = color(source.list("caretcolor"));
    }
    w.paint = w.kind != Kind::Generic || source.flag("paint");
    const auto gutters = source.list("gutters");
    // Two gutters are the left and right one, then the top and bottom one.
    if (gutters.size() >= 4) {
        w.gutters = {static_cast<int>(gutters[0]), static_cast<int>(gutters[1]), static_cast<int>(gutters[2]), static_cast<int>(gutters[3])};
    } else if (gutters.size() >= 2) {
        w.gutters = {static_cast<int>(gutters[0]), static_cast<int>(gutters[1]), static_cast<int>(gutters[0]), static_cast<int>(gutters[1])};
    }
    w.wrapped = source.flag("wrapped");
    w.wrapCaption = w.kind == Kind::Button && source.flag("wrapcaption");
    w.showCaption = w.kind != Kind::Button || source.flag("showcaption");
    if (w.kind == Kind::Button && source.flag("tips")) {
        const auto tipres = source.list("tipres");
        w.tip = tipres.size() == 2 && tipres[0] != 0 ? data_.text(static_cast<std::uint32_t>(tipres[0]), static_cast<std::uint32_t>(tipres[1]))
                                                    : source.text("tiptext");
    }
    w.tipTimeout = source.get("tipstimeout") != "no";
    // A window whose script sets its property 0x030092AC shows its caption as a tip, as the game's.
    // Only a caption from a text table is taken here. A caption written in the script itself is a
    // placeholder that a panel fills in (or a window's name), which the panel sets as the tip itself.
    if (w.tip.empty() && res.size() == 2 && res[0] != 0 && captionShownAsTip(source)) {
        w.tip = w.text;
    }

    int index = static_cast<int>(windows_.size());
    if (!freeWindows_.empty()) {
        index = freeWindows_.back();
        freeWindows_.pop_back();
        windows_[static_cast<std::size_t>(index)] = std::move(w);
    } else {
        windows_.push_back(std::move(w));
    }
    if (parent >= 0) {
        windows_[static_cast<std::size_t>(parent)].children.push_back(index);
    }
    for (const auto& child : source.children) {
        add(child, index);
    }
    layoutText(index);
    return index;
}

void Screen::layoutText(int index) {
    Window& w = windows_[static_cast<std::size_t>(index)];
    w.lineStarts.clear();
    if (w.text.empty() || !(w.kind == Kind::Text || w.kind == Kind::TextEdit || (w.kind == Kind::Button && w.showCaption))) {
        return;
    }
    const FontStyle& style = fonts_.style(w.font);
    std::vector<std::string> lines;
    if (w.kind == Kind::TextEdit && w.wrapped) {
        // A wrapped text box keeps its text as typed, so that a place in it can be found on its lines.
        w.lineStarts = wrapStarts(w, style);
        w.lineHeight = fonts_.boxLineHeight(style);
        // Only the whole lines that fit from the one at the top are drawn, so the last one's
        // descenders show below it and nothing of the next line does.
        w.topLine = std::clamp(w.topLine, 0, static_cast<int>(w.lineStarts.size()) - 1);
        const std::size_t first = static_cast<std::size_t>(w.topLine);
        const std::size_t last = std::min(w.lineStarts.size(), first + static_cast<std::size_t>(visibleLines(index)));
        for (std::size_t i = first; i < last; ++i) {
            const std::size_t end = i + 1 < w.lineStarts.size() ? w.lineStarts[i + 1] : w.text.size();
            std::string line = w.text.substr(w.lineStarts[i], end - w.lineStarts[i]);
            while (!line.empty() && (line.back() == ' ' || line.back() == '\n')) {
                line.pop_back();
            }
            lines.push_back(std::move(line));
        }
    } else {
        lines = wrapLines(w, style);
    }
    // Text windows and button captions in a Type 1 or TrueType font are placed as the game places them. A text
    // window is then drawn line by line (see emitLines), from an image that holds one band per
    // line, each line at the band's left edge.
    const auto gameLine = fonts_.gameLine(style);
    const auto game = w.kind == Kind::Text ? gameLine : std::nullopt;
    const int step = w.lineStarts.empty() ? std::max(1, fonts_.lineHeight(style)) : w.lineHeight;
    tga::Pixels block;
    block.width = 1;
    std::vector<TextImage> drawn;
    std::uint32_t band = 1;
    for (const auto& l : lines) {
        TextImage d = fonts_.draw(style, l, textSharpness_);
        // A broken string of thousands of lines keeps only as many as one text picture holds.
        const std::int64_t row = game ? std::max(band, d.pixels.height) : static_cast<std::uint32_t>(step);
        if (!drawn.empty() && row * static_cast<std::int64_t>(drawn.size() + 1) + 2 > kMaxTextImage) {
            diag::warnOnce("ui: a text's lines past the largest text picture are left out");
            break;
        }
        block.width = std::max(block.width, d.pixels.width);
        band = std::max(band, d.pixels.height);
        drawn.push_back(std::move(d));
    }
    lines.resize(drawn.size());
    const int lineHeight = game ? static_cast<int>(band) : step;
    block.height = static_cast<std::uint32_t>(std::max(1, lineHeight * static_cast<int>(lines.size()) + (game ? 0 : 2)));
    // A button caption in a Type 1 or TrueType face is placed by the font's measures, not by this picture, so
    // the picture can hold the last line's glyphs whole.
    if (w.kind == Kind::Button && gameLine && !lines.empty()) {
        block.height = std::max(block.height, static_cast<std::uint32_t>(lineHeight * static_cast<int>(lines.size() - 1)) + band);
    }
    // A text box's last line keeps its descenders whole, as only the window cuts its text off.
    if ((!w.lineStarts.empty() || w.kind == Kind::TextEdit) && !lines.empty()) {
        block.height = std::max(block.height, static_cast<std::uint32_t>(lineHeight * static_cast<int>(lines.size() - 1)) + band);
    }
    block.rgba.assign(static_cast<std::size_t>(block.width) * block.height * 4, 0);
    const bool centered = !game && w.hAlign == HAlign::Centre;
    const bool right = !game && w.hAlign == HAlign::Right;
    w.lineWidths.clear();
    if (game) {
        // The game measures a line without its trailing spaces. Its lines step by the font's line
        // height plus its line spacing, and the first baseline is the spacing plus the ascent below
        // the top of the text.
        for (const auto& l : lines) {
            w.lineWidths.push_back(fonts_.width(style, l.substr(0, l.find_last_not_of(" \t\r\n") + 1)));
        }
        w.band = static_cast<int>(band);
        // A broken font's negative spacing could step lines upward. One pixel is the least.
        w.lineStep = std::max(1, game->height + style.lineSpacing);
        w.firstBaseline = style.lineSpacing + game->ascent;
        w.fontHeight = game->height;
    }
    for (std::size_t i = 0; i < drawn.size(); ++i) {
        const auto& d = drawn[i].pixels;
        const std::uint32_t dx = centered ? (block.width - d.width) / 2 : right ? block.width - d.width : 0;
        const std::uint32_t dy = static_cast<std::uint32_t>(lineHeight) * static_cast<std::uint32_t>(i);
        for (std::uint32_t y = 0; y < d.height && dy + y < block.height; ++y) {
            const std::size_t from = static_cast<std::size_t>(y) * d.width * 4;
            const std::size_t to = (static_cast<std::size_t>(dy + y) * block.width + dx) * 4;
            // The line above keeps its descenders.
            if (i > 0 && y + static_cast<std::uint32_t>(lineHeight) < drawn[i - 1].pixels.height) {
                for (std::size_t at = 0; at < static_cast<std::size_t>(d.width) * 4; at += 4) {
                    if (d.rgba[from + at + 3] >= block.rgba[to + at + 3]) {
                        std::copy_n(d.rgba.begin() + static_cast<std::ptrdiff_t>(from + at), 4, block.rgba.begin() + static_cast<std::ptrdiff_t>(to + at));
                    }
                }
                continue;
            }
            std::copy_n(d.rgba.begin() + static_cast<std::ptrdiff_t>(from), static_cast<std::size_t>(d.width) * 4,
                        block.rgba.begin() + static_cast<std::ptrdiff_t>(to));
        }
    }
    tga::Pixels sharp;
    if (textSharpness_ > 1) {
        sharp.width = static_cast<std::uint32_t>(std::min(sharpPixels(static_cast<int>(block.width), textSharpness_), kMaxTextImage));
        sharp.height = static_cast<std::uint32_t>(std::min(sharpPixels(static_cast<int>(block.height), textSharpness_), kMaxTextImage));
        sharp.rgba.assign(static_cast<std::size_t>(sharp.width) * sharp.height * 4, 0);
        for (std::size_t i = 0; i < drawn.size(); ++i) {
            const auto& d = drawn[i].pixels;
            const std::uint32_t dx = centered ? (block.width - d.width) / 2 : right ? block.width - d.width : 0;
            const auto dy = static_cast<std::uint32_t>(lineHeight) * static_cast<std::uint32_t>(i);
            mergeInto(drawn[i].sharp, sharp, sharpPixels(static_cast<int>(dx), textSharpness_), sharpPixels(static_cast<int>(dy), textSharpness_));
        }
    }
    w.baseline = drawn.empty() ? 0 : drawn.front().baseline;
    w.lines = std::max(1, static_cast<int>(lines.size()));
    w.captionLine = w.kind == Kind::Button ? gameLine : std::nullopt;
    w.editBaseline = w.kind == Kind::TextEdit && gameLine ? std::optional<int>(style.lineSpacing + gameLine->ascent) : std::nullopt;
    if (w.captionLine) {
        w.lineStep = std::max(1, w.captionLine->height + style.lineSpacing);
        w.firstBaseline = style.lineSpacing + w.captionLine->ascent;
        w.captionWidth = 0;
        for (const auto& l : lines) {
            w.captionWidth = std::max(w.captionWidth, fonts_.width(style, l.substr(0, l.find_last_not_of(" \t\r\n") + 1)));
        }
    }
    if (w.textImage >= 0) {
        replaceTexture(w.textImage, std::move(block), std::move(sharp));
    } else {
        w.textImage = texture(std::move(block), std::move(sharp));
    }
}

void Screen::setTextSharpness(float sharpness) {
    if (sharpness == textSharpness_) {
        return;
    }
    textSharpness_ = sharpness;
    resmoothPictures();
    for (int i = 0; i < static_cast<int>(windows_.size()); ++i) {
        Window& w = windows_[static_cast<std::size_t>(i)];
        if (w.textImage >= 0) {
            layoutText(i);
        }
        // A tip is drawn again the next time it shows.
        release(w.tipImage);
        w.tipImage = -1;
    }
    setSpotTip(std::exchange(spotTip_.text, {}), spotTip_.pictureId);
    setWorldTip(std::exchange(worldTip_.text, {}));
}

// A window's text as lines. A text window, wrapped text and a button caption with wrapcaption break
// between words to fit the area inside the gutters, each paragraph on its own, and lose their blank
// lines at the end. A text window breaks its lines even when its script says it isn't wrapped.
std::vector<std::string> Screen::wrapLines(const Window& w, const FontStyle& style) const {
    if (!w.wrapped && !w.wrapCaption && w.kind != Kind::Text) {
        return {w.text};
    }
    // A scroll bar inside the window takes its share of the width.
    int room = w.w - 2 * w.gutters[0];
    for (const int c : w.children) {
        const Window& child = windows_[static_cast<std::size_t>(c)];
        if (child.kind == Kind::Other && child.x > 0) {
            room = std::min(room, child.x - 2 * w.gutters[0]);
        }
    }
    if (w.text.find('\r') == std::string::npos) {
        return wrapAt(w.text, style, room);
    }
    // A carriage return breaks the line too, alone or before a line feed.
    std::string text;
    text.reserve(w.text.size());
    for (std::size_t i = 0; i < w.text.size(); ++i) {
        if (w.text[i] != '\r') {
            text += w.text[i];
        } else if (i + 1 == w.text.size() || w.text[i + 1] != '\n') {
            text += '\n';
        }
    }
    return wrapAt(text, style, room);
}

std::vector<std::size_t> Screen::wrapStarts(const Window& w, const FontStyle& style) const {
    int room = w.w - 2 * w.gutters[0];
    for (const int c : w.children) {
        const Window& child = windows_[static_cast<std::size_t>(c)];
        if (child.kind == Kind::Other && child.x > 0) {
            room = std::min(room, child.x - 2 * w.gutters[0]);
        }
    }
    return breakLines(w.text, style, room, w.kind == Kind::TextEdit);
}

std::vector<std::size_t> Screen::cutWord(std::string_view word, const FontStyle& style, int room) const {
    std::vector<std::size_t> cuts;
    // Thai letters stay with their marks. How the game groups them is not known yet.
    if (room <= 0 || word.find("\xE0\xB8") != std::string_view::npos || word.find("\xE0\xB9") != std::string_view::npos) {
        return cuts;
    }
    std::vector<std::pair<std::size_t, int>> letters;
    int left = 0;
    for (std::size_t at = 0; at < word.size();) {
        std::size_t length = 1;
        (void)firstCodePoint(word.substr(at), length);
        length = std::max<std::size_t>(length, 1);
        letters.emplace_back(at, fonts_.width(style, std::string(word.substr(at, length))));
        left += letters.back().second;
        at += length;
    }
    // A cut line stays narrower than the box. What fits whole stays whole.
    for (std::size_t i = 0; i < letters.size() && left > room;) {
        int used = 0;
        do {
            used += letters[i].second;
            ++i;
        } while (i < letters.size() && used + letters[i].second < room);
        left -= used;
        if (i < letters.size()) {
            cuts.push_back(letters[i].first);
        }
    }
    return cuts;
}

std::vector<std::size_t> Screen::breakLines(const std::string& text, const FontStyle& style, int room, bool cutsWords) const {
    // A limit for a broken file's text: past it the rest stays on the last line.
    constexpr std::size_t kMostLines = 4096;
    std::vector<std::size_t> starts{0};
    std::size_t paragraph = 0;
    while (paragraph <= text.size() && starts.size() < kMostLines) {
        const std::size_t end = std::min(text.find('\n', paragraph), text.size());
        const std::string_view part = std::string_view(text).substr(paragraph, end - paragraph);
        // Pieces join a line while it fits without the spaces at its end, which may hang past
        // the edge. A piece wider than a whole line stays whole unless words are cut.
        std::size_t line = 0;
        std::vector<std::size_t> pieces = lineBreaks(part);
        pieces.push_back(part.size());
        std::size_t piece = 0;
        for (const std::size_t next : pieces) {
            if (piece > line && fonts_.width(style, std::string(withoutTrailingSpaces(part.substr(line, next - line)))) > room) {
                line = piece;
                starts.push_back(paragraph + line);
                if (starts.size() >= kMostLines) {
                    break;
                }
            }
            if (cutsWords && piece == line) {
                const std::string_view word = withoutTrailingSpaces(part.substr(line, next - line));
                if (fonts_.width(style, std::string(word)) > room) {
                    for (const std::size_t cut : cutWord(word, style, room)) {
                        if (starts.size() >= kMostLines) {
                            break;
                        }
                        line = piece + cut;
                        starts.push_back(paragraph + line);
                    }
                }
            }
            piece = next;
        }
        if (end >= text.size()) {
            break;
        }
        paragraph = end + 1;
        starts.push_back(paragraph);
    }
    return starts;
}

std::vector<std::string> Screen::wrapAt(const std::string& text, const FontStyle& style, int room) const {
    const std::vector<std::size_t> starts = breakLines(text, style, room);
    std::vector<std::string> lines;
    for (std::size_t i = 0; i < starts.size(); ++i) {
        const std::size_t end = i + 1 < starts.size() ? starts[i + 1] : text.size();
        std::string_view line = std::string_view(text).substr(starts[i], end - starts[i]);
        if (!line.empty() && line.back() == '\n') {
            line.remove_suffix(1);
        }
        lines.emplace_back(withoutTrailingSpaces(line));
    }
    while (!lines.empty() && lines.back().empty()) {
        lines.pop_back();
    }
    return lines;
}

int Screen::load(std::uint32_t group, std::uint32_t instance, int x, int y, int parent) {
    const auto script = data_.script(group, instance);
    if (!script || script->empty()) {
        return -1;
    }
    return addWindows(*script, x, y, parent);
}

int Screen::addWindows(const std::vector<ui::Window>& windows, int x, int y, int parent) {
    if (windows.empty()) {
        return -1;
    }
    int top = -1;
    for (const auto& w : windows) {
        const int i = add(w, parent);
        if (top < 0) {
            top = i;
        }
        if (parent < 0) {
            roots_.push_back(i);
        }
    }
    move(top, x, y);
    return top;
}

int Screen::find(int root, std::uint32_t id) const {
    if (root < 0) {
        return -1;
    }
    if (windows_[static_cast<std::size_t>(root)].id == id) {
        return root;
    }
    for (const int c : windows_[static_cast<std::size_t>(root)].children) {
        if (const int f = find(c, id); f >= 0) {
            return f;
        }
    }
    return -1;
}

int Screen::findTop(std::uint32_t id) const {
    for (auto r = roots_.rbegin(); r != roots_.rend(); ++r) {
        if (windows_[static_cast<std::size_t>(*r)].id == id) {
            return *r;
        }
    }
    return -1;
}

int Screen::findShown(int root, std::uint32_t id) const {
    if (root < 0 || !windows_[static_cast<std::size_t>(root)].visible) {
        return -1;
    }
    if (windows_[static_cast<std::size_t>(root)].id == id) {
        return root;
    }
    for (const int c : windows_[static_cast<std::size_t>(root)].children) {
        if (const int f = findShown(c, id); f >= 0) {
            return f;
        }
    }
    return -1;
}

void Screen::setChecked(int window, bool checked) {
    if (window >= 0) {
        windows_[static_cast<std::size_t>(window)].checked = checked;
    }
}

bool Screen::checked(int window) const {
    return window >= 0 && windows_[static_cast<std::size_t>(window)].checked;
}

void Screen::setButtonGroup(int window, int group) {
    if (window >= 0 && static_cast<std::size_t>(window) < windows_.size()) {
        windows_[static_cast<std::size_t>(window)].group = group;
    }
}

bool Screen::sameButton(int window, int other) const {
    if (window < 0 || other < 0 || static_cast<std::size_t>(window) >= windows_.size() || static_cast<std::size_t>(other) >= windows_.size()) {
        return false;
    }
    const int group = windows_[static_cast<std::size_t>(window)].group;
    return window == other || (group >= 0 && group == windows_[static_cast<std::size_t>(other)].group);
}

void Screen::remove(int window) {
    // A handle removed before stays free, or two later windows would share its slot.
    if (window < 0 || std::find(freeWindows_.begin(), freeWindows_.end(), window) != freeWindows_.end()) {
        return;
    }
    // The windows inside first (each takes itself out of this one's children).
    for (const int child : std::vector<int>(windows_[static_cast<std::size_t>(window)].children)) {
        remove(child);
    }
    endDialog(window);
    Window& w = windows_[static_cast<std::size_t>(window)];
    release(w.textImage);
    release(w.tipImage);
    if (w.ownImage) {
        release(w.image);
    }
    std::vector<int>& siblings = w.parent >= 0 ? windows_[static_cast<std::size_t>(w.parent)].children : roots_;
    siblings.erase(std::remove(siblings.begin(), siblings.end(), window), siblings.end());
    for (int* held : {&pressed_, &rightPressed_, &modal_, &hover_, &tipPopup_, &fadingTip_.window}) {
        if (*held == window) {
            *held = -1;
        }
    }
    w = Window{};
    w.visible = false;
    freeWindows_.push_back(window);
}

void Screen::takeMouse(int window) {
    if (window >= 0) {
        windows_[static_cast<std::size_t>(window)].ignoresMouse = false;
    }
}

void Screen::setPassive(int window) {
    if (window >= 0) {
        windows_[static_cast<std::size_t>(window)].passive = true;
        for (const int c : windows_[static_cast<std::size_t>(window)].children) {
            setPassive(c);
        }
    }
}

void Screen::setVisible(int window, bool visible) {
    if (window >= 0) {
        windows_[static_cast<std::size_t>(window)].visible = visible;
    }
}

bool Screen::visible(int window) const {
    return window >= 0 && windows_[static_cast<std::size_t>(window)].visible;
}

void Screen::setTakesMouse(int window, bool takes) {
    if (window >= 0) {
        windows_[static_cast<std::size_t>(window)].mouseOff = !takes;
    }
}

void Screen::setEnabled(int window, bool enabled) {
    if (window < 0) {
        return;
    }
    // Only a change counts, so setting it every frame leaves a button's hover and pressed looks alone.
    ButtonState& state = windows_[static_cast<std::size_t>(window)].state;
    if (enabled == (state == ButtonState::Disabled)) {
        state = enabled ? ButtonState::Normal : ButtonState::Disabled;
    }
}

bool Screen::inside(int window, int root) const {
    for (int i = window; i >= 0; i = windows_[static_cast<std::size_t>(i)].parent) {
        if (i == root) {
            return true;
        }
    }
    return false;
}

void Screen::setText(int window, const std::string& text) {
    if (window >= 0 && windows_[static_cast<std::size_t>(window)].text != text) {
        windows_[static_cast<std::size_t>(window)].text = text;
        layoutText(window);
    }
}

void Screen::setSelection(int window, std::size_t begin, std::size_t end) {
    if (window >= 0) {
        Window& w = windows_[static_cast<std::size_t>(window)];
        w.selectionBegin = std::min(begin, end);
        w.selectionEnd = std::max(begin, end);
    }
}

void Screen::setSelectionColors(int window, const std::array<float, 4>& highlight, const std::array<float, 4>& text) {
    if (window >= 0) {
        Window& w = windows_[static_cast<std::size_t>(window)];
        w.highlightColor = highlight;
        w.selectedTextColor = text;
    }
}

void Screen::setCaret(int window, std::optional<std::size_t> at) {
    if (window >= 0) {
        Window& w = windows_[static_cast<std::size_t>(window)];
        w.caret = at;
        if (!at) {
            w.caretFlipMs = 0;
        }
    }
}

void Screen::blinkCaret(std::uint64_t ms) {
    constexpr std::uint64_t kHalf = 500;
    for (Window& w : windows_) {
        if (!w.caret) {
            continue;
        }
        if (w.caretFlipMs == 0) {
            w.caretFlipMs = ms + kHalf;
        } else if (ms >= w.caretFlipMs) {
            const std::uint64_t flips = (ms - w.caretFlipMs) / kHalf + 1;
            w.caretShown = w.caretShown != (flips % 2 == 1);
            w.caretFlipMs += flips * kHalf;
        }
    }
}

void Screen::showCaret(int window) {
    if (window >= 0) {
        windows_[static_cast<std::size_t>(window)].caretShown = true;
    }
}

std::size_t Screen::textIndexAt(int window, int x) {
    if (window < 0) {
        return 0;
    }
    const Window& w = windows_[static_cast<std::size_t>(window)];
    const FontStyle& style = fonts_.style(w.font);
    const int local = x - origin(window)[0] - w.gutters[0];
    // The boundary whose left part is nearest in width to the click.
    std::size_t best = 0;
    int bestDistance = std::abs(local);
    for (std::size_t i = 1; i <= w.text.size(); ++i) {
        if (i < w.text.size() && (static_cast<unsigned char>(w.text[i]) & 0xC0) == 0x80) {
            continue;
        }
        const int distance = std::abs(fonts_.width(style, w.text.substr(0, i)) - local);
        if (distance < bestDistance) {
            best = i;
            bestDistance = distance;
        }
    }
    return best;
}

int Screen::lineCount(int window) const {
    return window < 0 ? 0 : static_cast<int>(windows_[static_cast<std::size_t>(window)].lineStarts.size());
}

int Screen::lineHeight(int window) const {
    return window < 0 ? 0 : windows_[static_cast<std::size_t>(window)].lineHeight;
}

int Screen::visibleLines(int window) const {
    if (window < 0) {
        return 1;
    }
    const Window& w = windows_[static_cast<std::size_t>(window)];
    return std::max(1, (w.h - w.gutters[1] - w.gutters[3]) / std::max(1, w.lineHeight));
}

std::vector<std::size_t> Screen::lineStarts(int window) const {
    return window < 0 ? std::vector<std::size_t>{} : windows_[static_cast<std::size_t>(window)].lineStarts;
}

void Screen::setTopLine(int window, int line) {
    if (window >= 0) {
        Window& w = windows_[static_cast<std::size_t>(window)];
        const int top = std::clamp(line, 0, std::max(0, static_cast<int>(w.lineStarts.size()) - 1));
        if (top != w.topLine) {
            w.topLine = top;
            layoutText(window);
        }
    }
}

int Screen::topLine(int window) const {
    return window < 0 ? 0 : windows_[static_cast<std::size_t>(window)].topLine;
}

std::size_t Screen::textIndexAt(int window, int x, int y) {
    if (window < 0) {
        return 0;
    }
    const Window& w = windows_[static_cast<std::size_t>(window)];
    if (w.lineStarts.empty() || w.lineHeight <= 0) {
        return textIndexAt(window, x);
    }
    // A point above the text is the start of the top line shown.
    const int local = y - origin(window)[1] - w.gutters[1];
    const int line = std::clamp(w.topLine + std::max(0, local) / w.lineHeight, 0, static_cast<int>(w.lineStarts.size()) - 1);
    const std::size_t begin = w.lineStarts[static_cast<std::size_t>(line)];
    const std::size_t end = static_cast<std::size_t>(line) + 1 < w.lineStarts.size() ? w.lineStarts[static_cast<std::size_t>(line) + 1] : w.text.size();
    const FontStyle& style = fonts_.style(w.font);
    const int across = local < 0 ? 0 : x - origin(window)[0] - w.gutters[0];
    // The boundary on that line whose left part is nearest in width to the click. A line that
    // wrapped ends before the space it broke at.
    std::size_t last = end;
    while (last > begin && (w.text[last - 1] == ' ' || w.text[last - 1] == '\n') && end != w.text.size()) {
        --last;
    }
    // A word cut in two has no space there, and the place after its last letter belongs to the next line.
    if (last == end && end != w.text.size() && last > begin) {
        do {
            --last;
        } while (last > begin && (static_cast<unsigned char>(w.text[last]) & 0xC0) == 0x80);
    }
    std::size_t best = begin;
    int bestDistance = std::abs(across);
    for (std::size_t i = begin + 1; i <= last; ++i) {
        if (i < w.text.size() && (static_cast<unsigned char>(w.text[i]) & 0xC0) == 0x80) {
            continue;
        }
        const int distance = std::abs(fonts_.width(style, w.text.substr(begin, i - begin)) - across);
        if (distance < bestDistance) {
            best = i;
            bestDistance = distance;
        }
    }
    return best;
}

void Screen::setImage(int window, tga::Pixels pixels, bool moving) {
    if (window < 0) {
        return;
    }
    Window& w = windows_[static_cast<std::size_t>(window)];
    // A picture already as detailed as the enlarged window needs no smoothing.
    const bool detailed = static_cast<float>(pixels.width) >= static_cast<float>(w.w) * textSharpness_ &&
                          static_cast<float>(pixels.height) >= static_cast<float>(w.h) * textSharpness_;
    const bool smooth = !moving && !detailed && textSharpness_ > 1;
    tga::Pixels kept = smooth ? pixels : tga::Pixels{};
    if (w.ownImage) {
        replaceTexture(w.image, std::move(pixels));
    } else {
        w.image = texture(std::move(pixels));
        w.ownImage = true;
    }
    w.imageRect = {};
    w.edge = false;
    w.edgeMargin = 0;
    w.moving = moving;
    if (!smooth) {
        stills_.erase(w.image);
    } else {
        stills_[w.image] = {textureVersion_[static_cast<std::size_t>(w.image)], std::chrono::steady_clock::now(), std::move(kept)};
    }
}

void Screen::setOpacity(int window, float opacity) {
    if (window >= 0 && static_cast<std::size_t>(window) < windows_.size()) {
        windows_[static_cast<std::size_t>(window)].opacity = std::clamp(opacity, 0.0f, 1.0f);
    }
}

void Screen::setImageMargin(int window, int margin) {
    if (window < 0 || static_cast<std::size_t>(window) >= windows_.size()) {
        return;
    }
    Window& w = windows_[static_cast<std::size_t>(window)];
    w.edge = margin > 0;
    w.edgeMargin = std::max(0, margin);
}

void Screen::setCovers(int window, bool covers) {
    if (window >= 0 && static_cast<std::size_t>(window) < windows_.size()) {
        windows_[static_cast<std::size_t>(window)].covers = covers;
    }
}

void Screen::setSecondView(int window, bool on) {
    if (window >= 0 && static_cast<std::size_t>(window) < windows_.size()) {
        windows_[static_cast<std::size_t>(window)].secondView = on;
    }
}

void Screen::setSeeThrough(int window, bool seeThrough) {
    if (window >= 0 && static_cast<std::size_t>(window) < windows_.size()) {
        windows_[static_cast<std::size_t>(window)].seeThrough = seeThrough;
    }
}

void Screen::setTiled(int window, bool tiled) {
    if (window >= 0 && static_cast<std::size_t>(window) < windows_.size()) {
        windows_[static_cast<std::size_t>(window)].tiled = tiled;
    }
}

void Screen::setImagePart(int window, const std::array<int, 4>& part) {
    if (window < 0 || static_cast<std::size_t>(window) >= windows_.size()) {
        return;
    }
    windows_[static_cast<std::size_t>(window)].part = part;
}

void Screen::setImageColor(int window, const std::array<float, 4>& color) {
    if (window >= 0 && static_cast<std::size_t>(window) < windows_.size()) {
        windows_[static_cast<std::size_t>(window)].imageColor = color;
    }
}

std::vector<int> Screen::takeChangedTextures() {
    takeSmoothed();
    std::vector<int> out;
    out.swap(changed_);
    // Pictures freed since they changed have nothing left to draw.
    out.erase(std::remove_if(out.begin(), out.end(), [&](int t) { return textures_[static_cast<std::size_t>(t)].width == 0; }), out.end());
    return out;
}

void Screen::move(int window, int x, int y) {
    if (window >= 0) {
        windows_[static_cast<std::size_t>(window)].x = x;
        windows_[static_cast<std::size_t>(window)].y = y;
    }
}

std::vector<Screen::Place> Screen::places() const {
    std::vector<Place> out;
    for (const int r : roots_) {
        const Window& w = windows_[static_cast<std::size_t>(r)];
        out.push_back({r, w.x, w.y, w.w, w.h});
    }
    return out;
}

void Screen::refit(const std::vector<Place>& before, std::array<int, 2> was) {
    const auto along = [](int at, int length, int old, int now) {
        const int far = old - at - length;
        if (std::abs(at - far) <= 1) {
            at = (now - length) / 2;
        } else if (far < at) {
            at = now - length - far;
        }
        return at;
    };
    for (const Place& p : before) {
        if (std::find(roots_.begin(), roots_.end(), p.window) == roots_.end()) {
            continue;
        }
        Window& w = windows_[static_cast<std::size_t>(p.window)];
        if (w.x != p.x || w.y != p.y || w.w != p.w || w.h != p.h) {
            continue;
        }
        if (p.x == 0 && p.y == 0 && p.w == was[0] && p.h == was[1]) {
            for (const int child : w.children) {
                windows_[static_cast<std::size_t>(child)].x += (size_[0] - was[0]) / 2;
                windows_[static_cast<std::size_t>(child)].y += (size_[1] - was[1]) / 2;
            }
            resize(p.window, size_[0], size_[1]);
            continue;
        }
        // Windows outside the screen are there on purpose.
        if (p.x < 0 || p.y < 0 || p.x + p.w > was[0] || p.y + p.h > was[1]) {
            continue;
        }
        w.x = std::max(0, std::min(along(p.x, p.w, was[0], size_[0]), size_[0] - p.w));
        w.y = std::max(0, std::min(along(p.y, p.h, was[1], size_[1]), size_[1] - p.h));
    }
}

void Screen::resize(int window, int w, int h) {
    if (window >= 0) {
        Window& target = windows_[static_cast<std::size_t>(window)];
        const bool widthChanged = target.w != w;
        target.w = w;
        target.h = h;
        if (widthChanged && (target.wrapped || target.kind == Kind::Text)) {
            layoutText(window);
        }
    }
}

void Screen::raise(int window) {
    const auto at = std::find(roots_.begin(), roots_.end(), window);
    if (at != roots_.end()) {
        roots_.erase(at);
        roots_.push_back(window);
    }
}

void Screen::placeUnder(int window, int sibling) {
    if (window < 0 || sibling < 0 || window == sibling || parent(window) < 0 || parent(window) != parent(sibling)) {
        return;
    }
    auto& list = windows_[static_cast<std::size_t>(parent(window))].children;
    std::erase(list, window);
    list.insert(std::find(list.begin(), list.end(), sibling), window);
}

void Screen::detach(int window, int under) {
    if (window < 0 || static_cast<std::size_t>(window) >= windows_.size()) {
        return;
    }
    Window& w = windows_[static_cast<std::size_t>(window)];
    if (w.parent >= 0) {
        const auto at = origin(window);
        std::erase(windows_[static_cast<std::size_t>(w.parent)].children, window);
        w.parent = -1;
        w.x = at[0];
        w.y = at[1];
    } else {
        std::erase(roots_, window);
    }
    roots_.insert(std::find(roots_.begin(), roots_.end(), under), window);
}

void Screen::setWrapped(int window, bool wrapped) {
    if (window >= 0 && windows_[static_cast<std::size_t>(window)].wrapped != wrapped) {
        windows_[static_cast<std::size_t>(window)].wrapped = wrapped;
        layoutText(window);
    }
}

int Screen::textHeight(int window) const {
    if (window < 0) {
        return 0;
    }
    const int image = windows_[static_cast<std::size_t>(window)].textImage;
    const Window& w = windows_[static_cast<std::size_t>(window)];
    if (w.text.empty()) {
        return 0;
    }
    if (!w.lineWidths.empty()) {
        return static_cast<int>(w.lineWidths.size()) * w.lineStep;
    }
    return image >= 0 && !w.text.empty() ? static_cast<int>(textures_[static_cast<std::size_t>(image)].height) : 0;
}

int Screen::textLineStep(int window) const {
    if (window < 0) {
        return 0;
    }
    const Window& w = windows_[static_cast<std::size_t>(window)];
    return !w.lineWidths.empty() ? w.lineStep : textHeight(window);
}

std::vector<std::size_t> Screen::wrappedLineStarts(int window) {
    if (window < 0) {
        return {};
    }
    const Window& w = windows_[static_cast<std::size_t>(window)];
    return w.wrapped ? wrapStarts(w, fonts_.style(w.font)) : std::vector<std::size_t>{0};
}

void Screen::fitHeightToText(int window) {
    if (window < 0) {
        return;
    }
    const Window& w = windows_[static_cast<std::size_t>(window)];
    resize(window, w.w, textHeight(window) + 2 * w.gutters[1]);
}

void Screen::fitToText(int window) {
    if (window < 0) {
        return;
    }
    const Window& w = windows_[static_cast<std::size_t>(window)];
    // The width first, as the height follows the lines it breaks.
    const int width = textWidth(window) + 2 * w.gutters[0];
    resize(window, width, w.h);
    resize(window, width, textHeight(window) + 2 * w.gutters[1]);
}

void Screen::fitToCaption(int window) {
    if (window < 0) {
        return;
    }
    const Window& w = windows_[static_cast<std::size_t>(window)];
    const int width = w.captionLine && !w.text.empty() ? w.captionWidth : textWidth(window);
    const int height = w.captionLine ? w.captionLine->height + w.gutters[1] + w.gutters[3] : w.h;
    resize(window, width + w.gutters[0] + w.gutters[2], height);
}

int Screen::textWidth(int window) {
    if (window < 0) {
        return 0;
    }
    const Window& w = windows_[static_cast<std::size_t>(window)];
    return fonts_.width(fonts_.style(w.font), w.text);
}

int Screen::textWidth(int window, const std::string& text) {
    return window < 0 ? 0 : fonts_.width(fonts_.style(windows_[static_cast<std::size_t>(window)].font), text);
}

namespace {

// In bytes, 1 for a broken byte.
std::size_t charLength(unsigned char lead) {
    return lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
}

} // namespace

void Screen::fitText(int window, const std::string& ellipsis) {
    if (window < 0) {
        return;
    }
    const Window& w = windows_[static_cast<std::size_t>(window)];
    const std::string text = w.text;
    const FontStyle& style = fonts_.style(w.font);
    const auto game = fonts_.gameLine(style);
    const int line = std::max(1, game ? game->height + style.lineSpacing : fonts_.lineHeight(style));
    const int boxWidth = w.w, boxHeight = w.h;
    const auto width = [&](std::string_view s) { return fonts_.width(style, std::string(s)); };
    const auto charsThatFit = [&](std::string_view s, int room) {
        std::size_t n = 0;
        while (n < s.size()) {
            const std::size_t next = std::min(s.size(), n + charLength(static_cast<unsigned char>(s[n])));
            if (width(s.substr(0, next)) > room) {
                break;
            }
            n = next;
        }
        return n;
    };

    const bool newline = text.find_first_of("\n\r") != std::string::npos;
    const int full = newline ? 1 : width(text);
    if (!newline && full < boxWidth) {
        return;
    }
    const auto wraps = [&](int room, int lines) {
        const std::vector<std::size_t> starts = breakLines(text, style, room);
        if (static_cast<int>(starts.size()) > lines) {
            return false;
        }
        for (std::size_t i = 0; i < starts.size(); ++i) {
            const std::size_t end = i + 1 < starts.size() ? starts[i + 1] : text.size();
            if (width(withoutTrailingSpaces(std::string_view(text).substr(starts[i], end - starts[i]))) > room) {
                return false;
            }
        }
        return true;
    };
    // The narrowest width from 20 to 4000 the text wraps into `lines` at, found by halving, 0 for none.
    const auto narrowest = [&](int lines) {
        int low = 20, high = 4000;
        while (low <= high) {
            const int middle = (low + high) / 2;
            if (!wraps(middle, lines)) {
                low = middle + 1;
            } else {
                if (low == high) {
                    return low;
                }
                high = middle;
            }
        }
        return 0;
    };
    // A box shorter than a line counts as one line.
    const int mostLines = std::max(boxHeight, line) / line;
    for (int lines = full / std::max(1, boxWidth) + 1; lines <= mostLines; ++lines) {
        const int needed = narrowest(lines);
        if (needed != 0 && needed < boxWidth) {
            return;
        }
    }

    // Each line takes what wraps into the box less 8 pixels. The last is cut again to the box less
    // four ellipses, and the ellipsis is added after it even when it ends one already.
    const int ellipsisWidth = width(ellipsis);
    std::string out;
    std::size_t at = 0;
    for (int left = boxHeight / line; at < text.size() && left > 0; --left) {
        const std::string_view rest = std::string_view(text).substr(at);
        const int room = boxWidth - 8;
        const std::vector<std::size_t> starts = breakLines(std::string(rest), style, room);
        std::size_t taken = starts.size() > 1 ? starts[1] : rest.size();
        if (width(withoutTrailingSpaces(rest.substr(0, taken))) > room) {
            taken = 0;
            while (taken < rest.size()) {
                const std::size_t next = std::min(rest.size(), taken + charLength(static_cast<unsigned char>(rest[taken])));
                if (width(rest.substr(0, next)) >= room) {
                    break;
                }
                taken = next;
            }
            taken = std::max(taken, std::min(rest.size(), charLength(static_cast<unsigned char>(rest[0]))));
        }
        if (taken == 0) {
            break;
        }
        std::string piece(rest.substr(0, taken));
        if (left == 1) {
            const int lastRoom = boxWidth - 4 * ellipsisWidth;
            if (charsThatFit(piece, lastRoom) < piece.size()) {
                if (ellipsisWidth < lastRoom) {
                    piece.resize(charsThatFit(piece, lastRoom - ellipsisWidth));
                    while (!piece.empty() && piece.back() == ' ') {
                        piece.pop_back();
                    }
                    piece += ellipsis;
                } else {
                    piece.clear();
                }
            }
        }
        out += piece;
        if (left == 1 && taken < rest.size()) {
            break;
        }
        at += taken;
    }
    out += ellipsis;
    setText(window, out);
}

std::array<int, 2> Screen::textSize(const std::string& font, const std::string& text) {
    const FontStyle& style = fonts_.style(font);
    return {fonts_.width(style, text), fonts_.lineHeight(style)};
}

std::vector<std::string> Screen::wrapText(const std::string& font, const std::string& text, int width) {
    return wrapAt(text, fonts_.style(font), width);
}

void Screen::setTextColor(int window, const std::array<float, 4>& color) {
    if (window >= 0) {
        windows_[static_cast<std::size_t>(window)].textColor = color;
    }
}

std::vector<std::string> Screen::childTexts(int window) const {
    std::vector<std::string> out;
    if (window >= 0) {
        for (const int c : windows_[static_cast<std::size_t>(window)].children) {
            out.push_back(windows_[static_cast<std::size_t>(c)].text);
        }
    }
    return out;
}

int Screen::constantOf(const std::vector<std::string>& lines, std::string_view name, int fallback) {
    for (const auto& line : lines) {
        if (line.size() > name.size() && line.compare(0, name.size(), name) == 0 && line[name.size()] == '=') {
            return std::atoi(line.c_str() + name.size() + 1);
        }
    }
    return fallback;
}

std::array<float, 4> Screen::constantColorOf(const std::vector<std::string>& lines, std::string_view name, const std::array<float, 4>& fallback) {
    for (const auto& line : lines) {
        if (line.size() > name.size() && line.compare(0, name.size(), name) == 0 && line[name.size()] == '=') {
            std::array<float, 4> color{0, 0, 0, 1};
            std::size_t at = name.size() + 1;
            for (std::size_t i = 0; i < 3 && at <= line.size(); ++i) {
                color[i] = static_cast<float>(std::atoi(line.c_str() + at) & 0xFF) / 255.0f;
                const std::size_t comma = line.find(',', at);
                at = comma == std::string::npos ? line.size() + 1 : comma + 1;
            }
            return color;
        }
    }
    return fallback;
}

bool Screen::isGrid(int window) const {
    return window >= 0 && windows_[static_cast<std::size_t>(window)].grid;
}

int Screen::x(int window) const {
    return window >= 0 ? windows_[static_cast<std::size_t>(window)].x : 0;
}

int Screen::y(int window) const {
    return window >= 0 ? windows_[static_cast<std::size_t>(window)].y : 0;
}

// A missing window (-1, as a missing or modded script gives) has no text and no children.
const std::string& Screen::text(int window) const {
    static const std::string none;
    return window >= 0 ? windows_[static_cast<std::size_t>(window)].text : none;
}

std::uint32_t Screen::clickSound(int window) const {
    return window >= 0 ? windows_[static_cast<std::size_t>(window)].clickSound : 0;
}

std::uint32_t Screen::releaseSound(int window) const {
    return window >= 0 ? windows_[static_cast<std::size_t>(window)].releaseSound : 0;
}

const std::vector<int>& Screen::children(int window) const {
    static const std::vector<int> none;
    return window >= 0 ? windows_[static_cast<std::size_t>(window)].children : none;
}

int Screen::width(int window) const {
    return window >= 0 ? windows_[static_cast<std::size_t>(window)].w : 0;
}

int Screen::height(int window) const {
    return window >= 0 ? windows_[static_cast<std::size_t>(window)].h : 0;
}

std::array<int, 2> Screen::origin(int window) const {
    std::array<int, 2> at{0, 0};
    for (int i = window; i >= 0; i = windows_[static_cast<std::size_t>(i)].parent) {
        at[0] += windows_[static_cast<std::size_t>(i)].x;
        at[1] += windows_[static_cast<std::size_t>(i)].y;
    }
    return at;
}

bool Screen::shown(int window) const {
    for (int i = window; i >= 0; i = windows_[static_cast<std::size_t>(i)].parent) {
        if (!windows_[static_cast<std::size_t>(i)].visible) {
            return false;
        }
    }
    return true;
}

std::array<int, 2> Screen::imageSize(int window) const {
    if (window < 0 || windows_[static_cast<std::size_t>(window)].image < 0) {
        return {0, 0};
    }
    const auto& image = textures_[static_cast<std::size_t>(windows_[static_cast<std::size_t>(window)].image)];
    return {static_cast<int>(image.width), static_cast<int>(image.height)};
}

std::uint32_t Screen::id(int window) const {
    return window >= 0 ? windows_[static_cast<std::size_t>(window)].id : 0;
}

int Screen::parent(int window) const {
    return window >= 0 ? windows_[static_cast<std::size_t>(window)].parent : -1;
}

std::string Screen::tip(int window) const {
    return window >= 0 ? windows_[static_cast<std::size_t>(window)].tip : std::string();
}

void Screen::setTip(int window, const std::string& text) {
    if (window >= 0 && windows_[static_cast<std::size_t>(window)].tip != text) {
        windows_[static_cast<std::size_t>(window)].tip = text;
        release(windows_[static_cast<std::size_t>(window)].tipImage);
        windows_[static_cast<std::size_t>(window)].tipImage = -1;
        // A tip already showing is drawn again with the new text at once.
        if (window == hover_) {
            showTip(window);
        }
    }
}

void Screen::setSpotTip(const std::string& text, std::uint32_t picture) {
    if (text == spotTip_.text && picture == spotTip_.pictureId) {
        return;
    }
    release(spotTip_.image);
    spotTip_.image = -1;
    spotTip_.text = text;
    spotTip_.pictureId = picture;
    spotTip_.picture = -1;
    if (text.empty()) {
        return;
    }
    if (picture != 0) {
        constexpr std::uint32_t kPictures = 0x499DB772;
        spotTip_.picture = uiImage(kPictures, picture, true);
    }
    spotTip_.image = tipTextImage(text, spotTip_.width, spotTip_.height, spotTip_.above);
}

int Screen::tipTextImage(const std::string& text, int& width, int& height, int& above) {
    // Each line's baseline is the font's ascent, as the game's font engine measures it, below the
    // line's top, and the lines are a line height apart.
    const FontStyle& style = fonts_.style("Default");
    const std::vector<std::string> lines = tipLines(text, style, width);
    const auto game = fonts_.gameLine(style);
    const int ascent = game ? game->ascent : fonts_.ascent(style), advance = fonts_.lineHeight(style);
    std::vector<PlacedLine> placed;
    for (std::size_t k = 0; k < lines.size(); ++k) {
        placed.push_back({fonts_.draw(style, lines[k], textSharpness_), ascent + static_cast<int>(k) * advance});
    }
    height = static_cast<int>(lines.size()) * advance;
    tga::Pixels sharp;
    tga::Pixels stacked = stackLines(placed, above, textSharpness_, sharp);
    return texture(std::move(stacked), std::move(sharp));
}

void Screen::setWorldTip(const std::string& text) {
    if (text == worldTip_.text) {
        return;
    }
    release(worldTip_.textImage);
    release(worldTip_.image);
    worldTip_.textImage = worldTip_.image = -1;
    worldTip_.text = text;
    if (text.empty()) {
        return;
    }
    if (!worldTipCells_) {
        constexpr std::uint32_t kPictures = 0x499DB772, kCells = 0x14416191;
        worldTipCells_ = data_.image(kPictures, kCells).value_or(tga::Pixels{});
    }
    worldTip_.textImage = tipTextImage(text, worldTip_.textWidth, worldTip_.textHeight, worldTip_.above);
    worldTip_.layout = {};
    layWorldTip();
}

void Screen::moveWorldTip(int x, int y) {
    worldTip_.at = {x, y};
    layWorldTip();
}

void Screen::layWorldTip() {
    if (worldTip_.textImage < 0 || !worldTipCells_ || worldTipCells_->width < 5 || size_[0] <= 0 || size_[1] <= 0) {
        return;
    }
    // The box stays 8 pixels inside the screen's top and left edges and 16 inside the others.
    const std::array<int, 4> bounds{8, 8, size_[0] - 16, size_[1] - 16};
    const WorldTipLayout next = layoutWorldTip(worldTip_.at[0], worldTip_.at[1], worldTip_.textWidth, worldTip_.textHeight, bounds,
                                               static_cast<int>(worldTipCells_->width) / 5);
    // The picture is drawn again only when the window's shape changes, not as it moves.
    auto shape = [](const WorldTipLayout& l) {
        const int x = l.window[0], y = l.window[1];
        return std::array<int, 11>{l.side,         l.window[2] - x, l.window[3] - y, l.box[0] - x, l.box[1] - y, l.box[2] - x,
                                   l.box[3] - y,   l.arrow[0] - x,  l.arrow[1] - y,  l.arrow[2] - x, l.arrow[3] - y};
    };
    const bool redraw = worldTip_.image < 0 || shape(next) != shape(worldTip_.layout);
    worldTip_.layout = next;
    if (!redraw) {
        return;
    }
    tga::Pixels drawn = drawWorldTip(*worldTipCells_, next);
    if (worldTip_.image >= 0) {
        replaceTexture(worldTip_.image, std::move(drawn));
    } else {
        worldTip_.image = texture(std::move(drawn));
    }
}

void Screen::emitTip(int x, int y, int w, int h, int image, int baseline, int baselineY, std::vector<Quad>& out, int indent) const {
    const auto& text = textures_[static_cast<std::size_t>(image)];
    const float l = static_cast<float>(x), t = static_cast<float>(y);
    const float r = static_cast<float>(x + w - 2), bt = static_cast<float>(y + h - 3);
    auto rect = [&](float x0, float y0, float x1, float y1, std::array<float, 4> c) { out.push_back({x0, y0, x1, y1, 0, 0, 1, 1, white_, c}); };
    const float shadowBelow[3] = {0.4f, 0.2f, 0.07f}, shadowRight[2] = {0.2f, 0.07f};
    for (int k = 0; k < 3; ++k) {
        rect(l + 2, bt + static_cast<float>(k), r + 2, bt + static_cast<float>(k + 1), {0, 0, 0, shadowBelow[k]});
    }
    for (int k = 0; k < 2; ++k) {
        rect(r + static_cast<float>(k), t + 2, r + static_cast<float>(k + 1), bt, {0, 0, 0, shadowRight[k]});
    }
    rect(l + 1, t + 1, r - 1, bt - 1, {236 / 255.f, 210 / 255.f, 140 / 255.f, 212 / 255.f});
    const std::array<float, 4> edge{29 / 255.f, 39 / 255.f, 126 / 255.f, 1};
    rect(l, t, r, t + 1, edge);
    rect(l, bt - 1, r, bt, edge);
    rect(l, t + 1, l + 1, bt - 1, edge);
    rect(r - 1, t + 1, r, bt - 1, edge);
    const float px = l + 12 + static_cast<float>(indent), py = static_cast<float>(baselineY - baseline);
    out.push_back({px, py, px + static_cast<float>(text.width), py + static_cast<float>(text.height), 0, 0, 1, 1, image, {0, 0, 0, 1}});
}

std::vector<std::string> Screen::tipLines(const std::string& text, const FontStyle& style, int& widest) {
    // A line break is a new line, a carriage return or both.
    std::string clean;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                continue;
            }
            clean += '\n';
        } else {
            clean += text[i];
        }
    }
    // The game widens the wrap by 10 pixels until the lines fit in 500 pixels of height. It never
    // measures a wrap wider than 4000 pixels.
    constexpr int kWidth = 240, kStep = 10, kMaxHeight = 500, kMaxWidth = 4000;
    const int advance = std::max(fonts_.lineHeight(style), 1);
    const auto maxLines = static_cast<std::size_t>(std::max(kMaxHeight, advance) / advance);
    std::vector<std::string> lines;
    for (int room = kWidth; room <= kMaxWidth; room += kStep) {
        lines = wrapAt(clean, style, room);
        if (lines.size() <= maxLines) {
            break;
        }
    }
    // Text that fits no wrap would keep the game widening forever. Here it keeps the lines that
    // fit in the height, so a broken tip can't draw thousands of lines.
    if (lines.size() > maxLines) {
        lines.resize(maxLines);
    }
    // A drawn line is 2 pixels wider than the text the game measures.
    widest = 0;
    for (const std::string& line : lines) {
        widest = std::max(widest, fonts_.width(style, line) - 2);
    }
    return lines;
}

void Screen::drawTip(Window& b) {
    if (b.tip.empty() || b.tipImage >= 0) {
        return;
    }
    // The title (HoverTipTitle) and the body (style 0xA85F1A83) are each wrapped on their own, the
    // body 4 pixels under the title. The title's width counts 4 more than measured.
    const TipText tip = splitTip(b.tip);
    const FontStyle& titleStyle = fonts_.style("HoverTipTitle");
    const FontStyle& bodyStyle = fonts_.style("0xa85f1a83");
    int titleWidth = 0, bodyWidth = 0;
    const std::vector<std::string> titleLines = tipLines(tip.title, titleStyle, titleWidth);
    const std::vector<std::string> bodyLines = tipLines(tip.body, bodyStyle, bodyWidth);
    const int titleAdvance = fonts_.lineHeight(titleStyle), bodyAdvance = fonts_.lineHeight(bodyStyle);
    const int titleHeight = static_cast<int>(titleLines.size()) * titleAdvance;
    // The gap only comes between a title and a body: a tip of one line is 24 pixels high in the game.
    const int bodyTop = titleHeight + (titleHeight > 0 && !bodyLines.empty() ? 4 : 0);
    // A title's first baseline is 9 below the text area's top. The body's sits as much lower as
    // its font's ascent is larger.
    constexpr int kTitleBaseline = 9;
    const int bodyBaseline = kTitleBaseline + fonts_.ascent(bodyStyle) - fonts_.ascent(titleStyle);
    std::vector<PlacedLine> placed;
    for (std::size_t k = 0; k < titleLines.size(); ++k) {
        placed.push_back({fonts_.draw(titleStyle, titleLines[k], textSharpness_), kTitleBaseline + static_cast<int>(k) * titleAdvance});
    }
    for (std::size_t k = 0; k < bodyLines.size(); ++k) {
        placed.push_back({fonts_.draw(bodyStyle, bodyLines[k], textSharpness_), bodyTop + bodyBaseline + static_cast<int>(k) * bodyAdvance});
    }
    int above = 0;
    tga::Pixels sharp;
    tga::Pixels image = stackLines(placed, above, textSharpness_, sharp);
    b.tipTop = above;
    b.tipWidth = std::max(titleLines.empty() ? 0 : titleWidth + 4, bodyWidth);
    b.tipHeight = bodyTop + static_cast<int>(bodyLines.size()) * bodyAdvance;
    b.tipImage = texture(std::move(image), std::move(sharp));
}

tga::Pixels Screen::stackLines(const std::vector<PlacedLine>& placed, int& above, float sharpness, tga::Pixels& sharp) {
    // One image holding every line. A glyph may reach above the text area, so the image starts
    // that much higher.
    above = 0;
    int bottom = 0;
    std::uint32_t width = 0;
    for (const PlacedLine& l : placed) {
        above = std::max(above, l.text.baseline - l.baseline);
        bottom = std::max(bottom, l.baseline - l.text.baseline + static_cast<int>(l.text.pixels.height));
        width = std::max(width, l.text.pixels.width);
    }
    tga::Pixels image;
    image.width = width;
    // A broken tip of thousands of lines is cut at the largest text image, so it can't take all memory.
    image.height = static_cast<std::uint32_t>(std::clamp(above + bottom, 0, kMaxTextImage));
    image.rgba.assign(static_cast<std::size_t>(image.width) * image.height * 4, 0);
    for (const PlacedLine& l : placed) {
        const tga::Pixels& p = l.text.pixels;
        const int top = above + l.baseline - l.text.baseline;
        for (std::uint32_t y = 0; y < p.height; ++y) {
            const auto row = static_cast<std::size_t>(top) + y;
            if (row >= image.height) {
                break;
            }
            // A line's image reaches into the line above it, so it must not clear that line's descenders.
            for (std::uint32_t x = 0; x < p.width; ++x) {
                const auto from = p.rgba.begin() + static_cast<std::ptrdiff_t>((y * p.width + x) * 4);
                const auto to = image.rgba.begin() + static_cast<std::ptrdiff_t>((row * image.width + x) * 4);
                if (from[3] > to[3]) {
                    std::copy_n(from, 4, to);
                }
            }
        }
    }
    sharp = {};
    if (sharpness > 1) {
        sharp.width = static_cast<std::uint32_t>(std::min(sharpPixels(static_cast<int>(image.width), sharpness), kMaxTextImage));
        sharp.height = static_cast<std::uint32_t>(std::min(sharpPixels(static_cast<int>(image.height), sharpness), kMaxTextImage));
        sharp.rgba.assign(static_cast<std::size_t>(sharp.width) * sharp.height * 4, 0);
        for (const PlacedLine& l : placed) {
            mergeInto(l.text.sharp, sharp, 0, sharpPixels(above + l.baseline - l.text.baseline, sharpness));
        }
    }
    return image;
}

int Screen::loadTipPopup(const TipText& tip) {
    constexpr std::uint32_t kScripts = 0xA99D8A11;
    constexpr std::uint32_t kTitle = 0xA1, kBody = 0xA2, kExtra = 0xA3, kPicture1 = 0xB4, kPicture2 = 0xB5, kMarker = 0xAAAA;
    const int popup = load(kScripts, tip.popup, 0, 0);
    if (popup < 0) {
        return -1;
    }
    setPassive(popup);
    // A picture that doesn't blend inside the popup's buffer takes the place of what is under it, so
    // the pointer covers the frame's bottom edge where they overlap.
    for (std::size_t i = 0; i < windows_.size(); ++i) {
        Window& w = windows_[i];
        if (!w.blends && w.image >= 0 && w.inBuffer && static_cast<int>(i) != popup && inside(static_cast<int>(i), popup)) {
            w.covers = true;
        }
    }
    // The title and body go in their windows. A body taller than its window makes the popup that
    // much taller, never shorter.
    if (const int title = find(popup, kTitle); title >= 0) {
        setText(title, tip.title);
    }
    const int body = find(popup, kBody);
    if (body >= 0) {
        setText(body, tip.body);
        const Window& w = windows_[static_cast<std::size_t>(body)];
        const int grow = textHeight(body) + w.gutters[1] + w.gutters[3] - w.h;
        if (grow > 0) {
            // What lies below the body and overlaps it sideways moves down with it, and so does the
            // marker wherever it is, so the popup keeps its place on its anchor by its bottom.
            const int left = x(body), right = x(body) + width(body), bottom = y(body) + height(body);
            resize(body, w.w, w.h + grow);
            resize(popup, width(popup), height(popup) + grow);
            for (const int c : std::vector<int>(windows_[static_cast<std::size_t>(popup)].children)) {
                const bool below = y(c) > bottom;
                const bool beside = x(c) + width(c) > left && x(c) < right;
                if (c != body && below && (beside || id(c) == kMarker)) {
                    move(c, x(c), y(c) + grow);
                }
            }
        }
    }
    // The extra text, when there is one, shows under the body.
    if (const int extra = find(popup, kExtra); extra >= 0 && !tip.extra.empty()) {
        setText(extra, tip.extra);
        if (body >= 0) {
            move(extra, x(extra), y(body) + height(body));
        }
        setVisible(extra, true);
    }
    // Each picture the tip names (a UI picture) becomes its window's image.
    constexpr std::uint32_t kUiPictures = 0x499DB772;
    for (const auto& [id, instance] : {std::pair{kPicture1, tip.picture1}, std::pair{kPicture2, tip.picture2}}) {
        const int window = find(popup, id);
        if (window < 0 || instance == 0) {
            continue;
        }
        if (auto picture = data_.image(kUiPictures, instance)) {
            setImage(window, std::move(*picture));
        }
    }
    // The marker window's text names a window and the popup moves so the marker lands on it.
    if (const int marker = find(popup, kMarker); marker >= 0) {
        const std::string& text = windows_[static_cast<std::size_t>(marker)].text;
        const std::size_t colon = text.find(':');
        const auto anchorId = hexNumber(std::string_view(text).substr(0, colon));
        int anchor = -1;
        for (auto r = roots_.rbegin(); anchorId && r != roots_.rend() && anchor < 0; ++r) {
            if (*r != popup) {
                anchor = findShown(*r, *anchorId);
            }
        }
        if (anchor >= 0) {
            const auto to = origin(anchor), from = origin(marker), at = origin(popup);
            move(popup, to[0] - (from[0] - at[0]), to[1] - (from[1] - at[1]));
        }
    }
    return popup;
}

namespace {

// A tip's popup shows 0.4 s after the mouse came to its window. The game turns fade effects on for
// it, so it fades in and out over 0.5 s each way at an even pace, as other popups do.
constexpr double kTipPopupDelay = 0.4, kTipPopupFade = 0.5;

float tipPopupOpacity(double seconds, double since) {
    return static_cast<float>(std::clamp((seconds - since - kTipPopupDelay) / kTipPopupFade, 0.0, 1.0));
}

float fadingOpacity(double seconds, double since, float from) {
    return std::max(0.0f, from - static_cast<float>((seconds - since) / kTipPopupFade));
}

void fadeQuads(std::vector<Quad>& out, std::size_t start, float opacity) {
    for (std::size_t i = start; i < out.size(); ++i) {
        out[i].color[3] *= opacity;
    }
}

} // namespace

void Screen::fadeOutTipPopup(double seconds) {
    if (fadingTip_.window >= 0) {
        remove(fadingTip_.window);
    }
    const float from = tipPopupOpacity(seconds, tipPopupSince_);
    if (from > 0) {
        fadingTip_ = {tipPopup_, seconds, from};
    } else {
        remove(tipPopup_);
    }
    tipPopup_ = -1;
}

void Screen::showTip(int window) {
    if (tipPopup_ >= 0) {
        // The same window's tip drawn again takes the old popup's place at once.
        if (window == tipPopupOwner_) {
            remove(tipPopup_);
            tipPopup_ = -1;
        } else {
            fadeOutTipPopup(hoverSince_);
        }
    }
    if (window < 0) {
        return;
    }
    // The large tip ("L") isn't drawn yet and shows as the drawn box.
    const TipText tip = splitTip(windows_[static_cast<std::size_t>(window)].tip);
    largeTip_ = tip.mode == TipText::Mode::Large;
    if (tip.mode == TipText::Mode::Popup) {
        tipPopup_ = loadTipPopup(tip);
        tipPopupOwner_ = window;
        tipPopupSince_ = hoverSince_;
    }
    if (tipPopup_ < 0) {
        drawTip(windows_[static_cast<std::size_t>(window)]);
    }
}

void Screen::setModal(int window) {
    // A dialog can close after the one it opened over, whose handle is free by then.
    if (window >= 0 && std::find(freeWindows_.begin(), freeWindows_.end(), window) == freeWindows_.end()) {
        Window& w = windows_[static_cast<std::size_t>(window)];
        if (w.modalUse == ModalUse::None) {
            w.modalUse = ModalUse::Dialog;
            queueSound(w.fadeEffects ? "ui_softwindow_open" : "ui_hardwindow_open");
        }
    }
    setModalQuietly(window);
}

void Screen::endDialog(int window) {
    Window& w = windows_[static_cast<std::size_t>(window)];
    if (std::exchange(w.modalUse, ModalUse::None) == ModalUse::Dialog) {
        queueSound(w.fadeEffects ? "ui_softwindow_close" : "ui_hardwindow_close");
    }
}

void Screen::hideDialog(int window) {
    if (window >= 0) {
        endDialog(window);
        setVisible(window, false);
    }
}

void Screen::setModalQuietly(int window) {
    if (window >= 0 && windows_[static_cast<std::size_t>(window)].modalUse == ModalUse::None) {
        windows_[static_cast<std::size_t>(window)].modalUse = ModalUse::Quiet;
    }
    modal_ = window;
    if (modal_ >= 0 && hover_ >= 0 && !inside(hover_, modal_)) {
        hideTip();
    }
}

void Screen::hideTip() {
    hover_ = -1;
    showTip(-1);
}

bool Screen::over(int x, int y) const {
    for (int i = 0; i < static_cast<int>(windows_.size()); ++i) {
        const Window& w = windows_[static_cast<std::size_t>(i)];
        if ((w.kind != Kind::Button && w.image < 0) || w.passive || !shown(i)) {
            continue;
        }
        const auto at = origin(i);
        if (x >= at[0] && y >= at[1] && x < at[0] + w.w && y < at[1] + w.h) {
            return true;
        }
    }
    return false;
}

std::vector<int> Screen::drawOrder() const {
    std::vector<int> order;
    std::vector<int> pending(roots_.rbegin(), roots_.rend());
    while (!pending.empty()) {
        const int i = pending.back();
        pending.pop_back();
        order.push_back(i);
        const auto& children = windows_[static_cast<std::size_t>(i)].children;
        pending.insert(pending.end(), children.rbegin(), children.rend());
    }
    return order;
}

bool Screen::takesMouse(int window) const {
    const Window& w = windows_[static_cast<std::size_t>(window)];
    const bool enabled = w.kind == Kind::Button ? w.state != ButtonState::Disabled : w.enabled;
    return w.visible && enabled && !w.ignoresMouse && !w.passive && !w.mouseOff;
}

bool Screen::holds(int window, int x, int y) const {
    const Window& w = windows_[static_cast<std::size_t>(window)];
    const auto at = origin(window);
    if (x < at[0] || y < at[1] || x >= at[0] + w.w || y >= at[1] + w.h) {
        return false;
    }
    auto overChild = [&](bool ignoring) {
        return std::any_of(w.children.begin(), w.children.end(), [&](int c) { return shownHolds(c, x, y, ignoring); });
    };
    if (w.container && !overChild(true)) {
        return false;
    }
    // Of the two child-only kinds, the generic windows don't count children that ignore the mouse.
    if (w.overChildren && !overChild(w.kind != Kind::Generic)) {
        return false;
    }
    if (w.captionHit && !overCaption(window, x, y)) {
        return false;
    }
    return !w.seeThrough || drawnAt(window, x, y);
}

// The caption's box: placed by the alignment inside the gutters and centred between them, as wide as
// its widest line and as high as the font's line.
bool Screen::overCaption(int window, int x, int y) const {
    const Window& w = windows_[static_cast<std::size_t>(window)];
    // Without a caption the box isn't known, so the whole window counts.
    if (!w.captionLine || w.text.empty()) {
        return true;
    }
    const int width = w.captionWidth, height = w.captionLine->height;
    const int left = w.gutters[0], right = w.w - w.gutters[2];
    int cx = left;
    if (w.hAlign == HAlign::Centre) {
        cx = left + (right - left) / 2 - width / 2;
    } else if (w.hAlign == HAlign::Right) {
        cx = right - width;
    }
    const int cy = w.gutters[1] + (w.h - w.gutters[1] - w.gutters[3] - height) / 2;
    const auto at = origin(window);
    return x >= at[0] + cx && x < at[0] + cx + width && y >= at[1] + cy && y < at[1] + cy + height;
}

bool Screen::shownHolds(int window, int x, int y, bool ignoring) const {
    const Window& w = windows_[static_cast<std::size_t>(window)];
    if (!w.visible || (!ignoring && w.ignoresMouse)) {
        return false;
    }
    return std::any_of(w.children.begin(), w.children.end(), [&](int c) { return shownHolds(c, x, y, ignoring); }) || holds(window, x, y);
}

bool Screen::drawnAt(int window, int x, int y) const {
    std::vector<Quad> quads;
    emit(window, quads);
    const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f;
    return std::any_of(quads.begin(), quads.end(), [&](const Quad& q) {
        if (px < q.x0 || py < q.y0 || px >= q.x1 || py >= q.y1 || q.color[3] <= 0 || q.texture < 0 ||
            static_cast<std::size_t>(q.texture) >= textures_.size()) {
            return false;
        }
        const tga::Pixels& t = textures_[static_cast<std::size_t>(q.texture)];
        if (t.width == 0 || t.height == 0) {
            return false;
        }
        const float u = q.u0 + (px - q.x0) / (q.x1 - q.x0) * (q.u1 - q.u0), v = q.v0 + (py - q.y0) / (q.y1 - q.y0) * (q.v1 - q.v0);
        const auto tx = static_cast<std::size_t>(std::clamp(u * static_cast<float>(t.width), 0.0f, static_cast<float>(t.width - 1)));
        const auto ty = static_cast<std::size_t>(std::clamp(v * static_cast<float>(t.height), 0.0f, static_cast<float>(t.height - 1)));
        const std::size_t at = ty * t.width + tx;
        if (t.rgba.size() == static_cast<std::size_t>(t.width) * t.height * 4) {
            return t.rgba[at * 4 + 3] != 0;
        }
        const auto texture = static_cast<std::size_t>(q.texture);
        return texture < visible_.size() && at < visible_[texture].size() && visible_[texture][at];
    });
}

int Screen::mouseWindowIn(const std::vector<int>& windows, int x, int y) const {
    // The one drawn on top is tried first.
    for (auto it = windows.rbegin(); it != windows.rend(); ++it) {
        if (takesMouse(*it) && holds(*it, x, y)) {
            const int inner = mouseWindowIn(windows_[static_cast<std::size_t>(*it)].children, x, y);
            return inner >= 0 ? inner : *it;
        }
    }
    return -1;
}

int Screen::mouseWindow(int x, int y) const {
    if (modal_ >= 0) {
        return shown(modal_) ? mouseWindowIn({modal_}, x, y) : -1;
    }
    return mouseWindowIn(roots_, x, y);
}

std::optional<int> Screen::buttonAt(int x, int y) const {
    const int window = mouseWindow(x, y);
    return window >= 0 && windows_[static_cast<std::size_t>(window)].kind == Kind::Button ? std::optional<int>(window) : std::nullopt;
}

bool Screen::mouseOff(int window) const {
    for (int i = window; i >= 0; i = windows_[static_cast<std::size_t>(i)].parent) {
        if (windows_[static_cast<std::size_t>(i)].mouseOff) {
            return true;
        }
    }
    return false;
}

int Screen::tipWindowAt(int x, int y, int within) const {
    int over = -1;
    for (const int i : drawOrder()) {
        const Window& w = windows_[static_cast<std::size_t>(i)];
        if (w.tip.empty() || !shown(i) || (modal_ >= 0 && !inside(i, modal_)) || (within >= 0 && !inside(i, within))) {
            continue;
        }
        const auto at = origin(i);
        if (x >= at[0] && y >= at[1] && x < at[0] + w.w && y < at[1] + w.h && (!w.captionHit || overCaption(i, x, y)) && !mouseOff(i)) {
            over = i;
        }
    }
    return over;
}

bool Screen::held(int window) const {
    return window >= 0 && static_cast<std::size_t>(window) < windows_.size() &&
           windows_[static_cast<std::size_t>(window)].state == ButtonState::Pressed;
}

std::optional<int> Screen::click(int x, int y, double seconds) {
    const auto pressed = mouse(x, y, true, seconds);
    const auto released = mouse(x, y, false, seconds);
    return pressed ? pressed : released;
}

std::optional<int> Screen::rightMouse(int x, int y, bool down) {
    const int over = buttonAt(x, y).value_or(-1);
    const int held = std::exchange(rightPressed_, -1);
    if (!down) {
        if (!sameButton(held, over)) {
            return std::nullopt;
        }
        if (onRelease_) {
            onRelease_(over);
        }
    } else {
        if (over < 0 || pressed_ >= 0) {
            return std::nullopt;
        }
        if (onPress_) {
            onPress_(over);
        }
        rightPressed_ = over;
    }
    return windows_[static_cast<std::size_t>(over)].actsOnPress == down ? std::optional(over) : std::nullopt;
}

std::optional<int> Screen::mouse(int x, int y, bool down, double seconds) {
    if (fadingTip_.window >= 0 && fadingOpacity(seconds, fadingTip_.since, fadingTip_.from) == 0) {
        remove(fadingTip_.window);
    }
    const int over = buttonAt(x, y).value_or(-1);
    // Any window can carry a tip (the queue's icons do, and a household thumbnail's portrait under
    // its button). A button with a tip under the mouse comes first. A button without one passes the
    // mouse on only to windows beside it in its parent, so a panel never shows the tip of what it covers.
    const bool buttonTip = over >= 0 && !windows_[static_cast<std::size_t>(over)].tip.empty();
    const int within = over < 0 ? -1 : parent(over) >= 0 ? parent(over) : over;
    const int hovered = buttonTip ? over : tipWindowAt(x, y, within);
    // Moving between a window and one it lies in that carry the same tip, such as an interest's name
    // and the rest of its item, keeps the tip as it is.
    const bool sameTip = hover_ >= 0 && hovered >= 0 && (inside(hovered, hover_) || inside(hover_, hovered)) &&
                         windows_[static_cast<std::size_t>(hovered)].tip == windows_[static_cast<std::size_t>(hover_)].tip;
    if (hovered != hover_ && sameTip) {
        hover_ = hovered;
    } else if (hovered != hover_) {
        hover_ = hovered;
        hoverSince_ = seconds;
        showTip(hovered);
    }
    std::optional<int> clicked;
    if (!down && pressed_ >= 0 && sameButton(pressed_, over)) {
        if (!actedOnPress_) {
            clicked = over;
        }
        if (onRelease_) {
            onRelease_(over);
        }
    }
    if (down && pressed_ < 0) {
        pressed_ = over;
        if (over >= 0 && !mouseDown_ && onPress_) {
            onPress_(over);
        }
        // Only a fresh press acts, not a mouse dragged onto the button.
        // Once one has acted, no other does before the release, even when the first is gone.
        if (!actedOnPress_ && over >= 0 && !mouseDown_ && windows_[static_cast<std::size_t>(over)].actsOnPress) {
            actedOnPress_ = true;
            clicked = over;
        }
    } else if (!down) {
        pressed_ = -1;
        actedOnPress_ = false;
    }
    mouseDown_ = down;
    const int held = pressed_ >= 0 ? pressed_ : rightPressed_;
    for (int i = 0; i < static_cast<int>(windows_.size()); ++i) {
        Window& w = windows_[static_cast<std::size_t>(i)];
        if (w.kind == Kind::Button && w.state != ButtonState::Disabled) {
            const bool isOver = sameButton(i, over);
            w.state = sameButton(i, held) && isOver ? ButtonState::Pressed : isOver && held < 0 ? ButtonState::Hover : ButtonState::Normal;
        }
    }
    return clicked;
}

namespace {

float caretWidth(int lineHeight) { return lineHeight < 24 ? 1.0f : 2.0f; }

} // namespace

void Screen::emit(int index, std::vector<Quad>& out, std::size_t bufferStart) const {
    const Window& w = windows_[static_cast<std::size_t>(index)];
    if (!w.visible) {
        return;
    }
    const auto at = origin(index);
    const float x0 = static_cast<float>(at[0]), y0 = static_cast<float>(at[1]);
    const float x1 = x0 + static_cast<float>(w.w), y1 = y0 + static_cast<float>(w.h);
    // It takes the place of what was drawn before it in the buffer it is drawn into, even when it is
    // buffered itself. That comes first, as cutting can add pieces.
    if (w.covers && bufferStart != kNoBuffer) {
        cutOut(out, bufferStart, x0, y0, x1, y1);
    }
    const std::size_t start = out.size();
    const std::size_t buffer = w.buffered ? start : bufferStart;
    const float caretWide = w.caret ? caretWidth(fonts_.boxLineHeight(fonts_.style(w.font))) : 1.0f;
    if (w.secondView) {
        out.push_back({x0, y0, x1, y1, 0, 0, 1, 1, kSecondViewTexture, {1, 1, 1, 1}});
    } else if (w.background && w.image < 0) {
        out.push_back({x0, y0, x1, y1, 0, 0, 1, 1, -1, *w.background});
    }
    if (w.image >= 0 && w.paint && !w.secondView) {
        const std::size_t first = out.size();
        const auto& img = textures_[static_cast<std::size_t>(w.image)];
        const float iw = static_cast<float>(img.width), ih = static_cast<float>(img.height);
        if (w.kind == Kind::Button && w.radioCheck) {
            // A radio button's picture holds 8 frames, a chosen and an unchosen one for each look,
            // drawn at their own size at the button's left, centred in its height without the gutters,
            // with the caption after them.
            const int pair = kRadioFrame[static_cast<int>(w.state)];
            const int frame = pair * 2 + (w.checked ? 0 : 1);
            const float fw = iw / kRadioFrames;
            const float fy = y0 + static_cast<float>((w.h - static_cast<int>(img.height)) / 2);
            out.push_back({x0, fy, x0 + fw, fy + ih, static_cast<float>(frame) / kRadioFrames, 0,
                           static_cast<float>(frame + 1) / kRadioFrames, 1, w.image});
        } else if (w.kind == Kind::Button) {
            // Holding a toggle button down shows it hovered, unless it has toggle=on (as the Game Tip
            // Encyclopedia's rows do). It looks pressed only while checked, or while held when it acts
            // as one with other buttons, which then all look pressed.
            ButtonState look = w.toggle && !w.holdsChecked && w.group < 0 && w.state == ButtonState::Pressed ? ButtonState::Hover : w.state;
            if (w.checked && look != ButtonState::Disabled) {
                look = ButtonState::Pressed;
            }
            const int frame = kButtonFrame[static_cast<int>(look)];
            const float u0 = static_cast<float>(frame) / 4, u1 = static_cast<float>(frame + 1) / 4;
            // A button wider or narrower than its picture's frame keeps the frame's corners: the
            // frame in thirds, edges and middle stretched. Not an autosize button without a caption,
            // nor a check box or radio button.
            const float fw = iw / 4;
            if ((!w.autosize || w.showCaption) && !w.checkBox && static_cast<float>(w.w) != fw) {
                pushThirds(out, w.image, x0, y0, x1, y1, u0, u1, iw, ih, 0, w.inBuffer);
            } else {
                // Otherwise the frame is drawn at its own size from the button's top left, cut to the
                // button, so a button taller than its picture doesn't stretch it.
                const float dw = std::min(static_cast<float>(w.w), fw), dh = std::min(static_cast<float>(w.h), ih);
                out.push_back({x0, y0, x0 + dw, y0 + dh, u0, 0, u0 + dw / iw, dh / ih, w.image});
            }
        } else if (w.tiled && img.width != 0 && img.height != 0) {
            pushTiles(out, w.image, x0, y0, x1, y1, iw, ih);
        } else if (w.edge && w.edgeMargin == 0) {
            pushEdgeTiled(out, w.image, x0, y0, x1, y1, iw, ih, w.inBuffer, w.imageRect);
        } else if (w.edge) {
            pushThirds(out, w.image, x0, y0, x1, y1, 0, 1, iw, ih, w.edgeMargin, w.inBuffer);
        } else if (w.part[2] > w.part[0] && w.part[3] > w.part[1]) {
            out.push_back({x0, y0, x1, y1, static_cast<float>(w.part[0]) / iw, static_cast<float>(w.part[1]) / ih,
                           static_cast<float>(w.part[2]) / iw, static_cast<float>(w.part[3]) / ih, w.image});
        } else if (w.imageRect[2] > w.imageRect[0]) {
            // Part of the image, such as one icon of the options panels' title strip, drawn at the
            // window's size from the part's top left.
            const float u0 = static_cast<float>(w.imageRect[0]), v0 = static_cast<float>(w.imageRect[1]);
            out.push_back({x0, y0, x1, y1, u0 / iw, v0 / ih, (u0 + static_cast<float>(w.w)) / iw, (v0 + static_cast<float>(w.h)) / ih, w.image});
        } else if (w.kind == Kind::Bitmap && !w.ownImage) {
            // A script's bitmap is drawn at its own size, whatever the window's size.
            out.push_back({x0, y0, x0 + iw, y0 + ih, 0, 0, 1, 1, w.image});
        } else {
            out.push_back({x0, y0, x1, y1, 0, 0, 1, 1, w.image});
        }
        for (std::size_t i = first; i < out.size(); ++i) {
            out[i].color = w.imageColor;
            out[i].moving = w.moving && w.ownImage;
        }
    }
    if (w.textImage >= 0 && !w.text.empty() && !w.lineWidths.empty()) {
        emitLines(w, x0, y0, out);
    } else if (w.textImage >= 0 && !w.text.empty()) {
        const auto& t = textures_[static_cast<std::size_t>(w.textImage)];
        const float tw = static_cast<float>(t.width), th = static_cast<float>(t.height);
        const float gx = static_cast<float>(w.gutters[0]), gy = static_cast<float>(w.gutters[1]), right = x1 - static_cast<float>(w.gutters[2]);
        float tx = x0 + gx;
        if (w.kind == Kind::Button && w.radioCheck && w.image >= 0) {
            tx = x0 + gx + static_cast<float>(textures_[static_cast<std::size_t>(w.image)].width) / kRadioFrames;
        } else if (w.hAlign == HAlign::Centre) {
            tx = std::floor((x0 + x1 - tw) / 2);
        } else if (w.hAlign == HAlign::Right) {
            tx = right - tw;
        }
        float ty = y0 + gy;
        if (w.vAlign == VAlign::Middle) {
            ty = std::floor((y0 + y1 - th) / 2);
        } else if (w.vAlign == VAlign::Bottom) {
            ty = y1 - gy - th;
        }
        // The game centres a button's caption between its top and bottom gutters by the font's
        // line height (rounding toward zero, so it may start above the top gutter), or by its lines
        // with their spacing when wrapped. The baseline is the font's line spacing plus its ascent
        // below that. Only the window cuts it off.
        float top = y0 + gy, bottom = y1 - gy;
        if (w.captionLine) {
            const int height = w.wrapCaption ? w.lineStep * w.lines : w.captionLine->height;
            const int inner = w.h - w.gutters[1] - w.gutters[3];
            // A radio button's caption isn't centred: it starts at the top gutter.
            const int pen = w.radioCheck && w.image >= 0 ? w.gutters[1] : w.gutters[1] + (inner - height) / 2;
            ty = y0 + static_cast<float>(pen + w.firstBaseline - w.baseline);
            top = y0;
            bottom = y1;
        }
        // A text box's lines are cut off at the window's top and bottom, past its gutters, so a
        // descender in the bottom gutter shows. Their sides stop at the side gutters.
        if (w.kind == Kind::TextEdit) {
            top = y0;
            bottom = y1;
            // Its first baseline is the font's line spacing plus its ascent below the top gutter.
            if (w.editBaseline && w.vAlign == VAlign::Top) {
                ty = y0 + gy + static_cast<float>(*w.editBaseline - w.baseline);
            }
        }
        const float shift = w.shiftsCaption && w.state == ButtonState::Pressed ? 1.0f : 0.0f;
        tx += shift;
        ty += shift;
        // Other text is cut off inside the window's gutters.
        const float cx0 = std::max(tx, x0 + gx + shift), cy0 = std::max(ty, top), cx1 = std::min(tx + tw, right + shift), cy1 = std::min(ty + th, bottom);
        if (cx1 > cx0 && cy1 > cy0) {
            const std::array<float, 4> color = w.state == ButtonState::Disabled && w.disabledTextColor ? *w.disabledTextColor
                                               : (w.state == ButtonState::Hover || w.state == ButtonState::Pressed) && w.hoverTextColor ? *w.hoverTextColor
                                                                                                     : w.textColor;
            auto part = [&](float a, float b, float c0, float c1, const std::array<float, 4>& c) {
                if (b > a && c1 > c0) {
                    out.push_back({a, c0, b, c1, (a - tx) / tw, (c0 - ty) / th, (b - tx) / tw, (c1 - ty) / th, w.textImage, c});
                }
            };
            part(cx0, cx1, cy0, cy1, color);
            // A text box's selection is a highlighted stretch on each line it covers, from the
            // line's text start to its text end at most (an empty line gets none), as tall as a
            // line, with its text in the selected colour.
            if ((w.kind == Kind::TextEdit || w.kind == Kind::Text) && w.selectionEnd > w.selectionBegin) {
                const FontStyle& style = fonts_.style(w.font);
                auto span = [&](std::size_t begin, std::size_t end, float lineTop, float lineBottom) {
                    const std::size_t a = std::max(begin, w.selectionBegin), b = std::min(end, w.selectionEnd);
                    if (b <= a) {
                        return;
                    }
                    const float sx0 = std::clamp(tx + static_cast<float>(fonts_.width(style, w.text.substr(begin, a - begin))), cx0, cx1);
                    const float sx1 = std::clamp(tx + static_cast<float>(fonts_.width(style, w.text.substr(begin, b - begin))), cx0, cx1);
                    const float s0 = std::max(lineTop, cy0), s1 = std::min(lineBottom, bottom);
                    if (sx1 > sx0 && s1 > s0) {
                        out.push_back({sx0, s0, sx1, s1, 0, 0, 1, 1, white_, w.highlightColor});
                        part(sx0, sx1, std::max(s0, cy0), std::min(s1, cy1), w.selectedTextColor);
                    }
                };
                if (w.lineStarts.empty()) {
                    span(0, w.text.size(), cy0, cy1);
                } else {
                    const int shown = visibleLines(index);
                    for (int i = 0; i < shown; ++i) {
                        const auto line = static_cast<std::size_t>(w.topLine + i);
                        if (line >= w.lineStarts.size()) {
                            break;
                        }
                        const std::size_t begin = w.lineStarts[line];
                        std::size_t end = line + 1 < w.lineStarts.size() ? w.lineStarts[line + 1] : w.text.size();
                        if (end > begin && w.text[end - 1] == '\n') {
                            --end;
                        }
                        const float lineTop = ty + static_cast<float>(i * w.lineHeight);
                        span(begin, end, lineTop, lineTop + static_cast<float>(w.lineHeight));
                    }
                }
            }
        }
        if (w.caret && w.caretShown && !w.lineStarts.empty()) {
            // On the line it is on, cut off with the text.
            const std::size_t caretAt = std::min(*w.caret, w.text.size());
            const auto after = std::upper_bound(w.lineStarts.begin(), w.lineStarts.end(), caretAt);
            const std::size_t line = static_cast<std::size_t>(after - w.lineStarts.begin()) - 1;
            const std::size_t begin = w.lineStarts[line];
            const float before = static_cast<float>(fonts_.width(fonts_.style(w.font), w.text.substr(begin, caretAt - begin)));
            const float cx = std::min(tx + before, x1 - gx - caretWide);
            const float lineTop = ty + static_cast<float>((static_cast<int>(line) - w.topLine) * w.lineHeight);
            const float c0 = std::max(lineTop, top), c1 = std::min(lineTop + static_cast<float>(w.lineHeight), bottom);
            const int shownLine = static_cast<int>(line) - w.topLine;
            if (c1 > c0 && shownLine >= 0 && shownLine < visibleLines(index)) {
                out.push_back({cx, c0, cx + caretWide, c1, 0, 0, 1, 1, white_, w.caretColor});
            }
        } else if (w.caret && w.caretShown) {
            const float before = static_cast<float>(fonts_.width(fonts_.style(w.font), w.text.substr(0, std::min(*w.caret, w.text.size()))));
            const float cx = std::min(tx + before, x1 - gx - caretWide);
            out.push_back({cx, cy0, cx + caretWide, cy1, 0, 0, 1, 1, white_, w.caretColor});
        }
    } else if (w.caret && w.caretShown) {
        const float gx = static_cast<float>(w.gutters[0]), gy = static_cast<float>(w.gutters[1]);
        out.push_back({x0 + gx, y0 + gy, x0 + gx + caretWide, y1 - gy, 0, 0, 1, 1, white_, w.caretColor});
    }
    for (const int c : w.children) {
        emit(c, out, buffer);
    }
    if (w.buffered) {
        clip(out, start, x0, y0, x1, y1);
    }
    if (w.opacity < 1) {
        for (std::size_t i = start; i < out.size(); ++i) {
            out[i].color[3] *= w.opacity;
        }
    }
}

// Takes a rectangle out of the quads from `start` on: each quad it overlaps is replaced by the parts
// of it above, below, left and right of the rectangle, their pictures cut with them.
void Screen::cutOut(std::vector<Quad>& quads, std::size_t start, float x0, float y0, float x1, float y1) {
    const std::size_t end = quads.size();
    std::vector<Quad> kept;
    for (std::size_t i = start; i < end; ++i) {
        const Quad q = quads[i];
        if (q.x1 <= x0 || q.x0 >= x1 || q.y1 <= y0 || q.y0 >= y1 || q.x1 <= q.x0 || q.y1 <= q.y0) {
            kept.push_back(q);
            continue;
        }
        const float du = (q.u1 - q.u0) / (q.x1 - q.x0), dv = (q.v1 - q.v0) / (q.y1 - q.y0);
        const auto part = [&](float l, float t, float r, float b) {
            if (r <= l || b <= t) {
                return;
            }
            Quad p = q;
            p.x0 = l, p.y0 = t, p.x1 = r, p.y1 = b;
            p.u0 = q.u0 + (l - q.x0) * du, p.u1 = q.u0 + (r - q.x0) * du;
            p.v0 = q.v0 + (t - q.y0) * dv, p.v1 = q.v0 + (b - q.y0) * dv;
            kept.push_back(p);
        };
        const float top = std::max(q.y0, y0), bottom = std::min(q.y1, y1);
        part(q.x0, q.y0, q.x1, top);
        part(q.x0, bottom, q.x1, q.y1);
        part(q.x0, top, std::max(q.x0, x0), bottom);
        part(std::min(q.x1, x1), top, q.x1, bottom);
    }
    quads.resize(start);
    quads.insert(quads.end(), kept.begin(), kept.end());
}

// Cuts the quads from `start` on to a rectangle, their pictures with them, and drops those outside it.
void Screen::clip(std::vector<Quad>& quads, std::size_t start, float x0, float y0, float x1, float y1) {
    std::size_t kept = start;
    for (std::size_t i = start; i < quads.size(); ++i) {
        Quad q = quads[i];
        if (q.x1 <= x0 || q.x0 >= x1 || q.y1 <= y0 || q.y0 >= y1 || q.x1 <= q.x0 || q.y1 <= q.y0) {
            continue;
        }
        const float du = (q.u1 - q.u0) / (q.x1 - q.x0), dv = (q.v1 - q.v0) / (q.y1 - q.y0);
        if (q.x0 < x0) {
            q.u0 += (x0 - q.x0) * du;
            q.x0 = x0;
        }
        if (q.x1 > x1) {
            q.u1 -= (q.x1 - x1) * du;
            q.x1 = x1;
        }
        if (q.y0 < y0) {
            q.v0 += (y0 - q.y0) * dv;
            q.y0 = y0;
        }
        if (q.y1 > y1) {
            q.v1 -= (q.y1 - y1) * dv;
            q.y1 = y1;
        }
        quads[kept++] = q;
    }
    quads.resize(kept);
}

// A text window's lines as the game draws them. The text's area is the window inside its gutters,
// moved for vertical centring to half the height the lines leave (gutters not counted) or up from
// the bottom gutter. Each line starts at the area's left, at half the area's width less half its
// own (each half rounded toward zero), or at the area's right less its width. Lines are drawn while
// their top is above the area's bottom, and the window cuts them off.
void Screen::emitLines(const Window& w, float x0, float y0, std::vector<Quad>& out) const {
    const auto& t = textures_[static_cast<std::size_t>(w.textImage)];
    const int lines = static_cast<int>(w.lineWidths.size());
    // The game centres or bottom-aligns wrapped text by its lines' steps, and text that isn't
    // wrapped by the font's height alone, without the line spacing.
    const int textHeight = w.wrapped ? lines * w.lineStep : w.fontHeight;
    const int left = w.gutters[0], right = w.w - w.gutters[2];
    int top = w.gutters[1], bottom = w.h - w.gutters[3];
    if (w.vAlign != VAlign::Top) {
        top = w.vAlign == VAlign::Middle ? (w.h - textHeight) / 2 : w.h - w.gutters[3] - textHeight;
        bottom = top + lines * w.lineStep;
    }
    const float tw = static_cast<float>(t.width), th = static_cast<float>(t.height);
    const float x1 = x0 + static_cast<float>(w.w), y1 = y0 + static_cast<float>(w.h);
    for (int i = 0; i < lines; ++i) {
        const int pen = top + i * w.lineStep;
        if (pen >= bottom) {
            break;
        }
        const int width = w.lineWidths[static_cast<std::size_t>(i)];
        int x = left;
        if (w.hAlign == HAlign::Centre) {
            x = left + (right - left) / 2 - width / 2;
        } else if (w.hAlign == HAlign::Right) {
            x = right - width;
        }
        const float tx = x0 + static_cast<float>(x), ty = y0 + static_cast<float>(pen + w.firstBaseline - w.baseline);
        const float band = static_cast<float>(i * w.band), bh = static_cast<float>(w.band);
        // Glyphs reaching above the window still show, as the marks over a Thai neighborhood name do
        // in the game.
        const float cx0 = std::max(tx, x0), cy0 = ty, cx1 = std::min(tx + tw, x1), cy1 = std::min(ty + bh, y1);
        if (cx1 > cx0 && cy1 > cy0) {
            out.push_back({cx0, cy0, cx1, cy1, (cx0 - tx) / tw, (band + cy0 - ty) / th, (cx1 - tx) / tw, (band + cy1 - ty) / th, w.textImage,
                           w.textColor});
        }
        // A one-line text given a selection or a caret, as the cheat window's field is, shows them.
        if (lines != 1 || cy1 <= cy0 || (w.selectionEnd <= w.selectionBegin && !(w.caret && w.caretShown))) {
            continue;
        }
        const FontStyle& style = fonts_.style(w.font);
        const auto at = [&](std::size_t index) {
            return tx + static_cast<float>(fonts_.width(style, w.text.substr(0, std::min(index, w.text.size()))));
        };
        if (w.selectionEnd > w.selectionBegin) {
            const float sx0 = std::clamp(at(w.selectionBegin), cx0, cx1), sx1 = std::clamp(at(w.selectionEnd), cx0, cx1);
            if (sx1 > sx0) {
                out.push_back({sx0, cy0, sx1, cy1, 0, 0, 1, 1, white_, w.highlightColor});
                out.push_back({sx0, cy0, sx1, cy1, (sx0 - tx) / tw, (band + cy0 - ty) / th, (sx1 - tx) / tw, (band + cy1 - ty) / th, w.textImage,
                               w.selectedTextColor});
            }
        }
        if (w.caret && w.caretShown) {
            const float wide = caretWidth(fonts_.boxLineHeight(style)), cx = std::min(at(*w.caret), x1 - wide);
            out.push_back({cx, cy0, cx + wide, cy1, 0, 0, 1, 1, white_, w.caretColor});
        }
    }
}

std::vector<Quad> Screen::quads(double seconds) const {
    std::vector<Quad> out;
    quads(seconds, out);
    return out;
}

void Screen::quads(double seconds, std::vector<Quad>& out) const {
    out.clear();
    // A tip's popup stays while the mouse is on its window.
    for (const int r : roots_) {
        const std::size_t start = out.size();
        if (r == tipPopup_) {
            const float opacity = hover_ >= 0 ? tipPopupOpacity(seconds, tipPopupSince_) : 0.0f;
            if (opacity > 0) {
                emit(r, out);
                fadeQuads(out, start, opacity);
            }
        } else if (r == fadingTip_.window) {
            if (const float opacity = fadingOpacity(seconds, fadingTip_.since, fadingTip_.from); opacity > 0) {
                emit(r, out);
                fadeQuads(out, start, opacity);
            }
        } else {
            emit(r, out);
        }
    }
    // The tip over something in the world: a picture, if it has one, then its text in the Default
    // style, the box their width plus 20 by the taller one plus 12, kept 28 pixels from its spot, 8 from
    // the screen's top and left edges and 16 from its others.
    if (spotTip_.image >= 0 && size_[0] > 0 && size_[1] > 0) {
        constexpr int kSpotGap = 28, kSpotInset = 8, kSpotFar = 16;
        std::array<int, 2> picture{0, 0};
        if (spotTip_.picture >= 0) {
            const auto& made = textures_[static_cast<std::size_t>(spotTip_.picture)];
            picture = {static_cast<int>(made.width), static_cast<int>(made.height)};
        }
        const TipBox box = placeTip(spotTip_.at[0], spotTip_.at[1], picture[0] + spotTip_.width + 20, std::max(spotTip_.height, picture[1]) + 12,
                                    {kSpotInset, kSpotInset, size_[0] - kSpotFar, size_[1] - kSpotFar}, kSpotGap);
        emitTip(box.x, box.y, box.w, box.h, spotTip_.image, spotTip_.above, box.y + (box.h - spotTip_.height) / 2, out, picture[0]);
        if (spotTip_.picture >= 0) {
            const float l = static_cast<float>(box.x + 8), t = static_cast<float>(box.y + (box.h - picture[1]) / 2);
            out.push_back({l, t, l + static_cast<float>(picture[0]), t + static_cast<float>(picture[1]), 0, 0, 1, 1, spotTip_.picture, {1, 1, 1, 1}});
        }
    }
    // The balloon over a spot of the lot: its picture, then its text in black with the first line's
    // top at the layout's text spot.
    if (worldTip_.image >= 0 && worldTip_.textImage >= 0) {
        const WorldTipLayout& l = worldTip_.layout;
        const auto& picture = textures_[static_cast<std::size_t>(worldTip_.image)];
        if (picture.width > 0) {
            out.push_back({static_cast<float>(l.window[0]), static_cast<float>(l.window[1]), static_cast<float>(l.window[2]),
                           static_cast<float>(l.window[3]), 0, 0, 1, 1, worldTip_.image, {1, 1, 1, 1}});
        }
        const auto& text = textures_[static_cast<std::size_t>(worldTip_.textImage)];
        const float px = static_cast<float>(l.window[0] + l.textX), py = static_cast<float>(l.window[1] + l.textY - worldTip_.above);
        out.push_back({px, py, px + static_cast<float>(text.width), py + static_cast<float>(text.height), 0, 0, 1, 1, worldTip_.textImage, {0, 0, 0, 1}});
    }
    // The tooltip of the button the mouse rests on, as the game draws it: it shows 0.4 s after the
    // mouse came to the button and, unless the button keeps it (tipstimeout=no), hides 3 s after
    // the mouse came. The box is the text's width plus 24 and its lines plus 12, placed by placeTip.
    // The frame draws a dark blue border and a see-through beige inside on all but its last 2 columns and
    // 3 rows, which hold a soft shadow.
    constexpr double kTipDelay = 0.4, kTipTimeout = 3;
    if (hover_ < 0 || !shown(hover_) || pressed_ >= 0 || rightPressed_ >= 0 || seconds - hoverSince_ < kTipDelay) {
        return;
    }
    const Window& b = windows_[static_cast<std::size_t>(hover_)];
    if (tipPopup_ >= 0 || b.tip.empty() || b.tipImage < 0 || (b.tipTimeout && !largeTip_ && seconds - hoverSince_ >= kTipTimeout)) {
        return;
    }
    const auto at = origin(hover_);
    const TipBox box = placeTip(at[0] + b.w / 2, at[1] + b.h / 2, b.tipWidth + 20, b.tipHeight + 12, size_);
    // The text area starts 6 pixels into the box.
    emitTip(box.x, box.y, box.w, box.h, b.tipImage, b.tipTop, box.y + 6, out);
    return;
}

} // namespace ts2::ui
