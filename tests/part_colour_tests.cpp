#include "test_support.hpp"

#include "scene/part_colour.hpp"
#include "scene/part_looks.hpp"

namespace {

using namespace ts2::scene;

constexpr std::uint32_t kSide = 16;
constexpr Rgb kRed{200, 40, 40}, kBlue{40, 70, 170}, kWhite{255, 255, 255}, kBlack{0, 0, 0}, kYellow{250, 220, 20};

Image flat(const Rgb& colour, std::uint32_t side = kSide) {
    Image image;
    image.width = image.height = side;
    for (std::uint32_t i = 0; i < side * side; ++i) {
        image.rgba.insert(image.rgba.end(), {colour[0], colour[1], colour[2], static_cast<std::uint8_t>(i % 256)});
    }
    return image;
}

PartMap wholeMap(std::uint32_t side = kSide) {
    PartMap map;
    map.width = map.height = side;
    map.part.assign(static_cast<std::size_t>(side) * side, 0);
    map.covered.assign(static_cast<std::size_t>(side) * side, true);
    return map;
}

void set(Image& image, std::size_t texel, const Rgb& colour) {
    std::copy(colour.begin(), colour.end(), image.rgba.begin() + static_cast<std::ptrdiff_t>(texel * 4));
}

Rgb texelOf(const Image& image, std::size_t texel) {
    return {image.rgba[texel * 4], image.rgba[texel * 4 + 1], image.rgba[texel * 4 + 2]};
}

void paint(const PartRecolourer& painter, std::uint8_t part, const std::vector<std::optional<Rgb>>& colours, Image& out) {
    painter.paint(part, colours, out);
}

int brightness(const Rgb& c) {
    return c[0] + c[1] + c[2];
}

int furthest(const Rgb& a, const Rgb& b) {
    int most = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        most = std::max(most, std::abs(a[i] - b[i]));
    }
    return most;
}

constexpr std::uint32_t kShadedSide = 64;

Image shaded(const Rgb& colour) {
    Image image = flat(colour, kShadedSide);
    for (std::size_t i = 0; i < std::size_t{kShadedSide} * kShadedSide; ++i) {
        const std::size_t light = std::min<std::size_t>(i % kShadedSide, 32) + 8;
        const auto part = [&](std::uint8_t c) { return static_cast<std::uint8_t>(c * light / 40); };
        set(image, i, {part(colour[0]), part(colour[1]), part(colour[2])});
    }
    return image;
}

void flatPartTakesTheColour() {
    for (const Rgb& from : {kRed, kBlue, kYellow, Rgb{128, 128, 128}, Rgb{30, 30, 30}, Rgb{230, 230, 225}}) {
        const Image image = flat(from);
        const PartRecolourer painter(image, wholeMap());
        CHECK(painter.references() == PartColours{{painter.references()[0][0]}} && furthest(painter.references()[0][0], from) <= 1);
        for (const Rgb& to : {kRed, kBlue, kYellow, Rgb{128, 128, 128}, Rgb{70, 45, 30}, Rgb{255, 0, 0}, Rgb{0, 0, 255}}) {
            Image out = image;
            paint(painter, 0, {to}, out);
            CHECK(furthest(texelOf(out, 5), to) <= 3);
            bool sameAlpha = true;
            for (std::size_t i = 3; i < out.rgba.size(); i += 4) {
                sameAlpha = sameAlpha && out.rgba[i] == image.rgba[i];
            }
            CHECK(sameAlpha);
        }
    }
}

void ownColourPutsTheOriginalBack() {
    Image image = shaded(kRed);
    set(image, 40, kYellow);
    set(image, 41, kWhite);
    const PartRecolourer painter(image, wholeMap(kShadedSide));
    Image out = image;
    paint(painter, 0, {kBlue}, out);
    CHECK(out.rgba != image.rgba);
    paint(painter, 0, {painter.references()[0][0]}, out);
    CHECK(out.rgba == image.rgba);
    paint(painter, 0, {kWhite}, out);
    paint(painter, 0, {std::nullopt}, out);
    CHECK(out.rgba == image.rgba);

    Image once = image, twice = image;
    paint(painter, 0, {kBlue}, once);
    paint(painter, 0, {kWhite}, twice);
    paint(painter, 0, {kBlue}, twice);
    CHECK(once.rgba == twice.rgba);

    Rgb near = painter.references()[0][0];
    ++near[2];
    paint(painter, 0, {near}, out);
    int most = 0;
    for (std::size_t i = 0; i < image.rgba.size() / 4; ++i) {
        most = std::max(most, furthest(texelOf(out, i), texelOf(image, i)));
    }
    CHECK(most <= 4);
}

