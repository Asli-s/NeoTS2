// UI scripts and layout, logs and crash reports.
#include "test_support.hpp"

#include "../app/click_gate.hpp"
#include "../app/edit_history.hpp"
#include "../app/edit_text.hpp"
#include "../app/loading_screen.hpp"
#include "../app/placement_errors.hpp"
#include "../app/popup_layout.hpp"
#include "../app/saving_popup.hpp"

#include "content/college_marks.hpp"
#include "sim/cheats.hpp"
#include "ui/accelerators.hpp"
#include "ui/animated_bitmap.hpp"
#include "ui/drag_arrow.hpp"
#include "ui/scroll_bar.hpp"
#include "ui/tip_layout.hpp"
#include "ui/world_tip.hpp"

namespace {

// A hover tip goes above its button when there is room, centred and kept 16 pixels inside the
// screen. Near the top it goes below, and at a side edge beside the button.
void tipsArePlacedAsTheGame() {
    using ts2::ui::placeTip;
    const std::array<int, 2> hd{1920, 1080};
    const auto is = [](ts2::ui::TipBox b, int x, int y, int w, int h) { return b.x == x && b.y == y && b.w == w && b.h == h; };
    CHECK(is(placeTip(384, 866, 122, 48, hd), 323, 810, 122, 48));  // a three-line want tip, as the game placed it
    CHECK(is(placeTip(26, 659, 74, 24, hd), 16, 627, 74, 24));      // held 16 pixels in from the left
    CHECK(is(placeTip(1910, 500, 74, 24, hd), 1828, 488, 74, 24));  // at the right edge: to the left
    CHECK(is(placeTip(18, 500, 74, 24, hd), 26, 488, 74, 24));      // at the left edge: to the right
    CHECK(is(placeTip(500, 30, 74, 24, hd), 463, 38, 74, 24));      // near the top: below
    CHECK(is(placeTip(500, 500, 10, 4, hd), 491, 483, 18, 9));      // the frame's smallest box
    // A tip over a Sim in the world keeps 28 pixels from its spot and 8 from the screen's top left.
    const std::array<int, 4> world{8, 8, 1904, 1064};
    CHECK(is(placeTip(1200, 500, 120, 23, world, 28), 1140, 449, 120, 23));
    CHECK(is(placeTip(30, 500, 120, 23, world, 28), 8, 449, 120, 23));
    CHECK(is(placeTip(1200, 40, 120, 23, world, 28), 1140, 68, 120, 23));  // near the top: below
}

// The balloon over a spot of the lot goes above its spot, below it near the top, left of it at the
// right edge and right of it near the left edge. The text is 145 by 11 on a 1697 by 902 screen.
void worldTipsAreLaidOutAsTheGame() {
    using ts2::ui::layoutWorldTip;
    const std::array<int, 4> bounds{8, 8, 1681, 886};
    const auto above = layoutWorldTip(780, 468, 145, 11, bounds, 16);
    CHECK(above.side == 1 && above.window == (std::array<int, 4>{698, 416, 863, 464}) && above.box == (std::array<int, 4>{698, 416, 863, 440}) &&
          above.arrow == (std::array<int, 4>{772, 432, 788, 464}) && above.textX == 12 && above.textY == 6);
    const auto edge = layoutWorldTip(1664, 80, 145, 11, bounds, 16);
    CHECK(edge.side == 1 && edge.box == (std::array<int, 4>{1516, 28, 1681, 52}) && edge.arrow == (std::array<int, 4>{1649, 44, 1665, 76}));
    const auto below = layoutWorldTip(0, 0, 145, 11, bounds, 16);
    CHECK(below.side == 3 && below.window == (std::array<int, 4>{8, 4, 173, 52}) && below.box == (std::array<int, 4>{8, 28, 173, 52}) &&
          below.arrow == (std::array<int, 4>{24, 4, 40, 36}) && below.textY == 30);
    const auto left = layoutWorldTip(1669, 80, 145, 11, bounds, 16);
    CHECK(left.side == 0 && left.window == (std::array<int, 4>{1476, 64, 1665, 96}) && left.box == (std::array<int, 4>{1476, 64, 1641, 96}) &&
          left.arrow == (std::array<int, 4>{1633, 72, 1665, 88}) && left.textX == 12 && left.textY == 10);
    const auto right = layoutWorldTip(15, 400, 145, 11, bounds, 16);
    CHECK(right.side == 2 && right.box[0] == 43 && right.arrow == (std::array<int, 4>{19, 392, 51, 408}));
    // The window's picture is its size, with the arrow's tip cell copied in.
    ts2::ui::WorldTipLayout small = above;
    ts2::tga::Pixels sheet{80, 80, std::vector<std::uint8_t>(80 * 80 * 4, 0)};
    sheet.rgba[(static_cast<std::size_t>(63) * 80 + 72) * 4 + 3] = 200;  // in the down arrow's lower cell
    const auto drawn = ts2::ui::drawWorldTip(sheet, small);
    CHECK(drawn.width == 165 && drawn.height == 48);
    CHECK(drawn.rgba[(static_cast<std::size_t>(16 + 31) * 165 + 74 + 8) * 4 + 3] == 200);
}

// Placement error codes give their line of the placement error strings, and the codes about where an
// object may stand give its own list.
void placementErrorsReadAsTheGame() {
    const auto text = [](std::uint32_t table, std::uint32_t line) -> std::string {
        if (table == 0x89 && line == 0x5B) return "Must place in one of these places:";
        if (table == 0x89 && line == 0x5C) return "\r   * ";
        if (table == 0xAD && line == 1) return "on terrain";
        if (table == 0xAD && line == 2) return "on floor";
        if (table == 0xAE && line == 0x0A) return "Must place on counter";
        return std::to_string(table) + ":" + std::to_string(line);
    };
    CHECK(app::placementErrorText(text, 0x8F, 0x0001, 0x0003) == "Must place in one of these places:\r   * on floor\r   * on terrain");
    CHECK(app::placementErrorText(text, 0x19, 0x0008, 0x0003) == "Must place on counter");  // data 4 without the floor bit: one surface
    CHECK(app::placementErrorText(text, 0x0C, 0, 0) == "137:11");                           // Can't intersect other objects
    CHECK(app::placementErrorText(text, 0x08, 0, 0) == "137:7");                            // Can't intersect wall
    CHECK(app::placementErrorText(text, 0x7C, 0, 0).empty());
    CHECK(app::placementErrorLine(0x05) == 1 && app::placementErrorLine(0x9A) == 0x69 && app::placementErrorLine(0x26) == 0x25);
}

// A tip's text is taken apart as the game takes it: the Fitness tip names its popup script, five
// separators add the extra field, "L" asks for the large tip, and text without '|' is all title.
void tipTextsSplitAsTheGame() {
    using Mode = ts2::ui::TipText::Mode;
    const auto fitness = ts2::ui::splitTip("Fitness|Sims need to exercise.|||0x4906501f");
    CHECK(fitness.title == "Fitness" && fitness.body == "Sims need to exercise." && fitness.mode == Mode::Popup &&
          fitness.popup == 0x4906501F && fitness.picture1 == 0 && fitness.picture2 == 0);
    const auto extra = ts2::ui::splitTip("A|B|C|ab|cd|0x10");
    CHECK(extra.extra == "C" && extra.picture1 == 0xAB && extra.picture2 == 0xCD && extra.popup == 0x10);
    const auto large = ts2::ui::splitTip("Hand Tool|Use the Hand Tool.|||L");
    CHECK(large.mode == Mode::Large && large.body == "Use the Hand Tool.");
    const auto plain = ts2::ui::splitTip("Rotate");
    CHECK(plain.title == "Rotate" && plain.body.empty() && plain.mode == Mode::Box);
    CHECK(ts2::ui::splitTip("Title|Body").mode == Mode::Box && ts2::ui::splitTip("Title|Body|||").mode == Mode::Box);
    CHECK(ts2::ui::hexNumber(" 0x1Fz") == 0x1Fu && !ts2::ui::hexNumber("zz") && !ts2::ui::hexNumber(""));
}

// Up to 12 entries share one pie. With more, each page shows "More..." and 11 of them, and the last
// page's "More..." goes back to the first.
// While a scene loads, presses are dropped and so are their releases, even once loading has ended.
// A button pressed before loading keeps its release, and other buttons aren't touched.
void clicksAreDroppedWhileLoading() {
    app::ClickGate gate;
    constexpr unsigned kLeft = 0, kRight = 2;
    CHECK(!gate.drops(true, kLeft, false) && !gate.drops(false, kLeft, false));  // not loading
    CHECK(!gate.drops(true, kRight, false));
    CHECK(gate.drops(true, kLeft, true));    // pressed while loading
    CHECK(!gate.drops(false, kRight, true));  // pressed before loading
    CHECK(gate.drops(false, kLeft, false));   // released after loading ended
    CHECK(!gate.drops(true, kLeft, false) && !gate.drops(false, kLeft, false));  // the next click goes through
    CHECK(!gate.drops(true, 99, true));       // a button past the 8 it tracks goes through
}

void popupsMoveOffTheirButton() {
    using app::clearOfButton;
    using Place = std::array<int, 2>;
    CHECK((clearOfButton({494, 0, 800, 227}, {500, 144, 580, 224}) == Place{494, 224}));
    CHECK((clearOfButton({494, 0, 800, 227}, {500, 200, 580, 280}) == Place{194, 0}));
    CHECK((clearOfButton({494, 150, 800, 200}, {500, 144, 580, 224}) == Place{494, 224}));
    CHECK((clearOfButton({580, 0, 886, 227}, {500, 144, 580, 224}) == Place{580, 0}));
    CHECK((clearOfButton({50, 0, 356, 100}, {60, 50, 140, 130}) == Place{-246, 0}));
}

void piePagesHoldElevenAndMore() {
    namespace pie = ts2::ui::pie;
    auto same = [](const pie::Page& p, std::size_t first, std::size_t count, bool more, std::size_t next) {
        return p.first == first && p.count == count && p.more == more && p.next == next;
    };
    CHECK(same(pie::page(0, 0), 0, 0, false, 0));
    CHECK(same(pie::page(12, 0), 0, 12, false, 0));
    CHECK(same(pie::page(13, 0), 0, 11, true, 11));
    CHECK(same(pie::page(13, 11), 11, 2, true, 0));
    CHECK(same(pie::page(30, 11), 11, 11, true, 22));
    CHECK(same(pie::page(30, 22), 22, 8, true, 0));
    CHECK(same(pie::page(22, 11), 11, 11, true, 0));  // a full later page: its "More..." goes back
    CHECK(same(pie::page(5, 40), 5, 0, true, 0));     // past the end: nothing but "More..."
}

// The pie menu's items go round the mouse clockwise from the top, their knobs 68 pixels out, the
// knob's side and the pill's place set by the item's angle. The menu stays on screen.
void pieItemsGoRoundTheCentre() {
    namespace pie = ts2::ui::pie;
    const std::vector<int> one{40};
    auto menu = pie::layout(500, 400, one, 16, 250, 370, 1920, 1080);
    CHECK(menu.items.size() == 1 && menu.items[0].shape == pie::Shape::Below);
    CHECK(menu.items[0].knobX == 500 && menu.items[0].knobY == 332);
    // Text 40 wide: two middles of (40 - 35) / 2, the stalk and two caps, 48 above the knob.
    CHECK(menu.items[0].rect.w == 16 + 2 + 35 + 2 + 16 && menu.items[0].rect.x == 500 - 71 / 2 && menu.items[0].rect.y == 332 - 48);

    const std::vector<int> two{40, 60};
    menu = pie::layout(500, 400, two, 16, 250, 370, 1920, 1080);
    CHECK(menu.items[1].shape == pie::Shape::Above && menu.items[1].knobY == 468 && menu.items[1].rect.y == 468 - 21);
    CHECK(menu.items[1].textY == (42 - 16) / 2 + 26);

    const std::vector<int> seven{50, 50, 50, 50, 50, 50, 50};
    menu = pie::layout(500, 400, seven, 16, 250, 370, 1920, 1080);
    const pie::Shape shapes[] = {pie::Shape::Below, pie::Shape::LeftSide, pie::Shape::LeftSide, pie::Shape::LeftLower,
                                 pie::Shape::RightLower, pie::Shape::RightSide, pie::Shape::RightSide};
    for (std::size_t i = 0; i < 7; ++i) {
        CHECK(menu.items[i].shape == shapes[i]);
    }
    // A knob on the left: the item starts 14 left of it and is the text plus 54 wide, text at 38.
    CHECK(menu.items[1].rect.x == menu.items[1].knobX - 14 && menu.items[1].rect.w == 104 && menu.items[1].textX == 38);
    CHECK(menu.items[5].rect.x == menu.items[5].knobX + 14 - 104 && menu.items[5].textX == 16);

    // Over an item it is picked. Near the centre or far away nothing is. Elsewhere the nearest direction is.
    CHECK(pie::pick(menu, menu.items[1].rect.x + 60, menu.items[1].rect.y + 20) == std::optional<std::size_t>(1));
    CHECK(!pie::pick(menu, 510, 410));
    CHECK(!pie::pick(menu, 1900, 1000));
    CHECK(pie::pick(menu, 500, 340) == std::optional<std::size_t>(0));
    // A stalked item is only its pill and knob: not the corners beside its stalk.
    const auto& top = menu.items[0];
    CHECK(pie::over(top, top.rect.x + 1, top.rect.y + 1) && pie::over(top, top.knobX, top.rect.y + pie::kStalkHeight - 1));
    CHECK(!pie::over(top, top.rect.x + 1, top.rect.y + pie::kStalkHeight - 1));
    // With one item at the top, the mouse below the centre picks nothing.
    const std::vector<int> lone{40};
    const auto single = pie::layout(500, 400, lone, 16, 250, 370, 1920, 1080);
    CHECK(!pie::pick(single, 500, 500) && pie::pick(single, 560, 380) == std::optional<std::size_t>(0));

    // Opened at the screen's corner, the whole menu moves back on, 1 pixel in.
    menu = pie::layout(5, 5, seven, 16, 250, 370, 1920, 1080);
    CHECK(menu.bounds.x == 1 && menu.bounds.y == 1 && menu.centreX > 5 && menu.centreY > 5);
}

// An item's icons widen its pill's middle by their width less the end cap they cover. They sit at the
// pill's left end when its knob is on the right, the text after them, and at its right end otherwise,
// where a stalked item's text moves from the middle to after the left cap.
void pieItemIconsWidenThePill() {
    namespace pie = ts2::ui::pie;
    const std::vector<int> seven{50, 50, 50, 50, 50, 50, 50};
    const std::vector<int> icons{28, 28, 0, 0, 0, 28, 0};
    const auto menu = pie::layout(500, 400, seven, 16, 250, 370, 1920, 1080, icons);
    // Knob below: middles of (50 + 28 - 16 - 35) / 2 = 13, the ring at the right end.
    CHECK(menu.items[0].rect.w == 16 + 13 + 35 + 13 + 16 && menu.items[0].iconsX == 93 - 28 && menu.items[0].textX == 16);
    // Knob on the left: 50 + 28 - 16 wide in the middle, the ring over the right end.
    CHECK(menu.items[1].rect.w == 38 + 62 + 16 && menu.items[1].iconsX == 116 - 28 && menu.items[1].textX == 38);
    CHECK(menu.items[2].rect.w == 104 && menu.items[2].textX == 38);
    // Knob on the right: the ring at the left end and the text after it.
    CHECK(menu.items[5].rect.w == 116 && menu.items[5].iconsX == 0 && menu.items[5].textX == 28);
    CHECK(menu.items[5].rect.x == menu.items[5].knobX + 14 - 116);
}

// A UI script: windows with their attributes, quoted text with entities, lists and keys, and a
// window's children.
void uiScriptsParse() {
    const std::string_view script =
        "# Generated by UI editor\r\n"
        "<LEGACY clsid=GZWinGen iid=IGZWinGen id=0xcda360ce area=(137,85,839,647) caption=\"Main menu\" winflag_visible=yes >\r\n"
        "<CHILDREN>\r\n"
        "   <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x000000a2 area=(-26,19,91,72) caption=\"Say &quot;hi&quot; &amp; go\" "
        "image={499db772,ccc30090} captionres={7f3a262a,00840025} winflag_visible=no >\r\n"
        "   <CHILDREN>\r\n"
        "      <LEGACY clsid=GZWinText iid=IGZWinText area=(0,0,10,10) >\r\n"
        "   </CHILDREN>\r\n"
        "</CHILDREN>\r\n"
        "<LEGACY clsid=GZWinBMP iid=IGZWinBMP area=(0,0,1,1) >\r\n";
    const auto windows = ts2::ui::parse(script);
    CHECK(windows.size() == 2 && windows[0].children.size() == 1 && windows[0].children[0].children.size() == 1);
    // Windows nested far deeper than any of the game's scripts are refused rather than overflowing
    // the stack.
    std::string deep;
    for (int i = 0; i < 10000; ++i) {
        deep += "<LEGACY clsid=GZWinGen >\r\n<CHILDREN>\r\n";
    }
    bool refused = false;
    try {
        ts2::ui::parse(deep);
    } catch (const std::exception&) {
        refused = true;
    }
    CHECK(refused);
    const auto& root = windows[0];
    CHECK(root.text("iid") == "IGZWinGen" && root.number("id") == 0xcda360ceu && root.flag("winflag_visible"));
    CHECK((root.list("area") == std::vector<std::int64_t>{137, 85, 839, 647}));
    const auto& button = root.children[0];
    CHECK(button.text("caption") == "Say \"hi\" & go" && !button.flag("winflag_visible"));
    CHECK((button.list("area") == std::vector<std::int64_t>{-26, 19, 91, 72}));
    CHECK((button.list("image") == std::vector<std::int64_t>{0x499db772, 0xccc30090}));
    CHECK((button.list("captionres") == std::vector<std::int64_t>{0x7f3a262a, 0x00840025}));  // leakcheck: ok
    CHECK(windows[1].text("iid") == "IGZWinBMP" && !windows[1].get("caption"));
}

// The run's log: every line in its file, the last kRecentLines kept in memory (cut to fit), and only the last
// ten logs kept in its folder.
void logKeepsItsLinesAndFiles() {
    namespace fs = std::filesystem;
    ts2::diag::reset();
    const fs::path folder = fs::temp_directory_path() / ("neots2-log-test-" + std::to_string(std::random_device{}()));
    fs::create_directories(folder);
    for (int i = 0; i < 12; ++i) {  // older runs' logs
        std::ofstream(folder / ("neots2-20000101-0000" + std::to_string(10 + i) + ".log")) << "old";
    }
    CHECK(ts2::diag::open(folder, "NeoTS2 test"));
    ts2::diag::step("lot opened");
    ts2::diag::error(std::string(400, 'x'));
    std::size_t logs = 0;
    for (const auto& e : fs::directory_iterator(folder)) {
        logs += e.path().filename().string().rfind("neots2-", 0) == 0 ? 1 : 0;
    }
    CHECK(logs == ts2::diag::kKeptLogs && fs::exists(ts2::diag::file()));
    std::string text;
    {
        std::ifstream in(ts2::diag::file());
        text.assign(std::istreambuf_iterator<char>(in), {});
    }
    CHECK(text.rfind("NeoTS2 test\n", 0) == 0 && text.find("step: lot opened") != std::string::npos);
    CHECK(text.find(std::string(400, 'x')) != std::string::npos);  // whole in the file
    auto recent = ts2::diag::recentLines();
    CHECK(recent.size() == 2 && recent[0].find("lot opened") != std::string::npos && recent[1].size() < ts2::diag::kLineLength);
    // 36 more lines than are kept: the oldest 36 go.
    const std::size_t written = ts2::diag::kRecentLines + 36;
    for (std::size_t i = 0; i < written; ++i) {
        ts2::diag::info("line " + std::to_string(i));
    }
    recent = ts2::diag::recentLines();
    CHECK(recent.size() == ts2::diag::kRecentLines && recent.front().find("line 36") != std::string::npos &&
          recent.back().find("line " + std::to_string(written - 1)) != std::string::npos);
    char small[10];
    CHECK(ts2::diag::recentLines(small, sizeof small) == 9 && small[9] == '\0');
    ts2::diag::reset();

    // The user's own folder is written as %USERPROFILE% in the header and the lines, and their
    // name as a folder elsewhere as %USERNAME%.
    ts2::diag::hideUser({"C:\\Users\\Sam", {"Sam"}});  // a made-up user, leakcheck: ok
    CHECK(ts2::diag::open(folder, "command line: \"C:\\Users\\Sam\\NeoTS2\\neots2.exe\" \"D:\\SAM\\saves\""));  // leakcheck: ok
    ts2::diag::info("save folder C:/users/sam/Documents/EA Games and C:\\Users\\Samantha");  // leakcheck: ok
    {
        std::ifstream in(ts2::diag::file());
        text.assign(std::istreambuf_iterator<char>(in), {});
    }
    CHECK(text.find("Sam\\") == std::string::npos && text.find("sam/") == std::string::npos);
    CHECK(text.find("\"%USERPROFILE%\\NeoTS2\\neots2.exe\" \"D:\\%USERNAME%\\saves\"") != std::string::npos &&
          text.find("%USERPROFILE%/Documents/EA Games and C:\\Users\\Samantha") != std::string::npos);  // leakcheck: ok
    CHECK(ts2::diag::recentLines().back().find("%USERPROFILE%/Documents") != std::string::npos);
    ts2::diag::reset();
    std::error_code ec;
    fs::remove_all(folder, ec);
}

// A crash report names what happened and where. Its issue link keeps to module names and offsets
// (no folders, no log lines) and stays short enough for a browser.
void crashReportsSayWhatHappened() {
    using namespace ts2::diag;
    CHECK(exceptionName(0xC0000005) == "access violation" && exceptionName(0xC00000FD) == "stack overflow");
    CHECK(exceptionName(0x123) == "exception 0x123");
    CHECK(exceptionName(0xE0000005) == "closing took too long");
    CHECK(fileName("D:\\Profiles\\Me\\neots2.exe") == "neots2.exe" && fileName("a/b/c.cpp:3") == "c.cpp:3" && fileName("x") == "x");
    // Message text is broken between words, keeping its own breaks. A long path keeps a line.
    CHECK(wrapped("Something went wrong inside NeoTS2.", 16) == "Something went\nwrong inside\nNeoTS2.");
    CHECK(wrapped("ab cd\n\nThe report:\n/home/sam/a-very-long-folder x", 10) == "ab cd\n\nThe\nreport:\n/home/sam/a-very-long-folder\nx");  // a made-up user, leakcheck: ok
    CHECK(wrapped("\xC3\xA9\xC3\xA9\xC3\xA9 abc", 7) == "\xC3\xA9\xC3\xA9\xC3\xA9 abc" && wrapped("", 10).empty());
    CHECK(linkEncoded("a b&c/\xC3\xA9") == "a%20b%26c%2F%C3%A9");
    Crash crash;
    crash.version = "abc1234";
    crash.kind = exceptionName(0xC0000005);
    crash.code = 0xC0000005;
    crash.where = {"neots2.exe", 0x4a955, "app::crash::test", "crash_handler.cpp:318"};
    for (int i = 0; i < 40; ++i) {
        crash.stack.push_back({"D:\\Profiles\\Me\\Games\\NeoTS2\\neots2.exe", 0x1000u + i, "app::f" + std::to_string(i),
                               "D:\\Profiles\\Me\\src\\file.cpp:" + std::to_string(i)});
    }
    const std::string text = crashText(crash, {"12:00:00.000 step: lot opened"});
    CHECK(text.find("Version: abc1234") != std::string::npos && text.find("access violation (0xc0000005)") != std::string::npos);
    CHECK(text.find("neots2.exe+0x4a955  app::crash::test  (crash_handler.cpp:318)") != std::string::npos);
    CHECK(text.find("step: lot opened") != std::string::npos && text.find("Nothing is sent anywhere") != std::string::npos);
    const std::string link = issueLink(crash);
    CHECK(link.rfind(std::string(kIssuesPage) + "?title=", 0) == 0 && link.size() <= 2000);
    CHECK(link.find("abc1234") != std::string::npos && link.find("Users") == std::string::npos && link.find("lot%20opened") == std::string::npos);
}

// A run that ended without a word is told from what Windows noted in its event log: the fields of
// its "Application Error" event, and the crash they amount to.
void unexpectedExitsSayWhatWindowsNoted() {
    using namespace ts2::diag;
    const auto fields = eventFields("<EventData><Data Name='AppName'>neots2.exe</Data><Data Name='ExceptionCode'>c0000409</Data>"
                                    "<Data Name=\"FaultingOffset\">000000000004c172</Data><Data Name='PackageFullName'></Data>"
                                    "<Data Name='Empty'/><Data Name='ModuleName'>neots2.exe</Data></EventData>");
    CHECK(fields.size() == 5 && fields.at("AppName") == "neots2.exe" && fields.at("FaultingOffset") == "000000000004c172");
    CHECK(fields.at("PackageFullName").empty() && !fields.count("Empty"));
    CHECK(eventFields("<Data Name='broken").empty() && eventFields("").empty());

    UnexpectedExit exit;
    exit.version = "abc1234";
    exit.started = "2026-10-12 21:12:10";
    const Crash none = crashOf(exit);
    CHECK(none.kind == "closed unexpectedly" && none.code == 0 && none.version == "abc1234");
    CHECK(unexpectedExitText(exit, {"21:12:10.142 step: lot opened"}).find("Windows noted no crash") != std::string::npos);
    exit.windows = fields;
    const Crash noted = crashOf(exit);
    CHECK(noted.code == 0xC0000409 && noted.where.module == "neots2.exe" && noted.where.offset == 0x4c172);
    CHECK(noted.kind == exceptionName(0xC0000409));
    const std::string text = unexpectedExitText(exit, {"21:12:10.142 step: lot opened"});
    CHECK(text.find("Where: neots2.exe+0x4c172") != std::string::npos && text.find("step: lot opened") != std::string::npos);
    CHECK(text.find("Nothing is sent anywhere") != std::string::npos);
    exit.windows["ExceptionCode"] = "not hex";
    CHECK(crashOf(exit).code == 0);  // nonsense is left out, not thrown
    CHECK(issueLink(noted).find("Users") == std::string::npos);
    // With nothing known, the issue says only that, and asks for the one file there is.
    const std::string bare = issueLink(none, false);
    CHECK(bare.find(linkEncoded("Crash: closed unexpectedly (abc1234)")) != std::string::npos);
    CHECK(bare.find("Stack") == std::string::npos && bare.find("neots2.dmp") == std::string::npos && bare.find("crash.txt") != std::string::npos);
    // A run closed while its window didn't respond.
    UnexpectedExit stuck;
    stuck.started = "2026-10-12 21:12:10";
    stuck.hung = true;
    CHECK(crashOf(stuck).kind == "stopped responding" && crashOf(stuck).code == kStoppedResponding);
    const std::string stuckText = unexpectedExitText(stuck, {"21:12:10.142 step: lot opened"});
    CHECK(stuckText.rfind("NeoTS2 stopped responding", 0) == 0 && stuckText.find("Windows noted") == std::string::npos);
    CHECK(stuckText.find("step: lot opened") != std::string::npos);
    // A crash the crash catcher caught (Linux and macOS) says it crashed, with its dump beside it.
    UnexpectedExit caught;
    caught.version = "abc1234";
    caught.started = "2026-10-12 21:12:10";
    caught.caught = true;
    const std::string caughtText = unexpectedExitText(caught, {"21:12:10.142 step: lot opened"});
    CHECK(crashOf(caught).kind == "crash" && caughtText.rfind("NeoTS2 had to close", 0) == 0);
    CHECK(caughtText.find("Version: abc1234") != std::string::npos && caughtText.find("step: lot opened") != std::string::npos);
}

// The pieces of sending a report: a stored zip (checked against the standard CRC and its own
// directory), the upload link read from BugSplat's JSON, and the form the upload is committed with.
void reportUploadPieces() {
    using namespace ts2::diag;
    const std::string check = "123456789";
    CHECK(crc32(reinterpret_cast<const std::uint8_t*>(check.data()), check.size()) == 0xCBF43926u);
    const auto z = zip({{"neots2.dmp", {1, 2, 3}}, {"crash.txt", {'h', 'i'}}});
    auto u32 = [&](std::size_t at) { return z[at] | z[at + 1] << 8 | z[at + 2] << 16 | static_cast<std::uint32_t>(z[at + 3]) << 24; };
    CHECK(z.size() > 22 && u32(0) == 0x04034B50u && u32(z.size() - 22) == 0x06054B50u);
    CHECK(z[z.size() - 22 + 10] == 2);  // two files
    CHECK(std::string(z.begin() + 30, z.begin() + 40) == "neots2.dmp" && z[40] == 1 && z[42] == 3);
    CHECK(zip({}).empty());
    std::ofstream(std::filesystem::temp_directory_path() / "neots2-zip-test.zip", std::ios::binary)
        .write(reinterpret_cast<const char*>(z.data()), static_cast<std::streamsize>(z.size()));

    // As JSON writes a link: slashes escaped, & as &.
    const std::string reply = "{\"status\":\"success\",\"url\":\"https:\\/\\/s3.example.com\\/a?x=1\\u0026y=2\"}";
    CHECK(jsonString(reply, "url") == "https://s3.example.com/a?x=1&y=2");
    CHECK(jsonString(R"({"note":"url", "url" : "b"})", "url") == "b");  // the key's text in a value isn't the key
    CHECK(jsonString(R"({"url":12})", "url").empty() && jsonString(R"({"url":"cut)", "url").empty() && jsonString("", "url").empty());

    const std::string form = formBody({{"appName", "NeoTS2"}, {"md5", "abc"}}, "XYZ");
    CHECK(form == "--XYZ\r\nContent-Disposition: form-data; name=\"appName\"\r\n\r\nNeoTS2\r\n"
                  "--XYZ\r\nContent-Disposition: form-data; name=\"md5\"\r\n\r\nabc\r\n--XYZ--\r\n");
    // Files come after the fields, as bytes (a zero byte included).
    // A long log keeps its start and end, cut at whole lines. A short one, or one without lines, is kept.
    const auto shortened = [](std::string_view log, std::size_t head, std::size_t tail) {
        const auto out = shortenedLog({log.begin(), log.end()}, head, tail);
        return std::string(out.begin(), out.end());
    };
    CHECK(shortened("one\ntwo\nthree\nfour\n", 5, 7) == "one\n(the middle of this log is left out)\nfour\n");
    CHECK(shortened("one\ntwo\n", 4, 4) == "one\ntwo\n" && shortened("", 4, 4).empty() && shortened("one\ntwo\n", 100, 0) == "one\ntwo\n");
    CHECK(shortened("abcdefgh", 2, 2) == "ab(the middle of this log is left out)\ngh");
    // What a player writes about a problem comes back as they wrote it, lines and all.
    const std::string problem = problemText("The Sims are gone.\n\nVersion: none", "0.4.2+abc", "2026-12-20 12:00:00");
    CHECK(problem.find("\nVersion: 0.4.2+abc\n") != std::string::npos && problemDescription(problem) == "The Sims are gone.\n\nVersion: none");
    CHECK(problemDescription("A problem in NeoTS2\r\n\r\nVersion: 1\r\n\r\nDescription:\r\nOne\r\nTwo\r\n") == "One\nTwo");
    using Field = std::pair<std::string, std::string>;
    CHECK(contactField(" sim@example.com\r\n") == Field("email", "sim@example.com") && contactField("\n ") == Field());
    CHECK(contactField("@simmer") == Field("user", "@simmer") && contactField("u/simmer on Reddit").first == "user");
    CHECK(contactField("a@b").first == "user" && contactField("a@b@c.com").first == "user" && contactField("a@b.").first == "user");
    using Bytes = std::vector<std::uint8_t>;
    CHECK(ts2::diag::isText({}) && ts2::diag::isText(Bytes{'H', 'i', 0xC3, 0xA9, '\n'}) && ts2::diag::isText(Bytes{0xFF, 0xFE, 'H', 0}));
    CHECK(!ts2::diag::isText(Bytes{'M', 'Z', 0, 1}) && !ts2::diag::isText(Bytes{'H', 0}) && !ts2::diag::isText(Bytes{0xFE, 0xFF, 0, 'H'}));
    const std::string withFile = formBody({{"product", "NeoTS2"}}, {{"upload_file_minidump", "neots2.dmp", {'M', 0, 'D'}}}, "XYZ");
    CHECK(withFile == std::string("--XYZ\r\nContent-Disposition: form-data; name=\"product\"\r\n\r\nNeoTS2\r\n"
                                  "--XYZ\r\nContent-Disposition: form-data; name=\"upload_file_minidump\"; filename=\"neots2.dmp\"\r\n"
                                  "Content-Type: application/octet-stream\r\n\r\nM") +
                          '\0' + "D\r\n--XYZ--\r\n");
}

// Reports write the user's own folder as %USERPROFILE%: any case, either slash, whole folder names
// only, everywhere it appears.
void reportsDontNameTheUser() {
    using ts2::diag::withoutUserFolder;
    const std::string user = "D:\\Profiles\\Sam";
    CHECK(withoutUserFolder("logging to D:\\Profiles\\Sam\\Documents\\NeoTS2\\logs\\a.log", user) ==
          "logging to %USERPROFILE%\\Documents\\NeoTS2\\logs\\a.log");
    CHECK(withoutUserFolder("d:/profiles/sam/Desktop and \"D:\\Profiles\\Sam\"", user) == "%USERPROFILE%/Desktop and \"%USERPROFILE%\"");
    CHECK(withoutUserFolder("D:\\Profiles\\Sam2\\x and D:\\Profiles\\Sam.old", user) == "D:\\Profiles\\Sam2\\x and D:\\Profiles\\Sam.old");
    CHECK(withoutUserFolder("D:\\Profiles\\Sam\\", "D:\\Profiles\\Sam\\") == "%USERPROFILE%\\");  // given with a slash at its end
    CHECK(withoutUserFolder("C:\\Games", "C:") == "C:\\Games" && withoutUserFolder("text", "") == "text");

    // Their name is left out where it is a whole folder name in a path, anywhere.
    const ts2::diag::User sam{user, {"Sam"}};
    CHECK(ts2::diag::withoutUser("E:\\sam\\NeoTS2 and /mnt/Sam and D:\\Profiles\\Sam\\x", sam) ==
          "E:\\%USERNAME%\\NeoTS2 and /mnt/%USERNAME% and %USERPROFILE%\\x");
    CHECK(ts2::diag::withoutUser("Sam's lot, E:\\Samantha\\x and E:\\Games\\Sam2", sam) == "Sam's lot, E:\\Samantha\\x and E:\\Games\\Sam2");

    // In a dump, the name becomes underscores in 8-bit and UTF-16 paths, keeping every length.
    std::vector<std::uint8_t> dump;
    for (const char c : std::string_view("E:\\SAM\\neots2.exe|Sam|E:\\Samantha")) {
        dump.push_back(static_cast<std::uint8_t>(c));
    }
    for (const char c : std::string_view("C:/sam/x")) {
        dump.push_back(static_cast<std::uint8_t>(c));
        dump.push_back(0);
    }
    const std::size_t size = dump.size();
    CHECK(ts2::diag::maskUser(dump, sam) && dump.size() == size);
    CHECK(std::string(dump.begin(), dump.begin() + 33) == "E:\\___\\neots2.exe|Sam|E:\\Samantha");
    CHECK(dump[33 + 6] == '_' && dump[33 + 7] == 0 && dump[33 + 10] == '_' && dump[33 + 12] == '/');
    CHECK(!ts2::diag::maskUser(dump, sam) && !ts2::diag::maskUser(dump, ts2::diag::User{}));

    // A dump file is rewritten in place at its own size, and one over the limit is left alone.
    namespace fs = std::filesystem;
    const fs::path file = fs::temp_directory_path() / ("neots2-mask-test-" + std::to_string(std::random_device{}()) + ".dmp");
    std::ofstream(file, std::ios::binary) << "D:\\Sam\\a" << std::string(100, '\0');
    CHECK(!ts2::diag::maskUserInFile(file, sam, 10) && ts2::diag::maskUserInFile(file, sam, 1000));
    std::string back;
    {
        std::ifstream in(file, std::ios::binary);
        back.assign(std::istreambuf_iterator<char>(in), {});
    }
    CHECK(back.size() == 108 && back.substr(0, 8) == "D:\\___\\a");
    std::error_code ec;
    fs::remove(file, ec);
}

// A run's log file stops growing at its limit, with a line saying so. The recent lines go on.
void logFileStopsAtItsLimit() {
    namespace fs = std::filesystem;
    ts2::diag::reset();
    const fs::path folder = fs::temp_directory_path() / ("neots2-logcap-test-" + std::to_string(std::random_device{}()));
    CHECK(ts2::diag::open(folder, "header", 300));
    for (int i = 0; i < 40; ++i) {
        ts2::diag::info("line " + std::to_string(i));
    }
    const fs::path file = ts2::diag::file();
    std::string text;
    {
        std::ifstream in(file);
        text.assign(std::istreambuf_iterator<char>(in), {});
    }
    CHECK(text.find("(the log is full") != std::string::npos && text.find("line 39") == std::string::npos);
    CHECK(text.size() < 300 + 80);
    const auto recent = ts2::diag::recentLines();
    CHECK(!recent.empty() && recent.back().find("line 39") != std::string::npos);
    ts2::diag::reset();
    std::error_code ec;
    fs::remove_all(folder, ec);
}

// A warn-once line is written the first time its calling line is reached, with the file name only.
void warnOnceWritesOncePerLine() {
    ts2::diag::reset();
    for (int i = 0; i < 3; ++i) {
        ts2::diag::warnOnce("limit hit");
    }
    ts2::diag::warnOnce("other limit");
    const auto recent = ts2::diag::recentLines();
    CHECK(recent.size() == 2);
    CHECK(recent.size() == 2 && recent[0].find("limit hit (ui_and_diag_tests.cpp:") != std::string::npos);
    CHECK(recent.size() == 2 && recent[1].find("other limit (ui_and_diag_tests.cpp:") != std::string::npos);
    ts2::diag::reset();
}

// Timers count only while timings are on. A report takes the totals and starts over.
void timersCountWhileOn() {
    ts2::diag::setTimings(false);
    { ts2::diag::Timer t("test part"); }
    CHECK(ts2::diag::takeTimings().empty());
    ts2::diag::setTimings(true);
    { ts2::diag::Timer t("test part"); }
    { ts2::diag::Timer t("test part"); }
    const std::string report = ts2::diag::takeTimings();
    CHECK(report.find("test part: 2 calls") != std::string::npos);
    CHECK(ts2::diag::takeTimings().empty());
    ts2::diag::setTimings(false);
}

// Only names the program makes are cleaned up or read. Paths become UTF-8 text whatever the
// Windows language. Loads left running by a household change still count toward the limit.
void diagnosticsKeepToTheirOwnFiles() {
    using namespace ts2::diag;
    CHECK(isLogName("neots2-20261012-153000.log") && !isLogName("neots2-notes.log") && !isLogName("neots2-20261012-153000.log.bak"));
    CHECK(isReportFolderName("crash-20261012-153000") && isReportFolderName("crash-20261012-153000-unexpected-1234"));
    CHECK(!isReportFolderName("crash-course") && !isReportFolderName("crash-20261012-153000-unexpected-") &&
          isReportFolderName("problem-20261012-153000") && !isReportFolderName("problem-20261012-153000-unexpected-1") &&
          !isReportFolderName("crash-20261012-153000-old") && !isReportFolderName("Crash-20261012-153000"));
    CHECK(isMarkerName("running-1234.txt") && !isMarkerName("running-.txt") && !isMarkerName("running-12ab.txt") &&
          !isMarkerName("running-1234.txt.old"));
    CHECK(utf8(std::filesystem::path(L"D:\\Profiles\\Jos\u00e9\\\u4e2d\u6587")) == "D:\\Profiles\\Jos\xC3\xA9\\\xE4\xB8\xAD\xE6\x96\x87");

    std::promise<void> open;
    const std::shared_future<void> gate = open.get_future().share();
    ts2::content::TargetPictures pictures([gate](const std::filesystem::path&, std::uint32_t) -> std::optional<ts2::tga::Pixels> {
        gate.wait();
        return std::nullopt;
    });
    for (std::int16_t n = 1; n <= 4; ++n) {
        CHECK(pictures.load(n, "slow", 0x10));
    }
    pictures.clear();  // a new household while all four still load
    CHECK(!pictures.load(5, "slow", 0x10));
    open.set_value();
    bool loaded = false;
    for (int tries = 0; tries < 500 && !loaded; ++tries) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        loaded = pictures.load(5, "slow", 0x10);  // room again once the abandoned loads end
    }
    CHECK(loaded);
    for (int tries = 0; tries < 500 && pictures.loading() > 0; ++tries) {
        pictures.collect();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

// The game's font engine measures a Type 1 font from its ascender and descender in 16.16 fixed
// point: ITC Benguiat Gothic bold ('f' 714 high, 'g' 230 deep) at 12 pixels has its baseline 9
// below the line's top and lines 12 high, as read from the running game.
void typeOneLinesAsTheGameMeasures() {
    const auto twelve = ts2::ui::typeOneLine(714, -230, 1000, 12);
    CHECK(twelve.ascent == 9 && twelve.height == 12);
    const auto sixteen = ts2::ui::typeOneLine(714, -230, 1000, 16);
    CHECK(sixteen.ascent == 12 && sixteen.height == 16);
    // Lines past 28 high grow by one more.
    CHECK(ts2::ui::typeOneLine(714, -230, 1000, 28).height == 28);
    CHECK(ts2::ui::typeOneLine(714, -230, 1000, 29).height == 30);
    // Broken numbers stay in range.
    const auto broken = ts2::ui::typeOneLine(-40000, 40000, -5, 100000);
    CHECK(broken.height >= 1 && broken.height <= 4098 && broken.ascent >= -4096 && broken.ascent <= 4096);
}

// A TrueType font is measured from its horizontal header, with no extra pixel: the Thai font
// Phantok (ascender 3539, descender -1577, no line gap, 4096 units per em).
void trueTypeLinesAsTheGameMeasures() {
    const auto name = ts2::ui::trueTypeLine(3539, -1577, 0, 4096, 48);
    CHECK(name.ascent == 41 && name.height == 59);
    const auto body = ts2::ui::trueTypeLine(3539, -1577, 0, 4096, 14);
    CHECK(body.ascent == 12 && body.height == 17);
    // A line gap goes above the ascender. Each step rounds down, so 18 pixels come out as 17.
    CHECK(ts2::ui::trueTypeLine(800, -200, 1000, 1000, 10).ascent == 17);
    const auto broken = ts2::ui::trueTypeLine(-40000, 40000, 40000, -5, 100000);
    CHECK(broken.height >= 1 && broken.height <= 4096 && broken.ascent >= -4096 && broken.ascent <= 4096);
}

} // namespace

// The drag arrow keeps its picture unturned, and a quarter turn moves column 5, row 2 to column 2,
// row 26. Dark pixels stay transparent.
void dragArrowTurnsAboutItsMiddle() {
    std::vector<std::uint8_t> grey(32 * 32, 0);
    grey[2 * 32 + 5] = 200;
    grey[3 * 32 + 5] = 20;
    const auto still = ts2::ui::turnDragArrow(grey, 0.0f);
    CHECK(still.width == 32 && still.rgba[(2 * 32 + 5) * 4] == 200 && still.rgba[(2 * 32 + 5) * 4 + 3] == 255);
    CHECK(still.rgba[(3 * 32 + 5) * 4 + 3] == 0);
    const auto turned = ts2::ui::turnDragArrow(grey, 1.5707963f);
    CHECK(turned.rgba[(26 * 32 + 2) * 4] == 200 && turned.rgba[(26 * 32 + 2) * 4 + 3] == 255);
    CHECK(turned.rgba[(2 * 32 + 5) * 4 + 3] == 0);
}

// A want icon's glow and spin as the game played them: the glow rose a frame every 33 ms from 33 ms,
// held its last frame from 462 to about 1090 ms, fell back to its first frame by 1545 ms and ended at
// 1914 ms. The spin turned a frame every 33 ms for 1.5 s from a random frame.
void animatedBitmapsPlayAsTheGame() {
    const std::vector<std::string> glow{"kType=kAlphaFade", "kFrameRate=30", "kFrameCount=15", "kLoopCount=1", "kPingPong=true",
                                        "kLastFrameHold=600", "kFirstFrameHold=800", "kHideWhenDone=true"};
    ts2::ui::AnimatedBitmap a(glow, 40, 40);
    CHECK(a.play(0) && a.type() == ts2::ui::AnimatedBitmap::Type::AlphaFade && a.frames() == 15 && a.hideWhenDone());
    CHECK(a.at(0).frame == 0 && a.at(32).frame == 0 && a.at(33).frame == 1 && a.at(483).frame == 14);
    CHECK(a.at(1088).frame == 14 && a.at(1092).frame == 13 && a.at(1545).frame == 0);
    CHECK(!a.at(1913).done && a.at(1914).done && a.at(1914).frame == 0);
    CHECK(a.alpha(0) == 0 && a.alpha(7) == 127 && a.alpha(14) == 255);
    const std::vector<std::string> spin{"kFrameRate=30", "kDuration=1500", "kRandomStartFrame=true",
                                        "kAnimationSound=ui_wf_slotmachine_lp", "kEndSound=ui_wf_slotmachine_stop"};
    ts2::ui::AnimatedBitmap b(spin, 800, 40);
    CHECK(b.play(27) && b.frames() == 20 && b.at(0).frame == 7 && b.at(33).frame == 8 && b.at(429).frame == 0);
    CHECK(!b.at(1499).done && b.at(1500).done && b.at(1500).frame == 12);
    CHECK(b.animationSound() == "ui_wf_slotmachine_lp" && b.endSound() == "ui_wf_slotmachine_stop" && a.endSound().empty());
    const std::vector<std::string> sounding{"kStartSound=ui_wf_meterglow"};
    CHECK(ts2::ui::AnimatedBitmap(sounding, 80, 40).startSound() == "ui_wf_meterglow" && b.startSound().empty());
    ts2::ui::AnimatedBitmap still({}, 40, 40);
    CHECK(!still.play(0));
    // The menu's plumbob has no table: 31 frames of its window's width, 30 a second, over and over.
    ts2::ui::AnimatedBitmap plumbob({}, 2635, 85);
    CHECK(plumbob.play(0) && plumbob.frames() == 31 && plumbob.at(32).frame == 0 && plumbob.at(33).frame == 1);
    CHECK(plumbob.at(30 * 33).frame == 30 && plumbob.at(31 * 33).frame == 0 && !plumbob.at(100000).done);
}

// The game's scroll bar as the cheat window's output had it in the game: 44 lines with 13 shown on
// a bar 171 high, scrolled to the end, held its thumb at 139 with 31 positions and 4 pages.
void scrollBarStepsAsTheGame() {
    using Part = ts2::ui::ScrollBar::Part;
    ts2::ui::ScrollBar bar;
    bar.setHeight(171);
    bar.setLines(44, 13);
    CHECK(bar.lastPosition() == 31 && bar.position() == 0 && bar.thumbTop() == 16);
    CHECK(bar.setPosition(31) && bar.thumbTop() == 139);
    CHECK(bar.partAt(5) == Part::Up && bar.partAt(100) == Part::PageUp && bar.partAt(145) == Part::Thumb);
    CHECK(bar.partAt(160) == Part::Down);
    // An arrow moves a line at once and again each time more than 200 ms pass while it is held.
    CHECK(bar.press(5, 1000) && bar.position() == 30 && bar.pressed() == Part::Up);
    CHECK(!bar.tick(1200) && bar.tick(1201) && bar.position() == 29);
    // Off the arrow the press stops repeating.
    bar.move(100, true);
    CHECK(!bar.tick(1500) && bar.position() == 29);
    bar.release(100);
    CHECK(bar.pressed() == Part::None);
    // A page is the 32 positions over 4 pages.
    CHECK(bar.press(20, 2000) && bar.position() == 21);
    bar.release(20);
    // The thumb's middle follows the mouse: at 16 + 8 it is at the top, past the end at the bottom.
    CHECK(!bar.press(bar.thumbTop() + 3, 3000) && bar.pressed() == Part::Thumb);
    bar.move(24, true);
    CHECK(bar.position() == 0 && bar.thumbTop() == 16);
    bar.move(400, false);
    CHECK(bar.position() == 31 && bar.thumbTop() == 139);
    bar.release(78);
    CHECK(bar.position() == 14 && bar.pressed() == Part::None);
    // Nothing to scroll: the thumb stays at the top and the arrows do nothing.
    bar.setLines(5, 13);
    CHECK(bar.lastPosition() == 0 && bar.position() == 0 && bar.thumbTop() == 16 && !bar.press(5, 4000));
}

// The live panel's college marks: the GPA from the grade and its range, letter grades, honors and
// the class performance meter's gates, with MajorGlobals' and the Art major's shipped values.
void collegeMarksAreReadAsTheGame() {
    using namespace ts2::content;
    const GpaRange range = gpaRange("0,4");
    CHECK(range.min == 0 && range.max == 4 && range.pass == -1);
    CHECK(gpaRange("1,3,2").pass == 2);
    // The passing point lies outside "0,4", so the GPA runs straight from 0 to 4.0 over 0..1000.
    CHECK(!gpaTenths(0, false, 424, range));
    CHECK(gpaTenths(0, true, 424, range) == 0);
    CHECK(gpaTenths(24, false, 424, range) == 0 && gpaTenths(25, false, 424, range) == 1);
    CHECK(gpaTenths(424, false, 424, range) == 16 && gpaTenths(1000, false, 424, range) == 40 && gpaTenths(2000, false, 424, range) == 40);
    // With a passing point inside the range, each side of the passing grade runs to it.
    CHECK(gpaTenths(424, false, 424, gpaRange("0,4,2")) == 20 && gpaTenths(212, false, 424, gpaRange("0,4,2")) == 10);
    const std::int16_t letters[] = {1000, 975, 925, 825, 750, 675, 575, 500, 425, 325, 250, 175};
    CHECK(letterGrade(1000, letters) == 13 && letterGradeText(13) == 6);
    CHECK(letterGrade(424, letters) == 4 && letterGradeText(4) == 0x0F);
    CHECK(letterGrade(174, letters) == 0 && letterGradeText(0) == 0x12);
    const std::int16_t honorValues[] = {925, 975, 1000, 1000};
    using ts2::content::CollegeMarks, ts2::content::collegeMarks;
    CHECK((collegeMarks(0x40, 925, honorValues) == CollegeMarks{true, false, false}));
    CHECK((collegeMarks(0x40, 924, honorValues) == CollegeMarks{}));
    CHECK((collegeMarks(0x2000, 925, honorValues) == CollegeMarks{false, true, false}));
    CHECK((collegeMarks(0x1000, 925, honorValues) == CollegeMarks{false, false, true}));
    CHECK(honors(924, honorValues) == 0 && honors(925, honorValues) == 1 && honors(980, honorValues) == 2 && honors(1000, honorValues) == 3);
    CHECK(gatesOpened(0) == 1 && gatesOpened(0x0800) == 2 && gatesOpened(0x0100) == 9 && gatesOpened(0x0F00) == 16);
    const int early[] = {250, 500, 750, 1000, 0, 0, 0, 0, 0}, late[] = {300, 650, 1000, 0, 0, 0, 0, 0, 0}, none[] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(gateCount(early) == 4 && gateCount(late) == 3 && gateCount(none) == 0);
    const CollegeTimerText exam = collegeTimerText(0, false), hour = collegeTimerText(1, true), hours = collegeTimerText(5, false);
    CHECK(exam.entry == 0x1E && !exam.withHours && hour.entry == 0x12 && hour.withHours && hours.entry == 0x0F);
    // A 3 x 3 picture stretched to 5 x 5 keeps its corners and repeats its middle.
    ts2::tga::Pixels small{3, 3, std::vector<std::uint8_t>(36, 0)};
    for (std::uint8_t i = 0; i < 9; ++i) {
        small.rgba[i * 4u] = i;
    }
    const auto big = thirdsStretched(small, 5, 5);
    CHECK(big.width == 5 && big.rgba[0] == 0 && big.rgba[4 * 4] == 2 && big.rgba[(2 * 5 + 2) * 4] == 4 && big.rgba[(4 * 5 + 4) * 4] == 8);
}

// Lines from the game's key tables read as the game reads them: Escape is Cancel, a key bound with
// Shift needs Shift, "all ... up" binds the release with any modifiers, a key named "=" is read
// before the second "=", and a commented-out binding is left out.
void keyTablesAreReadAsTheGame() {
    using ts2::ui::Accelerators;
    using ts2::ui::virtualKeyOf;
    const auto keys = Accelerators::parse(";; Accelerator Key defintions for most game modes\r\n"
                                          "Escape                 = 0x8ca297e2 \"Cancel\"\r\n"
                                          "Control Z              = 0x0ca297f4 \"Undo\"\r\n"
                                          "=                      = 0x6d41f7ab   \"Start Zoom in\"\r\n"
                                          "Shift =                = 0x6d41f7ab   \"Start Zoom in\"\r\n"
                                          "all = up               = 0xed409660   \"Stop Zoom in\"\r\n"
                                          "PageDown               = 0x6ca29b91 -1 \"Previous Floor\"\r\n"
                                          ";;F9                   = 0x3099b5f2 5 \"Build Business\"\r\n"
                                          "F1                     = 0x6d1abe6f 1 \"Show Families Panel\"\r\n"
                                          "Escape                 = 0x11111111 \"Second binding\"\r\n");
    const auto cancel = keys.find(0x1B, false, false, false);
    CHECK(cancel && cancel->command == 0x8CA297E2);  // the first binding of a key wins
    CHECK(!keys.find(0x1B, true, false, false));
    CHECK(keys.find('Z', false, true, false) && !keys.find('Z', false, false, false));
    CHECK(keys.find(0xBB, false, false, false) && keys.find(0xBB, true, false, false));
    const auto stop = keys.find(0xBB, true, true, true, true);
    CHECK(stop && stop->command == 0xED409660);
    const auto floor = keys.find(0x22, false, false, false);
    CHECK(floor && floor->param == -1);
    const auto families = keys.find(0x70, false, false, false);
    CHECK(families && families->param == 1);
    CHECK(!keys.find(0x78, false, false, false));
    CHECK(virtualKeyOf("PageUp") == 0x21u && virtualKeyOf("NumPad+") == 0x6Bu && virtualKeyOf("NumPad0") == 0x60u);
    CHECK(virtualKeyOf("F10") == 0x79u && virtualKeyOf("a") == static_cast<std::uint32_t>('A') && virtualKeyOf("`") == 0xC0u);
    CHECK(virtualKeyOf("Return") == 0x0Du && virtualKeyOf("Delete") == 0x2Eu && !virtualKeyOf("nonsense"));
}

void lineKeysMoveAsInTheGame() {
    using namespace app::edit_text;
    CHECK(!lineAfter(LineKey::Up, 0, 5, 2) && lineAfter(LineKey::Up, 3, 5, 2) == 2u);
    CHECK(!lineAfter(LineKey::Down, 4, 5, 2) && lineAfter(LineKey::Down, 3, 5, 2) == 4u);
    CHECK(!lineAfter(LineKey::PageUp, 0, 5, 2) && lineAfter(LineKey::PageUp, 1, 5, 2) == 0u && lineAfter(LineKey::PageUp, 4, 5, 2) == 2u);
    CHECK(!lineAfter(LineKey::PageDown, 4, 5, 2) && lineAfter(LineKey::PageDown, 1, 5, 2) == 3u && lineAfter(LineKey::PageDown, 3, 5, 2) == 4u);
    CHECK(lineAfter(LineKey::PageDown, 0, 2, 9) == 1u && !lineAfter(LineKey::Down, 0, 0, 1));

    const std::string text = "abcdef\ngh\nijkl mn\xC3\xA9o";
    const std::vector<std::size_t> starts{0, 7, 10, 15};
    const auto width = [](const std::string& s) { return static_cast<int>(std::count_if(s.begin(), s.end(), [](char c) { return !continuation(c); })) * 10; };
    CHECK(lineOf(starts, 0) == 0 && lineOf(starts, 6) == 0 && lineOf(starts, 7) == 1 && lineOf(starts, 20) == 3 && lineOf({}, 3) == 0);
    CHECK(placeOnLine(text, starts, 0, 0, width) == 0 && placeOnLine(text, starts, 0, 10, width) == 0 && placeOnLine(text, starts, 0, 11, width) == 1);
    CHECK(placeOnLine(text, starts, 0, 500, width) == 6 && placeOnLine(text, starts, 1, 41, width) == 9);
    CHECK(placeOnLine(text, starts, 2, 41, width) == 14 && placeOnLine(text, starts, 2, 500, width) == 14);
    CHECK(placeOnLine(text, starts, 3, 31, width) == 19 && placeOnLine(text, starts, 3, 500, width) == text.size());
    CHECK(placeOnLine(text, starts, 9, 5, width) == text.size() && placeOnLine("a", {0, 40}, 0, 500, width) == 0);
}

void typedTextIsCutToTheBoxsRoom() {
    using namespace app::edit_text;
    const std::string name = "Zo\xC3\xAB";
    CHECK(characters(name) == 3 && roomFor(name, 0, 0, 18) == 15 && roomFor(name, 2, 4, 3) == 1 && roomFor(name, 4, 4, 2) == 0);
    CHECK(typedPart(name, 3) == name && typedPart(name, 2) == "Zo" && typedPart(name, 0).empty());
    CHECK(typedPart("a\xC3", 5) == "a" && typedPart("\xAB" "b", 5) == "b");
}

void neighborhoodsHaveTheirLoadingIcons() {
    using app::neighborhoodIcon;
    CHECK(neighborhoodIcon(2, 1, false) == 0x8DA3ADF6 && neighborhoodIcon(2, 1, true) == 0x8DA3ADF6);
    CHECK(neighborhoodIcon(3, 2, false) == 0x8DA3ADF8 && neighborhoodIcon(3, 2, true) == 0x8DA3ADF7);
    CHECK(neighborhoodIcon(4, 3, false) == 0x8DA3ADF9 && neighborhoodIcon(4, 3, true) == 0x8DA3ADFA);
    CHECK(neighborhoodIcon(5, 10, false) == 0xACDC0021 && neighborhoodIcon(7, 10, true) == 0xACDC0022);
    CHECK(neighborhoodIcon(4, 13, false) == 0x8DA3ADF3 && neighborhoodIcon(1, 0, true) == 0x8DA3ADF3 && neighborhoodIcon(8, 0, false) == 0x8DA3ADF3);
}

void bulldozingBarFillsInTenSteps() {
    using app::SavingPopup;
    CHECK(SavingPopup::barWidth(304, 1) == 30 && SavingPopup::barWidth(304, 9) == 273);
    CHECK(SavingPopup::barWidth(304, 10) == 304 && SavingPopup::barWidth(304, 11) == 304 && SavingPopup::barWidth(0, 5) == 0);
}

void textBoxEditsAreUndoneAndRedone() {
    app::edit_text::History history;
    std::string text;
    std::size_t caret = 0, anchor = 0;
    const auto type = [&](const std::string& typed) { history.replace(text, caret, anchor, std::min(caret, anchor), std::max(caret, anchor), typed); };
    const auto undo = [&] { return history.undo(text, caret, anchor); };
    const auto redo = [&] { return history.redo(text, caret, anchor); };
    CHECK(!undo() && !redo());
    for (const char* typed : {"a", "b", "c"}) {
        type(typed);
    }
    CHECK(text == "abc" && caret == 3 && undo() && undo() && text == "a" && caret == 1);
    CHECK(redo() && text == "ab" && caret == 2 && redo() && text == "abc" && !redo());

    anchor = 0;
    caret = 2;
    type("xyz");
    CHECK(text == "xyzc" && caret == 3 && anchor == 3);
    CHECK(undo() && text == "abc" && caret == 2 && anchor == 0);
    CHECK(redo() && text == "xyzc" && caret == 3 && anchor == 3 && undo());
    type("");
    CHECK(text == "c" && caret == 0 && !redo() && undo() && text == "abc" && caret == 2 && anchor == 0);

    history.clear();
    CHECK(!undo() && !redo() && text == "abc");
    caret = anchor = 0;
    type("");
    CHECK(!undo());

    text.clear();
    for (int i = 0; i < 0x4000 + 1; ++i) {
        type("n");
    }
    int undone = 0;
    while (undo()) {
        ++undone;
    }
    CHECK(undone == 0x3000 + 1 && text.size() == 0x1000);
}

void tabCompletesCheatNames() {
    ts2::sim::CheatCompletion completion;
    CHECK(completion.next("MOT", false) == "motiveDecay" && completion.next("motiveDecay", false) == "motiveDecay");
    completion.clear();
    CHECK(completion.next("mo", false) == "modifyNeighborhoodTerrain" && completion.next("", false) == "motiveDecay");
    CHECK(completion.next("", false) == "moveObjects" && completion.next("", false) == "modifyNeighborhoodTerrain");
    completion.clear();
    CHECK(completion.next("mo", true) == "moveObjects" && completion.next("", true) == "motiveDecay" && completion.next("", true) == "modifyNeighborhoodTerrain");
    completion.clear();
    CHECK(!completion.next("boolP", false) && !completion.next("nothing", false));
    CHECK(completion.next("", false).has_value());
}

std::vector<Test> uiAndDiagTests() {
    return {
        {"the drag arrow turns about its middle", dragArrowTurnsAboutItsMiddle},
        {"college marks are read as the game", collegeMarksAreReadAsTheGame},
        {"animated bitmaps play as the game's", animatedBitmapsPlayAsTheGame},
        {"the scroll bar steps as the game's", scrollBarStepsAsTheGame},
        {"pie items go round the centre", pieItemsGoRoundTheCentre},
        {"pie item icons widen the pill", pieItemIconsWidenThePill},
        {"clicks are dropped while loading", clicksAreDroppedWhileLoading},
        {"pie pages hold eleven and More", piePagesHoldElevenAndMore},
        {"popups move off their button", popupsMoveOffTheirButton},
        {"tips are placed as the game", tipsArePlacedAsTheGame},
        {"key tables are read as the game", keyTablesAreReadAsTheGame},
        {"world tips are laid out as the game", worldTipsAreLaidOutAsTheGame},
        {"placement errors read as the game", placementErrorsReadAsTheGame},
        {"tip texts split as the game", tipTextsSplitAsTheGame},
        {"type 1 lines as the game measures", typeOneLinesAsTheGameMeasures},
        {"truetype lines as the game measures", trueTypeLinesAsTheGameMeasures},
        {"ui scripts parse", uiScriptsParse},
        {"log keeps its lines and files", logKeepsItsLinesAndFiles},
        {"crash reports say what happened", crashReportsSayWhatHappened},
        {"unexpected exits say what Windows noted", unexpectedExitsSayWhatWindowsNoted},
        {"report upload pieces", reportUploadPieces},
        {"reports don't name the user", reportsDontNameTheUser},
        {"log file stops at its limit", logFileStopsAtItsLimit},
        {"warn once writes once per line", warnOnceWritesOncePerLine},
        {"timers count while on", timersCountWhileOn},
        {"line keys move as in the game", lineKeysMoveAsInTheGame},
        {"typed text is cut to the box's room", typedTextIsCutToTheBoxsRoom},
        {"neighborhoods have their loading icons", neighborhoodsHaveTheirLoadingIcons},
        {"the bulldozing bar fills in ten steps", bulldozingBarFillsInTenSteps},
        {"text box edits are undone and redone", textBoxEditsAreUndoneAndRedone},
        {"tab completes cheat names", tabCompletesCheatNames},
        {"diagnostics keep to their own files", diagnosticsKeepToTheirOwnFiles},
    };
}
