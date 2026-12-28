#include "test_support.hpp"

#include "../app/colour_wheel.hpp"

#include <cmath>
#include <cstdint>

namespace {

namespace wheel = app::wheel;
using wheel::Rgb;
using ts2::tga::Pixels;

bool near(float a, float b, float by = 0.001f) { return std::abs(a - b) < by; }

std::array<int, 4> texel(const Pixels& p, std::uint32_t x, std::uint32_t y) {
    const std::size_t at = (static_cast<std::size_t>(y) * p.width + x) * 4;
    return {p.rgba.at(at), p.rgba.at(at + 1), p.rgba.at(at + 2), p.rgba.at(at + 3)};
}

void coloursComeBackFromHsv() {
    int wrong = 0;
    for (int r = 0; r < 256; r += 5) {
        for (int g = 0; g < 256; g += 5) {
            for (int b = 0; b < 256; b += 3) {
                const Rgb colour{static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g), static_cast<std::uint8_t>(b)};
                wrong += wheel::toRgb(wheel::toHsv(colour)) != colour ? 1 : 0;
            }
        }
    }
    CHECK(wrong == 0);
    const auto orange = wheel::toHsv({255, 128, 0});
    CHECK(near(orange.hue, 1.0f / 12, 0.002f) && near(orange.saturation, 1) && near(orange.value, 1));
    CHECK(near(wheel::toHsv({0, 0, 255}).hue, 4.0f / 6));
    CHECK(near(wheel::toHsv({255, 0, 128}).hue, 11.0f / 12, 0.002f));
}

void greysKeepTheirPlace() {
    const wheel::Hsv last{0.3f, 0.7f, 0.9f};
    const auto grey = wheel::toHsv({90, 90, 90}, last);
    CHECK(near(grey.hue, 0.3f) && grey.saturation == 0);
    const auto black = wheel::toHsv({0, 0, 0}, last);
    CHECK(near(black.hue, 0.3f) && near(black.saturation, 0.7f) && black.value == 0);
}

void hexIsReadAndWritten() {
    CHECK(wheel::toHex({0xB2, 0x68, 0x3A}) == "#B2683A");
    CHECK(wheel::toHex({0, 9, 255}) == "#0009FF");
    CHECK(wheel::fromHex("#b2683A") == (Rgb{0xB2, 0x68, 0x3A}));
    CHECK(wheel::fromHex("B2683A") == (Rgb{0xB2, 0x68, 0x3A}));
    CHECK(wheel::fromHex("#f0a") == (Rgb{0xFF, 0x00, 0xAA}));
    for (const char* bad : {"", "#", "#12", "#1234", "#12345", "1234567", "##12345", "12345G", "#12 345", "12#"}) {
        CHECK(!wheel::fromHex(bad));
    }
    CHECK(wheel::hexOnly("rgb #b2\xC3\xA9 68-3a;") == "B#B2683A");
    CHECK(wheel::hexOnly("xyz").empty());
}

void wheelPlacesGoBothWays() {
    for (int h = 0; h < 36; ++h) {
        for (int s = 1; s <= 10; ++s) {
            const wheel::Hsv colour{static_cast<float>(h) / 36, static_cast<float>(s) / 10, 0.4f};
            const auto back = wheel::pickOnWheel({0, 0, 0.4f}, wheel::placeOf(colour));
            const float apart = std::abs(back.hue - colour.hue);
            CHECK(std::min(apart, 1 - apart) < 0.001f && near(back.saturation, colour.saturation) && near(back.value, 0.4f));
            CHECK(wheel::onWheel(wheel::placeOf(colour)));
        }
    }
    const auto red = wheel::placeOf({0, 1, 1}), yellow = wheel::placeOf({1.0f / 6, 1, 1});
    CHECK(red.x > 0.9f && near(red.y, 0));
    CHECK(yellow.x > 0 && yellow.y > 0);
}

void wheelEndsAtItsRim() {
    const auto past = wheel::pickOnWheel({0.5f, 0.5f, 1}, {30, 0});
    CHECK(past.saturation == 1 && near(past.hue, 0));
    const auto middle = wheel::pickOnWheel({0.5f, 0.5f, 1}, {0, 0});
    CHECK(middle.saturation == 0 && near(middle.hue, 0.5f));
    CHECK(wheel::onWheel({0.7f, 0.7f}) && !wheel::onWheel({0.8f, 0.8f}));
}

void barRunsFromFullToBlack() {
    CHECK(near(wheel::handleCentre(1, 204, 28), 14) && near(wheel::handleCentre(0, 204, 28), 190));
    CHECK(near(wheel::valueAt(14, 204, 28), 1) && near(wheel::valueAt(190, 204, 28), 0));
    CHECK(wheel::valueAt(-500, 204, 28) == 1 && wheel::valueAt(5000, 204, 28) == 0);
    for (int i = 0; i <= 20; ++i) {
        const float value = static_cast<float>(i) / 20;
        CHECK(near(wheel::valueAt(wheel::handleCentre(value, 204, 28), 204, 28), value));
    }
    CHECK(std::isfinite(wheel::valueAt(3, 28, 28)));
}

void wheelPictureShowsTheColours() {
    const auto disc = wheel::wheelDisc(200);
    CHECK(disc.width == 200 && disc.height == 200 && disc.rgba.size() == 200u * 200 * 4);
    CHECK(texel(disc, 0, 0)[3] == 0);
    const auto middle = texel(disc, 100, 100), right = texel(disc, 196, 100), left = texel(disc, 3, 100);
    CHECK(middle[0] > 250 && middle[1] > 245 && middle[2] > 245 && middle[3] == 255);
    CHECK(right[0] == 255 && right[1] < 12 && right[2] < 12);
    CHECK(left[0] < 12 && left[1] > 250 && left[2] > 250);
}