void shadingStaysReadable() {
    for (const Rgb& from : {kRed, Rgb{30, 30, 30}, Rgb{225, 225, 220}, Rgb{180, 130, 80}}) {
        const Image image = shaded(from);
        const PartRecolourer painter(image, wholeMap(kShadedSide));
        for (const Rgb& to : {kRed, kBlue, kYellow, kWhite, kBlack, Rgb{128, 128, 128}}) {
            Image out = image;
            paint(painter, 0, {to}, out);
            for (std::size_t i = 1; i < kShadedSide; ++i) {
                CHECK(brightness(texelOf(out, i)) >= brightness(texelOf(out, i - 1)));
            }
            CHECK(brightness(texelOf(out, kShadedSide - 1)) - brightness(texelOf(out, 0)) >= 24);
        }
    }
}

void highlightsStayWhite() {
    Image image = flat(kBlue);
    set(image, 0, kWhite);
    const PartRecolourer painter(image, wholeMap());
    Image out = image;
    paint(painter, 0, {kRed}, out);
    const Rgb light = texelOf(out, 0);
    CHECK(*std::min_element(light.begin(), light.end()) > 200);
}

Image striped(const std::vector<Rgb>& colours, std::size_t wide, std::uint32_t side = kSide) {
    Image image = flat(kRed, side);
    for (std::size_t i = 0; i < std::size_t{side} * side; ++i) {
        set(image, i, colours[i % side / wide % colours.size()]);
    }
    return image;
}

void eachPaintedColourIsFound() {
    const Rgb cream{232, 214, 170}, teal{34, 92, 110};
    const Image image = striped({cream, cream, cream, teal}, 2);
    const PartRecolourer painter(image, wholeMap());
    const auto& found = painter.references();
    CHECK(found.size() == 1 && found[0].size() == 2 && furthest(found[0][0], cream) <= 1 && furthest(found[0][1], teal) <= 1);
    Image out = image;
    paint(painter, 0, {std::nullopt, kRed}, out);
    CHECK(texelOf(out, 0) == cream && texelOf(out, 5) == cream && furthest(texelOf(out, 6), kRed) <= 3 && furthest(texelOf(out, 7), kRed) <= 3);
    paint(painter, 0, {kBlue, kYellow}, out);
    CHECK(furthest(texelOf(out, 0), kBlue) <= 3 && furthest(texelOf(out, 6), kYellow) <= 3);
    paint(painter, 0, {kBlue}, out);
    CHECK(furthest(texelOf(out, 0), kBlue) <= 3 && texelOf(out, 6) == teal);
    paint(painter, 0, {}, out);
    CHECK(out.rgba == image.rgba);
    CHECK(paintedColours(striped({kRed, kYellow, kBlue, kWhite, kBlack}, 2), wholeMap())[0].size() == 3);
}

void mixedTexelsTakeBothColours() {
    constexpr std::uint32_t kWide = 64;
    Image image = striped({kYellow, kBlue}, 32, kWide);
    const Rgb between{static_cast<std::uint8_t>((kYellow[0] + kBlue[0]) / 2), static_cast<std::uint8_t>((kYellow[1] + kBlue[1]) / 2),
                      static_cast<std::uint8_t>((kYellow[2] + kBlue[2]) / 2)};
    for (std::size_t y = 0; y < kWide; ++y) {
        set(image, y * kWide + 32, between);
    }
    const PartRecolourer painter(image, wholeMap(kWide));
    CHECK(painter.references()[0].size() == 2);
    Image out = image;
    paint(painter, 0, {kWhite, kWhite}, out);
    CHECK(brightness(texelOf(out, 32)) > 600);
    paint(painter, 0, {kBlack, kBlack}, out);
    CHECK(brightness(texelOf(out, 32)) < 150);
}

