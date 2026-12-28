#pragma once

#include "formats/tga.hpp"
#include "ui/font_metrics.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ts2::ui {

// A named text style from the game's FontStyle.ini: font faces in order of preference, the size
// (a pixel height) and options such as bold.
struct FontStyle {
    std::vector<std::string> faces;
    int size = 11;
    bool bold = false, italic = false;
    // Underline, strike-through and shadow, which the game keys its shared fonts by (not drawn yet).
    unsigned marks = 0;
    bool unshared = false;  // "private": a font of its own, not shared with like styles
    int lineSpacing = 0;    // pixels added between lines
    int charSpacing = 0;    // pixels added between letters (not drawn yet)
    float xScale = 1;       // glyphs narrowed or widened by this
    float yScale = 1;       // glyphs made shorter or taller by this (not drawn yet)
    std::uint32_t guid = 0;
};

// The largest side of a text picture, the largest the GPU takes.
inline constexpr int kMaxTextImage = 16384;

// A line of text drawn in one style: white glyphs with their coverage as alpha, and where the
// baseline is (from the image's top).
struct TextImage {
    tga::Pixels pixels;
    int baseline = 0;
    // The same line drawn `sharpness` times larger, each glyph in its place scaled up, or empty at a
    // sharpness of 1. The UI shows it in the line's place when the UI is enlarged, so the text
    // has the window's own detail.
    tga::Pixels sharp;
};

// A size in pixels times a text's sharpness, as its sharp picture has it.
int sharpPixels(int n, float sharpness);

// The game's fonts (TSData/Res/UI/Fonts: Maxis .mxf font files and FontStyle.ini, every product
// read in release order, later styles replacing earlier ones) drawn with FreeType.
class Fonts {
public:
    explicit Fonts(const std::filesystem::path& install);
    // Fonts from a FontStyle.ini's text and font files already read (Type 1 or TrueType, not
    // .mxf), without the game: for tests and tools.
    Fonts(const std::string& styles, std::vector<std::vector<std::uint8_t>> files);
    ~Fonts();
    Fonts(const Fonts&) = delete;
    Fonts& operator=(const Fonts&) = delete;

    // A style by name or by its GUID written in hex ("0x6d226524"), or the Default style otherwise.
    const FontStyle& style(const std::string& nameOrGuid) const;

    // The name of a copy of a style with its size and spacings times `factor`, made the first time
    // it is asked for. For text drawn larger than the game draws it, such as a loading screen
    // stretched to a tall window.
    std::string scaledStyle(const std::string& nameOrGuid, float factor);
    // How wide a string is in a style, in pixels.
    int width(const FontStyle& style, const std::string& utf8);
    // The height of a line in a style: its size and line spacing (as a neighborhood description's lines
    // in the game), and how far its baseline is below its top.
    int lineHeight(const FontStyle& style);
    int ascent(const FontStyle& style);
    // A style's lines as the game's font engine measures them, where known (Type 1 and TrueType faces).
    std::optional<LineMetrics> gameLine(const FontStyle& style);
    // The font's own line height plus the style's line spacing.
    int boxLineHeight(const FontStyle& style);
    // A string drawn in a style (an empty image for empty text or a missing face), also `sharpness`
    // times larger when that is over 1.
    TextImage draw(const FontStyle& style, const std::string& utf8, float sharpness = 1);

    std::size_t faceCount() const;

    // Adds a style written as a FontStyle.ini line and the font file it draws with, after the game's
    // fonts (a font of the system, as the game asks Windows for some). False when the file can't be
    // read as a font, and the style is then left out.
    bool addStyle(const std::string& line, const std::filesystem::path& file);
    // With one of the game's fonts. False when there is no such font.
    bool addStyle(const std::string& line);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// A Maxis font file's contents: the font file it wraps (Type 1 or TrueType), or empty.
std::vector<std::uint8_t> decodeMxf(const std::vector<std::uint8_t>& file);

} // namespace ts2::ui