void ringsAreOpenInTheMiddle() {
    for (const auto& picture : {wheel::wheelRim(204), wheel::wheelMarker(17), wheel::handleRings(28)}) {
        CHECK(texel(picture, picture.width / 2, picture.height / 2)[3] == 0);
        CHECK(texel(picture, 0, 0)[3] == 0);
        CHECK(texel(picture, 1, picture.height / 2)[3] > 100);
    }
    CHECK(texel(wheel::handleFill(28), 14, 14) == (std::array<int, 4>{255, 255, 255, 255}));
}

void barPicturesHaveRoundEnds() {
    const auto ramp = wheel::barRamp(204, 20), rim = wheel::barRim(204, 20);
    CHECK(texel(ramp, 0, 0)[3] == 0 && texel(ramp, 203, 19)[3] == 0);
    CHECK(texel(ramp, 4, 10)[0] > 245 && texel(ramp, 199, 10)[0] < 10 && texel(ramp, 102, 10)[0] / 4 == 127 / 4);
    CHECK(texel(rim, 102, 0)[3] > 200 && texel(rim, 102, 10)[3] == 0 && texel(rim, 0, 0)[3] == 0);
}

void picturesKeepToSaneSizes() {
    CHECK(wheel::wheelDisc(0).rgba.size() == 4 && wheel::barRamp(0, 0).rgba.size() == 4);
    CHECK(wheel::barRim(4'000'000'000u, 1).width == 4096);
    for (const auto& bar : {wheel::barGloss(204, 20), wheel::barMirror(204, 20)}) {
        const auto lightAt = [&](std::size_t x) { return bar.rgba[(6 * 204 + x) * 4 + 3]; };
        CHECK(lightAt(12) < lightAt(100) && lightAt(100) < lightAt(190));
    }
    const auto horizonOf = [](const auto& picture, std::size_t x, std::size_t y) { return picture.rgba[(y * picture.width + x) * 4 + 3]; };
    CHECK(horizonOf(wheel::barMirror(204, 20), 190, 11) > 150 && horizonOf(wheel::barGloss(204, 20), 190, 11) < 40);
    CHECK(horizonOf(wheel::handleShine(28, 0, 1), 14, 15) > 150 && horizonOf(wheel::handleShine(28, 1, 0), 20, 15) < 40);
}

void colourOfALightnessIsFound() {
    int wrong = 0;
    for (const float hue : {0.0f, 0.17f, 0.4f, 0.67f, 0.9f}) {
        for (const float saturation : {0.0f, 0.4f, 1.0f}) {
            for (int i = 0; i <= 20; ++i) {
                const float light = static_cast<float>(i) / 20;
                const auto found = wheel::ofLight(hue, saturation, light);
                wrong += near(wheel::lightOf(wheel::toRgb(found)), light, light < 0.2f ? 0.035f : 0.012f) && near(found.hue, hue) && found.saturation <= saturation ? 0 : 1;
            }
        }
    }
    CHECK(wrong == 0);
}

void lighterColoursStayLighter() {
    for (const float now : {0.0f, 0.2f, 0.5f, 0.8f, 1.0f}) {
        const float dark = wheel::lightAlong(0.2f, 0.5f, now), same = wheel::lightAlong(0.5f, 0.5f, now), light = wheel::lightAlong(0.8f, 0.5f, now);
        CHECK(dark >= 0 && dark <= same && near(same, now) && same <= light && light <= 1 && light - dark > 0.2f);
    }
    CHECK(near(wheel::lightAlong(0.8f, 0.5f, 0.5f), 0.8f) && near(wheel::lightAlong(0.2f, 0.5f, 0.5f), 0.2f));
    CHECK(near(wheel::lightAlong(0, 0, 0.3f), 0.3f) && near(wheel::lightAlong(1, 1, 0.3f), 0.3f));
}

void padlockHasFourPictures() {
    const Pixels open = wheel::padlock(24, 26, true), closed = wheel::padlock(24, 26, false);
    CHECK(open.width == 96 && open.height == 26 && open.rgba.size() == 96u * 26 * 4 && closed.rgba.size() == open.rgba.size());
    CHECK(open.rgba != closed.rgba && texel(closed, 0, 0)[3] == 0 && texel(closed, 24 + 7, 16)[3] == 255);
}

} // namespace

std::vector<Test> colourWheelTests() {
    return {
        {"a colour of a lightness is found", colourOfALightnessIsFound},
        {"of colours that change together the lighter stays lighter", lighterColoursStayLighter},
        {"a padlock has a picture for each state of a button", padlockHasFourPictures},
        {"colours come back from HSV", coloursComeBackFromHsv},
        {"greys keep their place on the wheel", greysKeepTheirPlace},
        {"hex codes are read and written", hexIsReadAndWritten},
        {"wheel places go both ways", wheelPlacesGoBothWays},
        {"the wheel ends at its rim", wheelEndsAtItsRim},
        {"the brightness bar runs from full to black", barRunsFromFullToBlack},
        {"the wheel's picture shows the colours", wheelPictureShowsTheColours},
        {"rings are open in the middle", ringsAreOpenInTheMiddle},
        {"the bar's pictures have round ends", barPicturesHaveRoundEnds},
        {"the wheel's pictures keep to sane sizes", picturesKeepToSaneSizes},
    };
}