void shadingIsNoSecondColour() {
    CHECK(paintedColours(shaded({200, 120, 60}), wholeMap(kShadedSide))[0].size() == 1);
    CHECK(paintedColours(shaded(kWhite), wholeMap(kShadedSide))[0].size() == 1);
}

constexpr std::uint32_t kFoldedSide = 256;

Image folded(Image image) {
    for (std::size_t i = 0; i < std::size_t{kFoldedSide} * kFoldedSide; ++i) {
        const float y = static_cast<float>(i / kFoldedSide);
        const float light = 1 - 0.55f * std::exp(-(y - 128) * (y - 128) / 900) + 0.35f * std::exp(-(y - 40) * (y - 40) / 300);
        const Lab c = labOf(texelOf(image, i).data());
        const Linear lit = linearOf({c.l * light, c.a * light, c.b * light});
        set(image, i, {byteOf(lit[0]), byteOf(lit[1]), byteOf(lit[2])});
    }
    return image;
}

void aPatternHoldsInFoldsAndShine() {
    const Rgb teal{43, 83, 99}, pale{150, 154, 158};
    const auto isLine = [](std::size_t i) { return i % kFoldedSide % 16 < 4 || i / kFoldedSide % 16 < 4; };
    const PartMap map = wholeMap(kFoldedSide);
    for (const auto& [ground, line] : {std::pair{teal, pale}, std::pair{pale, teal}}) {
        Image image = flat(ground, kFoldedSide);
        for (std::size_t i = 0; i < map.part.size(); ++i) {
            set(image, i, isLine(i) ? line : ground);
        }
        image = folded(std::move(image));
        const PartColours colours = paintedColours(image, map);
        CHECK(colours.size() == 1 && colours[0].size() == 2 && furthest(colours[0][0], ground) <= 25 && furthest(colours[0][1], line) <= 25);
        const PatchMap patches = patchesOf(image, map, colours);
        std::size_t wrong = 0;
        for (std::size_t i = 0; i < map.part.size(); ++i) {
            wrong += (patches.colour[i] == 1) != isLine(i);
        }
        CHECK(wrong < map.part.size() / 100);
    }
}

void mixedTexelsInAFoldTakeBothColours() {
    Image image = striped({kYellow, kBlue}, 32, kFoldedSide);
    for (std::size_t i = 32; i < std::size_t{kFoldedSide} * kFoldedSide; i += 64) {
        const Lab a = labOf(kYellow.data()), b = labOf(kBlue.data());
        const Linear half = linearOf({(a.l + b.l) / 2, (a.a + b.a) / 2, (a.b + b.b) / 2});
        set(image, i, {byteOf(half[0]), byteOf(half[1]), byteOf(half[2])});
    }
    image = folded(std::move(image));
    const PartRecolourer painter(image, wholeMap(kFoldedSide));
    CHECK(painter.references()[0].size() == 2);
    Image out = image;
    paint(painter, 0, {kWhite, kWhite}, out);
    const std::size_t inFold = std::size_t{128} * kFoldedSide + 32;
    CHECK(brightness(texelOf(out, inFold)) > brightness(texelOf(out, inFold - 8)) && brightness(texelOf(out, inFold)) < brightness(texelOf(out, inFold + 8)));
}

void fineStripesAndNarrowPartsKeepTheirColours() {
    for (const std::uint32_t side : {256u, 512u}) {
        for (const std::size_t wide : {std::size_t{1}, std::size_t{2}, std::size_t{4}}) {
            Image rows = flat(kRed, side);
            for (std::size_t i = 0; i < std::size_t{side} * side; ++i) {
                set(rows, i, i / side / wide % 2 == 0 ? kRed : kWhite);
            }
            CHECK(paintedColours(rows, wholeMap(side))[0].size() == 2);
            CHECK(paintedColours(striped({kRed, kWhite}, wide, side), wholeMap(side))[0].size() == 2);
        }
        PartMap map = wholeMap(side);
        for (std::size_t i = 0; i < map.part.size(); ++i) {
            map.part[i] = i / side >= 1 && i / side <= 3 ? std::uint8_t{0} : kNoPart;
        }
        CHECK(paintedColours(striped({kRed, kWhite}, 8, side), map)[0].size() == 2);
    }
}

