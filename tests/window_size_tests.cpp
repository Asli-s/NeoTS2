#include "test_support.hpp"

#include "../app/window_size_keeper.hpp"
#include "settings/props_file.hpp"
#include "settings/screen_choice.hpp"

#include <filesystem>

using app::WindowSizeKeeper;
using ts2::platform::WindowState;

namespace {

constexpr std::uint64_t kSecond = 1'000'000'000;
const WindowState kPlain{.screen = 1, .screenWidth = 2560, .screenHeight = 1440};

WindowSizeKeeper started() {
    WindowSizeKeeper keeper;
    keeper.gameSized(0);
    (void)keeper.look(1280, 800, kPlain, 1);
    return keeper;
}

void thePlayersSizeIsKeptOnceItRests() {
    WindowSizeKeeper keeper = started();
    CHECK(!keeper.look(1280, 800, kPlain, 5 * kSecond));
    CHECK(!keeper.look(1400, 850, kPlain, 6 * kSecond));
    CHECK(!keeper.look(1500, 870, kPlain, 6 * kSecond + kSecond / 2));
    CHECK(!keeper.look(1500, 870, kPlain, 7 * kSecond));
    const auto chosen = keeper.look(1500, 870, kPlain, 8 * kSecond);
    CHECK(chosen && chosen->width == 1500 && chosen->height == 870 && !chosen->maximized);
    CHECK(!keeper.look(1500, 870, kPlain, 9 * kSecond));
    CHECK(keeper.look(1600, 900, kPlain, 10 * kSecond, true).has_value());
}

void aMaximizedWindowIsToldApart() {
    WindowSizeKeeper keeper = started();
    WindowState large = kPlain;
    large.maximized = true;
    (void)keeper.look(2560, 1337, large, 5 * kSecond);
    const auto chosen = keeper.look(2560, 1337, large, 7 * kSecond);
    CHECK(chosen && chosen->maximized);
}

void otherSizesAreNotThePlayers() {
    WindowSizeKeeper keeper = started();
    keeper.gameSized(5 * kSecond);
    CHECK(!keeper.look(1920, 1080, kPlain, 5 * kSecond + 1));
    CHECK(!keeper.look(1920, 1080, kPlain, 9 * kSecond));
    WindowState full = kPlain;
    full.fullscreen = true;
    CHECK(!keeper.look(2560, 1440, full, 10 * kSecond) && !keeper.look(2560, 1440, full, 12 * kSecond, true));
    CHECK(!keeper.look(1920, 1080, kPlain, 13 * kSecond) && !keeper.look(1920, 1080, kPlain, 15 * kSecond));
    WindowState laptop = kPlain;
    laptop.screenWidth = 1366;
    laptop.screenHeight = 768;
    CHECK(!keeper.look(1366, 700, laptop, 16 * kSecond) && !keeper.look(1366, 700, laptop, 19 * kSecond));
}

void ownSizesAreListedAndKeptApart() {
    using namespace ts2::settings;
    std::error_code error;
    const auto folder = std::filesystem::temp_directory_path(error) / "neots2-window-size-test";
    std::filesystem::remove_all(folder, error);
    CHECK(saveScreenSize(folder, 1920, 1080) && saveWindowSize(folder, 1500, 870));
    CHECK((readScreenChoice(folder) == ScreenChoice{1500, 870, false}));
    CHECK(readUserProps(folder).values.at("activeDeviceDisplayMode") == "1920x1080x32x0");
    CHECK(saveScreenSize(folder, 1600, 900));
    CHECK((readScreenChoice(folder) == ScreenChoice{1600, 900, false}));
    for (const char* broken : {"1500", "x870", "10x10", "99999x99999", "-1500x870", "99999999999999x870"}) {
        CHECK(saveNeoProps(folder, {{"windowSize", {broken, false}}}));
        CHECK((readScreenChoice(folder) == ScreenChoice{1600, 900, false}));
    }
    std::filesystem::remove_all(folder, error);
    const WindowRoom room{2538, 1321, 2560, 1440};
    using Sizes = std::vector<std::array<int, 2>>;
    CHECK((screenSizeRows({{1920, 1080}, {1280, 800}}, room, {1500, 870}) == Sizes{{1280, 800}, {1500, 870}, {1920, 1080}, {2560, 1440}}));
    CHECK((screenSizeRows({{1920, 1080}}, room, {1920, 1080}) == Sizes{{1920, 1080}, {2560, 1440}}));
    CHECK((screenSizeRows({{1920, 1080}}, room, {3000, 1500}) == Sizes{{1920, 1080}, {2560, 1440}}));
}

}

std::vector<Test> windowSizeTests() {
    return {
        {"the player's window size is kept once it rests", thePlayersSizeIsKeptOnceItRests},
        {"a maximized window is told apart", aMaximizedWindowIsToldApart},
        {"other window sizes are not the player's", otherSizesAreNotThePlayers},
        {"own window sizes are listed and kept apart", ownSizesAreListedAndKeptApart},
    };
}