void theBackgroundIsNoShine() {
    const Rgb light{120, 80, 50}, dark{70, 45, 30};
    Image image = striped({light, dark}, 8, kFoldedSide);
    PartMap map = wholeMap(kFoldedSide);
    for (std::size_t i = 0; i < map.part.size(); ++i) {
        const std::size_t row = i / kFoldedSide % 48;
        map.part[i] = row < 32 ? std::uint8_t{0} : kNoPart;
        map.covered[i] = row >= 8 && row < 24;
        if (!map.covered[i]) {
            set(image, i, kWhite);
        }
    }
    const PatchMap patches = patchesOf(image, map, {{light, dark}});
    std::size_t wrong = 0;
    for (std::size_t i = 0; i < map.part.size(); ++i) {
        wrong += map.covered[i] && patches.colour[i] != i % kFoldedSide / 8 % 2;
    }
    CHECK(wrong == 0);
}

constexpr std::uint32_t kDesignSide = 64;

Image design(const Rgb& one, const Rgb& two, bool soft = false) {
    Image image = flat(one, kDesignSide);
    for (std::size_t i = 0; i < std::size_t{kDesignSide} * kDesignSide; ++i) {
        const std::size_t across = i % kDesignSide;
        const float wave = 0.5f - 0.5f * std::cos(static_cast<float>(across) * 0.1963f), part = soft ? wave : across / 8 % 2 == 0 ? 0.0f : 1.0f;
        Rgb colour{};
        for (std::size_t k = 0; k < 3; ++k) {
            colour[k] = static_cast<std::uint8_t>(std::lerp(static_cast<float>(one[k]), static_cast<float>(two[k]), part));
        }
        set(image, i, colour);
    }
    return image;
}

void otherDesignsTellAPattern() {
    const Rgb pale{120, 120, 122}, paler{134, 134, 136};
    const Image faint = design(pale, paler);
    const PartMap map = wholeMap(kDesignSide);
    PartColours own = paintedColours(faint, map);
    CHECK(own.size() == 1 && own[0].size() == 1);
    const std::vector<Image> others{flat(kRed), design(kRed, kWhite), design(kBlue, kYellow)};
    const PaintGuide guide = guideFrom(faint, others, map, own);
    CHECK(guide.design[0] > 0 && own[0].size() == 2);
    if (own[0].size() != 2) {
        return;
    }
    const std::size_t first = furthest(own[0][0], pale) <= 2 ? 0 : 1;
    CHECK(furthest(own[0][first], pale) <= 2 && furthest(own[0][1 - first], paler) <= 2);
    Image out = faint;
    paint(PartRecolourer(faint, map, own, &guide.picture, &guide.colours), 0, {kRed, kBlue}, out);
    CHECK(furthest(texelOf(out, 4), first == 0 ? kRed : kBlue) <= 4 && furthest(texelOf(out, 12), first == 0 ? kBlue : kRed) <= 4);
}

void aPartTakesTheNumberOfColoursAsked() {
    const PartMap map = wholeMap(kDesignSide);
    const Image picture = design(kRed, kWhite), plain = flat(kBlue, kDesignSide), faint = design({120, 120, 122}, {134, 134, 136});
    CHECK(partColours(picture, map, 0, 1).size() == 1 && partColours(picture, map, 0, 2).size() == 2);
    CHECK(partColours(plain, map, 0, 3).size() == 1 && partColours(plain, map, 4, 2).size() <= 1);
    CHECK(paintedColours(faint, map)[0].size() == 1 && partColours(faint, map, 0, 2).size() == 2);
    PartColours own = paintedColours(faint, map);
    PaintGuide guide = guideFrom(faint, {}, map, own);
    splitPart(faint, map, 0, 2, guide, own);
    CHECK(own[0].size() == 2 && guide.colours == own);
    splitPart(faint, map, 0, 1, guide, own);
    CHECK(own[0].size() == 1);
}

void otherDesignsAddNoShading() {
    const PartMap map = wholeMap(kDesignSide);
    const Image picture = design({150, 60, 60}, {120, 48, 48}, true);
    PartColours own{{Rgb{150, 60, 60}}};
    const PartColours before = own;
    const std::vector<Image> others{design(kRed, kWhite, true), design(kBlue, kYellow, true)};
    CHECK(guideFrom(picture, others, map, own).design == std::vector<int>{-1} && own == before);
}

void aSharpPatternStaysThoughOthersLackIt() {
    const PartMap map = wholeMap(kDesignSide);
    const Image picture = design(kRed, kWhite);
    PartColours own = paintedColours(picture, map);
    CHECK(own[0].size() == 2);
    const PartColours before = own;
    const Rgb grey{120, 120, 120}, near{124, 124, 124};
    const std::vector<Image> others{design(grey, near), design(grey, {125, 125, 125})};
    CHECK(guideFrom(picture, others, map, own).design == std::vector<int>{-1} && own == before);
}

Image paintBesideMetal(const Rgb& paint) {
    Image image = flat(paint, kDesignSide);
    for (std::size_t i = 0; i < std::size_t{kDesignSide} * kDesignSide; ++i) {
        const std::size_t across = i % kDesignSide, down = i / kDesignSide;
        if (across >= 32) {
            const auto light = static_cast<std::uint8_t>(172 - 2 * down);
            set(image, i, {light, static_cast<std::uint8_t>(light - 12), static_cast<std::uint8_t>(light - 18)});
        }
    }
    return image;
}

void theCleanestDesignTellsPaintFromMetal() {
    const PartMap map = wholeMap(kDesignSide);
    const Image picture = paintBesideMetal({164, 178, 160});
    PartColours own = paintedColours(picture, map);
    const std::vector<Image> others{paintBesideMetal({255, 184, 60}), paintBesideMetal({208, 196, 96})};
    const PaintGuide guide = guideFrom(picture, others, map, own);
    CHECK(own[0].size() == 2);
    const PatchMap where = patchesOf(guide.picture, map, guide.colours);
    std::size_t wrong = 0;
    for (std::size_t i = 0; i < map.part.size(); ++i) {
        wrong += (where.colour[i] == where.colour[0]) != (i % kDesignSide < 32);
    }
    CHECK(wrong < map.part.size() / 50);
}

void aShadedColourIsOne() {
    const PartMap map = wholeMap(kDesignSide);
    const Rgb dark{45, 47, 46}, light{86, 88, 86};
    PartColours own{{dark, light}};
    CHECK(guideFrom(design(dark, light, true), {}, map, own).colours == own && own[0].size() == 1);
    PartColours sharp{{dark, light}};
    (void)guideFrom(design(dark, light), {}, map, sharp);
    CHECK(sharp[0].size() == 2);
}

void aRecolourKeepsTheColoursOfItsDesign() {
    const PartMap map = wholeMap(kDesignSide);
    const Image source = design(kRed, kWhite), saved = design({120, 120, 122}, {126, 126, 128});
    Image other = source;
    for (std::size_t i = 0; i < map.part.size(); ++i) {
        set(other, i, i / kDesignSide / 8 % 2 == 0 ? kBlue : kYellow);
    }
    const std::vector<Image> others{flat(kRed, kDesignSide), other, Image(), source};
    CHECK(likestDesign(saved, others) == std::size_t{3});
    CHECK(!likestDesign(flat(kBlue, kDesignSide), others) && !likestDesign(Image(), others));
    PartColours own = paintedColours(source, map);
    PaintGuide guide = guideFrom(source, {}, map, own);
    guide.fromSource = true;
    for (const std::size_t count : {std::size_t{1}, std::size_t{2}}) {
        splitPart(saved, map, 0, count, guide, own);
        CHECK(own[0].size() == count && furthest(own[0][0], {123, 123, 125}) <= 5);
    }
}

void aDirtyLookTakesTheUsualColours() {
    const Rgb cream{232, 214, 170}, teal{34, 92, 110};
    const Image usual = striped({cream, teal}, 8);
    Image dirty = usual;
    for (std::size_t i = 0; i < std::size_t{kSide} * kSide; i += 2) {
        set(dirty, i, {90, 70, 40});
    }
    const PartRecolourer clean(usual, wholeMap()), painter(dirty, wholeMap(), clean.references(), &usual);
    const std::size_t second = furthest(clean.references()[0][0], cream) <= 1 ? 8 : 0;
    Image out = dirty;
    paint(painter, 0, {std::nullopt, kRed}, out);
    CHECK(texelOf(out, 8 - second) == texelOf(dirty, 8 - second) && texelOf(out, second) != texelOf(dirty, second));
    const Image small = flat(kRed, 8);
    paint(PartRecolourer(small, wholeMap(), clean.references(), &usual), 0, {kBlue, kBlue}, out);
    CHECK(PartRecolourer(small, wholeMap(), clean.references(), &usual).references() == clean.references());
}

void aSmallerLookKeepsToItsParts() {
    constexpr std::uint32_t kUsual = 32;
    Image usual = flat(kRed, kUsual);
    PartMap map = wholeMap(kUsual);
    const PartColours colours{{kRed, kWhite}, {kYellow, kBlue, kBlack}};
    for (std::size_t i = 0; i < map.part.size(); ++i) {
        const std::size_t x = i % kUsual, y = i / kUsual;
        map.part[i] = x % 6 < 3 ? std::uint8_t{0} : std::uint8_t{1};
        const Rgb grey{70, 70, 70};
        set(usual, i, map.part[i] == 0 ? colours[0][y / 4 % 2] : y % 4 == 0 ? grey : colours[1][y / 2 % 2 + 1]);
    }
    const Image look = flat({90, 70, 40}, kUsual / 2);
    const PartRecolourer painter(look, map, colours, &usual);
    for (std::uint8_t part = 0; part < 2; ++part) {
        Image out = look;
        paint(painter, part, {kBlue, kYellow, kRed}, out);
        const PartMap own = scaledMap(map, look.width, look.height);
        for (std::size_t i = 0; i < own.part.size(); ++i) {
            CHECK(own.part[i] == part || texelOf(out, i) == texelOf(look, i));
        }
    }
}

void onlyThePartChanges() {
    Image image = flat(kRed);
    PartMap map = wholeMap();
    for (std::size_t i = 0; i < 100; ++i) {
        map.part[i] = i < 50 ? kNoPart : std::uint8_t{2};
    }
    const PartRecolourer painter(image, map);
    CHECK(painter.references().size() == 3);
    Image out = image;
    paint(painter, 2, {kBlue}, out);
    CHECK(texelOf(out, 49) == kRed && texelOf(out, 50) != kRed && texelOf(out, 99) != kRed && texelOf(out, 100) == kRed);
    paint(painter, 1, {kBlue}, out);
    paint(painter, 7, {kBlue}, out);
    paint(painter, kNoPart, {kBlue}, out);
    CHECK(texelOf(out, 49) == kRed && texelOf(out, 100) == kRed);
}

void referenceLeavesUnusedTexelsOut() {
    Image image = flat(kBlue);
    PartMap map = wholeMap();
    map.hole.assign(map.part.size(), false);
    for (std::size_t i = 0; i < map.part.size(); ++i) {
        if (i >= 20) {
            set(image, i, i % 2 ? kYellow : kWhite);
            map.covered[i] = i % 2 == 0;
            map.hole[i] = i % 2 == 0;
        }
    }
    CHECK(furthest(PartRecolourer(image, map).references()[0][0], kBlue) <= 1);
    map.covered.assign(map.part.size(), false);
    CHECK(PartRecolourer(image, map).references().size() == 1);
}

void givenReferencesAreUsed() {
    const Image clean = flat({220, 220, 220}), dirty = flat({120, 100, 70});
    const PartRecolourer usual(clean, wholeMap()), other(dirty, wholeMap(), usual.references());
    CHECK(other.references() == usual.references());
    Image a = clean, b = dirty;
    paint(usual, 0, {kBlue}, a);
    paint(other, 0, {kBlue}, b);
    CHECK(brightness(texelOf(b, 0)) < brightness(texelOf(a, 0)));
    paint(other, 0, {usual.references()[0][0]}, b);
    CHECK(b.rgba == dirty.rgba);
}

void storedLevelsAreDropped() {
    Image image = flat(kRed);
    image.smallerLevels.resize(1);
    image.blockLevels.resize(1);
    image.blockFormat = kDxt1;
    Image out = image;
    paint(PartRecolourer(image, wholeMap()), 0, {kBlue}, out);
    CHECK(out.smallerLevels.empty() && out.blockLevels.empty() && out.blockFormat == 0);
}

void mapsAreScaled() {
    PartMap map = wholeMap(8);
    map.hole.assign(64, false);
    for (std::size_t i = 0; i < 64; ++i) {
        map.part[i] = i % 8 < 4 ? std::uint8_t{0} : std::uint8_t{1};
        map.covered[i] = i == 9;
    }
    const PartMap larger = scaledMap(map, 16, 32);
    CHECK(larger.width == 16 && larger.height == 32 && larger.part.size() == 512);
    CHECK(larger.covered.size() == 512 && larger.hole.size() == 512);
    CHECK(larger.part[7] == 0 && larger.part[8] == 1 && larger.part[511] == 1);
    const PartMap smaller = scaledMap(map, 2, 2);
    CHECK(smaller.part == (std::vector<std::uint8_t>{0, 1, 0, 1}) && smaller.covered[0] && !smaller.covered[1]);

    const PartRecolourer painter(flat(kRed), map);
    CHECK(painter.references().size() == 2);
}

void brokenSizesAreRefused() {
    PartMap map = wholeMap();
    CHECK(scaledMap(map, 0, 4).part.empty() && scaledMap(map, 4, 100000).part.empty());
    map.covered.pop_back();
    CHECK(scaledMap(map, 4, 4).part.empty() && PartRecolourer(flat(kRed), map).references().empty());
    map = wholeMap();
    map.width = 0xFFFFFFFF;
    CHECK(scaledMap(map, 4, 4).part.empty());
    CHECK(PartRecolourer(Image{}, wholeMap()).references().empty());

    Image cut = flat(kRed);
    cut.rgba.pop_back();
    CHECK(PartRecolourer(cut, wholeMap()).references().empty());
    const PartRecolourer painter(flat(kRed), wholeMap());
    const Image before = cut;
    paint(painter, 0, {kBlue}, cut);
    CHECK(cut.rgba == before.rgba);
    Image small = flat(kRed, 4);
    paint(painter, 0, {kBlue}, small);
    CHECK(texelOf(small, 0) == kRed);
}

} // namespace

std::vector<Test> partColourTests() {
    return {
        {"a flat part takes the picked colour", flatPartTakesTheColour},
        {"a part's own colour puts its texture back", ownColourPutsTheOriginalBack},
        {"a recoloured part keeps its shading", shadingStaysReadable},
        {"a recoloured part keeps white highlights", highlightsStayWhite},
        {"each colour painted on a part is found", eachPaintedColourIsFound},
        {"mixed texels take both colours", mixedTexelsTakeBothColours},
        {"shading is no second colour", shadingIsNoSecondColour},
        {"a pattern holds in folds and shine", aPatternHoldsInFoldsAndShine},
        {"mixed texels in a fold take both colours", mixedTexelsInAFoldTakeBothColours},
        {"fine stripes and narrow parts keep their colours", fineStripesAndNarrowPartsKeepTheirColours},
        {"the background around a part is no shine", theBackgroundIsNoShine},
        {"a dirty look takes the usual one's colours", aDirtyLookTakesTheUsualColours},
        {"other designs tell a faint pattern's colours", otherDesignsTellAPattern},
        {"a part takes the number of colours asked for", aPartTakesTheNumberOfColoursAsked},
        {"other designs don't make shading a colour", otherDesignsAddNoShading},
        {"a sharp pattern stays though other designs lack it", aSharpPatternStaysThoughOthersLackIt},
        {"the cleanest design tells paint from metal", theCleanestDesignTellsPaintFromMetal},
        {"a shaded colour is one", aShadedColourIsOne},
        {"a recolour keeps the colours of its design", aRecolourKeepsTheColoursOfItsDesign},
        {"a smaller look keeps to its parts", aSmallerLookKeepsToItsParts},
        {"recolouring leaves the other parts alone", onlyThePartChanges},
        {"a part's colour leaves unused texels out", referenceLeavesUnusedTexelsOut},
        {"other looks recolour by the usual look's colour", givenReferencesAreUsed},
        {"a recoloured image drops its stored levels", storedLevelsAreDropped},
        {"part maps are scaled to other textures", mapsAreScaled},
        {"broken part maps and images are refused", brokenSizesAreRefused},
    };
}
