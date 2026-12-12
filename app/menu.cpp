// The game's main menu (the neighborhood chooser), built from its UI script, and the neighborhood
// it opens.
#include "menu.hpp"
#include "game.hpp"
#include "sims_in_view.hpp"
#include "key_commands.hpp"
#include "first_load.hpp"
#include "baby_name_dialog.hpp"
#include "cheat_console.hpp"
#include "dialog_box.hpp"
#include "diagnostics.hpp"
#include "paths/game_folders.hpp"
#include "camera_height.hpp"
#include "crash_handler.hpp"
#include "click_gate.hpp"
#include "cursors.hpp"
#include "free_camera.hpp"
#include "message_box.hpp"
#include "open_renderer.hpp"
#include "neighborhood.hpp"
#include "lot_daylight.hpp"
#include "lot_life.hpp"
#include "lot_light.hpp"
#include "lot_ui.hpp"
#include "pie_menu_ui.hpp"
#include "lot_view.hpp"
#include "neighborhood_ui.hpp"
#include "orbit.hpp"
#include "quit_box.hpp"
#include "portraits.hpp"
#include "names.hpp"

#include "content/cameras.hpp"
#include "imposter_baker.hpp"
#include "render/frame_plan.hpp"
#include "scene/hair_swing.hpp"
#include "scene/imposters.hpp"
#include "scene/object_effects.hpp"
#include "scene/portrait.hpp"
#include "content/install.hpp"
#include "content/lighting_state.hpp"
#include "content/lot.hpp"
#include "content/object_thumbnails.hpp"
#include "formats/hash.hpp"
#include "formats/lot_description.hpp"
#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "content/material_scripts.hpp"
#include "content/neighborhood.hpp"
#include "content/ui_data.hpp"
#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "content/story_album.hpp"
#include "content/user_props.hpp"
#include "formats/image.hpp"
#include "formats/reia.hpp"
#include "render/make_renderer.hpp"
#include "scene/assets.hpp"
#include "scene/builder.hpp"
#include "scene/instance_merge.hpp"
#include "scene/lot_scene.hpp"
#include "scene/lot_skirt.hpp"
#include "scene/pick.hpp"
#include "scene/pool_water.hpp"
#include "scene/prop_fade.hpp"
#include "ui/fonts.hpp"
#include "ui/screen.hpp"

#include "platform/platform.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <format>
#include "content/save_writer.hpp"
#include "formats/dbpf_writer.hpp"
#include "sim/character_file.hpp"
#include "sim/floor_support.hpp"
#include "sim/hood_save.hpp"
#include "sim/lot_bulldoze.hpp"
#include "sim/lot_place.hpp"
#include "sim/lot_save.hpp"
#include "content/lot_build_save.hpp"

#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

namespace pf = ts2::platform;

namespace {

// Closing waits for a lot or neighborhood still loading, which takes a few seconds at most.
constexpr unsigned kMaxClosingSeconds = 30;

constexpr std::uint32_t kScripts = 0xA99D8A11;
constexpr std::size_t kLifeStage = 0x3A, kAgeDaysLeft = 0x5B;  // person data
// Live text: a new baby's first name until it is named, a boy's and a girl's.
constexpr std::uint32_t kLiveText = 0x7F96C284, kBabyBoyText = 0x00950001, kBabyGirlText = 0x00950002;  // string ids, leakcheck: ok
// The Live text's name tables Make New Character names its Sims from: human male and female first
// names and surnames, then the pets', then the Prof. and Count titles.
constexpr std::uint16_t kNameTables[] = {0x96, 0x97, 0x98, 0xCC, 0xEA, 0xEB, 0xEC, 0xED, 0xCA, 0xCB};
constexpr std::uint32_t kMainMenu = 0x49001017;
constexpr std::uint32_t kNeighborhoodTile = 0x49001018;
// Windows of the main menu by id.
constexpr std::uint32_t kBackdrop = 0x0da36c7d, kThumbs = 0x00001006, kQuit = 0x000000a5, kPrevious = 0x00001004, kNext = 0x00001005;
// Windows of a neighborhood tile by id.
constexpr std::uint32_t kTilePicture = 0x000000a1, kTileName = 0x000000a5;
constexpr std::uint32_t kTileButton = 0x000000a2;
constexpr std::size_t kTileNameCharacters = 30;  // the name box's maxtext
// The plumbob above the menu's logo, an animated bitmap, and the table that could set it up.
constexpr std::uint32_t kPlumbob = 0x00000abc, kAnimationConstants = 0x8d9df6d4;
// The tile's tooltip, which the game sets itself: "Click for Preview of Neighborhood".
constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A, kTileTip = 0x0086003F;  // a string id, leakcheck: ok
// The preview shows a neighborhood without a description this text instead, as if it were one:
// "Enter a neighborhood description here . . . ".
constexpr std::uint32_t kNoDescription = 0x00860034;  // a string id, leakcheck: ok
// A second click on a lot within this long enters it instead of opening its card.
constexpr std::uint64_t kDoubleClickNs = 250000000;
// The square marking where a camera drag started (a 15 x 15 picture), from the UI scripts.
constexpr std::uint32_t kUiScripts = 0xA99D8A11, kPressMark = 0xFFFF8000;
// The picture a middle-button camera turn shows where it was pressed, while the pointer is hidden.
// The neighborhood's turn mark has only the side arrows, as its camera shows no tilt.
constexpr std::uint32_t kTurnMarkGroup = 0x499DB772, kTurnMark = 0xCF092010, kTurnMarkSides = 0xCF092011;
// The neighborhood preview and its windows by id.
constexpr std::uint32_t kPreview = 0x49001021;
constexpr std::uint32_t kPreviewPicture = 0x00002001, kPreviewDescription = 0x00002002, kPreviewName = 0x00002003, kPreviewPlay = 0x000000b2,
                        kPreviewClose = 0x000000b3;
// The preview's sub-neighborhood buttons: each pack's number, its button and the neighborhood type
// it lists (the game's constants table 0x70881521). A vacation button counts every vacation type.
struct SubHoodButton {
    int pack;
    std::uint32_t id;
    std::int32_t type;
};
constexpr std::size_t kDescriptionCharacters = 1000;  // the description box's maxtext
constexpr SubHoodButton kSubHoodButtons[] = {{1, 0x00002007, 2}, {2, 0x00002008, 3}, {3, 0x00002009, 4}, {10, 0x00002010, 5}};

// The last window inside `parent` with this id that its script shows: each sub-neighborhood button
// comes twice, a hidden copy standing for a pack that isn't installed, and the picture's frame
// before them shares the shopping button's id. Found while the parent is hidden too.
int shownChild(const ts2::ui::Screen& screen, int parent, std::uint32_t id) {
    int found = -1;
    for (const int c : screen.children(parent)) {
        if (screen.id(c) == id && screen.visible(c)) {
            found = c;
        }
    }
    return found;
}
constexpr std::uint32_t kConstants = 0x4dc1dce2, kUpperLeftSim = 0x000000e1, kLowerRightSim = 0x000000e3;
// The menu's buttons at the start (Quit) and when opened from a neighborhood (Close, Quit).
constexpr std::uint32_t kStartButtons = 0x8dc06b6a, kNeighborhoodButtons = 0x00003000, kChooserClose = 0x000000a3,
                        kChooserQuit = 0x000000a4;
constexpr std::uint32_t kImages = 0x499DB772;
constexpr std::string_view kVisitedNeighborhoods = "visitedNeighborhoods";
constexpr int kPerPage = 3;
constexpr int kTileGap = 4;  // between neighborhood tiles
// The loading screen of a neighborhood or college: "Loading" (Neighborhood string table 0x84, string
// 16) over its name, with the neighborhood video and the four houses icon a main neighborhood gets.
// The video fills the board up to frame 100, and from frame 101 a sweep clears it.
constexpr std::uint32_t kLoadingText = 0x00840010, kHoodVideo = 0x8DA3ADEB, kHoodIcon = 0x8DA3ADF3;  // a string id, leakcheck: ok
constexpr std::size_t kHoodVideoSweep = 101;

std::optional<ts2::tga::Pixels> readImage(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return bytes.empty() ? std::nullopt : ts2::image::decode(bytes);
}

// The direction of the camera's ray through a point of the screen (it starts at the eye).
ts2::render::Vec3 screenRay(const ts2::render::Camera& c, int width, int height, float mx, float my) {
    using ts2::render::Vec3;
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const float tx = c.fovX > 0 ? std::tan(c.fovX / 2) : std::tan(c.fovY / 2) * aspect;
    const float ty = tx / aspect;
    const Vec3 f = ts2::render::normalize(ts2::render::sub(c.target, c.eye));
    const Vec3 s = ts2::render::normalize(ts2::render::cross(f, {0, 0, 1}));
    const Vec3 u = ts2::render::cross(s, f);
    const float nx = 2 * mx / static_cast<float>(width) - 1, ny = 1 - 2 * my / static_cast<float>(height);
    return {f[0] + s[0] * nx * tx + u[0] * ny * ty, f[1] + s[1] * nx * tx + u[1] * ny * ty, f[2] + s[2] * nx * tx + u[2] * ny * ty};
}

// The window pixel a point of the scene shows at, none behind the camera.
std::optional<std::array<int, 2>> screenPixel(const ts2::render::Camera& c, int width, int height, const ts2::render::Vec3& point) {
    using ts2::render::Vec3;
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const float tx = c.fovX > 0 ? std::tan(c.fovX / 2) : std::tan(c.fovY / 2) * aspect;
    const float ty = tx / aspect;
    const Vec3 f = ts2::render::normalize(ts2::render::sub(c.target, c.eye));
    const Vec3 s = ts2::render::normalize(ts2::render::cross(f, {0, 0, 1}));
    const Vec3 u = ts2::render::cross(s, f);
    const Vec3 p = ts2::render::sub(point, c.eye);
    const float z = ts2::render::dot(p, f);
    if (!(z > 0) || !(tx > 0) || !(ty > 0)) {
        return std::nullopt;
    }
    const float nx = ts2::render::dot(p, s) / (z * tx), ny = ts2::render::dot(p, u) / (z * ty);
    const float x = (nx + 1) * static_cast<float>(width) / 2, y = (1 - ny) * static_cast<float>(height) / 2;
    // Far off the screen only for a broken camera, kept to what an int holds.
    if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 1e6f || std::abs(y) > 1e6f) {
        return std::nullopt;
    }
    return std::array<int, 2>{static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y))};
}

// The live-mode cursor for what is under the mouse: a Sim or an object the selected Sim can use,
// the ground (floor, terrain or pool water, where a click makes a destination), or anything else.
std::uint32_t liveCursor(const ts2::scene::Instance* under, bool usable, bool sim) {
    if (usable) {
        return sim ? app::Cursors::kLivePerson : app::Cursors::kLiveObjectAvailable;
    }
    if (under && under->object == 0 && (under->name == "terrain" || under->part == ts2::scene::Part::Floor)) {
        return app::Cursors::kLiveNothing;
    }
    return app::Cursors::kLiveObjectUnavailable;
}

// The lot under a point of the screen: of the lots whose ground the camera's ray through the point
// crosses (at each lot's height), the nearest. 0 for none.
std::uint32_t lotAt(const ts2::render::Camera& c, int width, int height, float mx, float my,
                    const std::vector<ts2::scene::LotFootprint>& lots) {
    const ts2::render::Vec3 d = screenRay(c, width, height, mx, my);
    std::uint32_t best = 0;
    float nearest = 1e30f;
    for (const auto& lot : lots) {
        if (std::abs(d[2]) < 1e-6f) {
            continue;
        }
        const float t = (lot.z - c.eye[2]) / d[2];
        const float x = c.eye[0] + d[0] * t, y = c.eye[1] + d[1] * t;
        if (t > 0 && t < nearest && x >= lot.x0 && x < lot.x1 && y >= lot.y0 && y < lot.y1) {
            nearest = t;
            best = lot.id;
        }
    }
    return best;
}

// The UI's scale in a window: `percent` / 100, made smaller when needed so the UI keeps a screen of
// at least 800 x 600 of its pixels, the smallest the game lays it out for (its Low screen resolution).
// Never below 1.
float uiScaleFor(int percent, int width, int height) {
    const float fit = std::min(static_cast<float>(width) / 800, static_cast<float>(height) / 600);
    const float scale = std::max(1.0f, std::min(static_cast<float>(percent) / 100, fit));
    if (scale * 100 < static_cast<float>(percent)) {
        ts2::diag::info(std::format("the UI is drawn at {:.0f}% to fit the window", scale * 100));
    }
    return scale;
}

// One side of a quad enlarged to window pixels: its edges a0..a1 and texture coordinates t0..t1.
// An outer edge is rounded out to a whole pixel, so a picture laid over another covers every pixel
// it touches and the one below never shows what it hides there. An edge shared with another piece
// of the same picture is rounded to the nearest pixel, so the pieces neither overlap nor part. The
// texture coordinates follow, so the picture stays where it was.
void snapSide(float& a0, float& a1, float& t0, float& t1, bool joined0, bool joined1) {
    const float b0 = joined0 ? std::round(a0) : std::floor(a0), b1 = joined1 ? std::round(a1) : std::ceil(a1);
    if (a1 > a0) {
        const float perPixel = (t1 - t0) / (a1 - a0);
        t0 += (b0 - a0) * perPixel;
        t1 += (b1 - a1) * perPixel;
    }
    a0 = b0;
    a1 = b1;
}

// The UI's quads as sprites in window pixels, `scale` times their size in UI pixels, into `out`.
void sprites(const ts2::ui::Screen& screen, double seconds, float scale, std::vector<ts2::render::Sprite>& out) {
    // Kept between frames so it reuses its storage.
    thread_local std::vector<ts2::ui::Quad> quads;
    screen.quads(seconds, quads);
    out.clear();
    for (const auto& q : quads) {
        ts2::render::Sprite s;
        s.x0 = q.x0 * scale;
        s.y0 = q.y0 * scale;
        s.x1 = q.x1 * scale;
        s.y1 = q.y1 * scale;
        s.u0 = q.u0;
        s.v0 = q.v0;
        s.u1 = q.u1;
        s.v1 = q.v1;
        // Text drawn sharper for the enlarged UI shows one of its texels on each window pixel, its
        // first texel on a whole pixel, so the GPU doesn't blur it.
        if (const auto sharp = screen.sharpSize(q.texture); scale > 1 && sharp[0] > 0 && sharp[1] > 0) {
            const float tw = static_cast<float>(sharp[0]), th = static_cast<float>(sharp[1]);
            const float ox = std::round(s.x0 - q.u0 * tw), oy = std::round(s.y0 - q.v0 * th);
            s.x0 = ox + q.u0 * tw;
            s.x1 = ox + q.u1 * tw;
            s.y0 = oy + q.v0 * th;
            s.y1 = oy + q.v1 * th;
        }
        if (scale > 1) {
            snapSide(s.x0, s.x1, s.u0, s.u1, q.joined & 1, q.joined & 4);
            snapSide(s.y0, s.y1, s.v0, s.v1, q.joined & 2, q.joined & 8);
        }
        s.texture = q.texture;
        s.moving = q.moving;
        for (int k = 0; k < 4; ++k) {
            s.color[k] = q.color[static_cast<std::size_t>(k)];
        }
        out.push_back(s);
    }
}

double secondsSince(std::uint64_t started) {
    return static_cast<double>(ts2::platform::ticksNs() - started) / 1e9;
}

// The view a lot package keeps for the camera `rig` describes, in the game's coordinates. Empty
// when the lot has none or it can't be read, and the camera then starts as on a lot never saved.
std::optional<ts2::savedcamera::ViewState> savedLotView(const std::filesystem::path& lot, const ts2::camera::Config& rig) {
    try {
        ts2::dbpf::Package package{lot};
        const std::uint32_t instance = ts2::savedcamera::instanceOf(rig.name);
        for (const auto& e : package.entries()) {
            if (e.key.type == ts2::savedcamera::kType && e.key.instance == instance) {
                const auto record = ts2::savedcamera::readRecord(package.read(e));
                return record ? ts2::savedcamera::savedView(*record, rig) : std::nullopt;
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("lot camera: the saved view can't be read: ") + ex.what());
    }
    return std::nullopt;
}

} // namespace

namespace app {

Game::Game(ts2::content::UiData& data, ts2::ui::Fonts& fonts, ts2::render::IRenderer& renderer, const std::filesystem::path& install,
           const MenuOptions& options)
    : data_(data), renderer_(renderer), install_(install), options_(options), width_(options.width), height_(options.height),
      uiScale_(uiScaleFor(options.uiScale, width_, height_)), uiWidth_(static_cast<int>(static_cast<float>(width_) / uiScale_)),
      uiHeight_(static_cast<int>(static_cast<float>(height_) / uiScale_)), screen_(data, fonts), lotUi_(screen_, uiWidth_, uiHeight_),
      pieMenu_(screen_, data), hoodUi_(screen_, data, uiWidth_, uiHeight_) {
    gameWide_.emplace(options_.user);
    const auto keyTable = [&](std::uint32_t instance) {
        const auto bytes = data_.bytes(ts2::ui::Accelerators::kType, ts2::ui::Accelerators::kGroup, instance);
        return ts2::ui::Accelerators::parse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    };
    hoodKeys_ = keyTable(ts2::ui::Accelerators::kNeighborhood);
    lotKeys_ = keyTable(ts2::ui::Accelerators::kLot);
    objectKeys_ = keyTable(ts2::ui::Accelerators::kObjectTools);
    mostModesKeys_ = keyTable(ts2::ui::Accelerators::kMostModes);
    makeFamilyPicturePackages();
    setUpMenu();
    pickMenuSims();
    setUpTiles();
    showPage();
    assets_ = std::async(std::launch::async, [install] { return std::make_shared<ts2::scene::Assets>(install); }).share();
    // A neighborhood's preview, over the menu where the menu is: its name, description and
    // picture, and Play.
    preview_ = screen_.load(kScripts, kPreview, menuX_, menuY_);
    screen_.setVisible(preview_, false);
    description_.attach(screen_, screen_.find(preview_, kPreviewDescription), kDescriptionCharacters);
    auto products = ts2::content::findProducts(install);
    installedPacks_ = ts2::content::installedPacksMask(products);
    constexpr std::uint32_t kSeasonsPack = 7;
    hoodUi_.setSeasonsInstalled((installedPacks_ & (1u << kSeasonsPack)) != 0);
    for (const auto& button : kSubHoodButtons) {
        subHoodTips_.push_back(screen_.tip(shownChild(screen_, preview_, button.id)));
    }
    sims1Turn_ = ts2::content::readUserProps(options.user).flag("rotateCameraSims1Mode").value_or(false);
    lotUi_.setFolders(data, install, std::move(products), options.user);
    lotUi_.setCoveringTextures([this](std::uint32_t guid, bool wall) -> std::optional<ts2::tga::Pixels> {
        auto image = assets_.get()->patternTexture(ts2::content::coveringPictureName(guid), wall);
        if (!image) {
            return std::nullopt;
        }
        return ts2::tga::Pixels{image->width, image->height, std::move(image->rgba)};
    });
    hoodUi_.gameOptions().takeSettings(lotUi_.gameOptions());
    hoodUi_.graphicsOptions().takeSettings(lotUi_.graphicsOptions());
    hoodUi_.audioOptions().takeSettings(lotUi_.audioOptions());
    applyGraphicsOptions();
    lotUi_.graphicsOptions().setWindowSize(width_, height_);
    hoodUi_.graphicsOptions().setWindowSize(width_, height_);
    uiPercent_ = options.uiScale;
    realisticPonds_ = options.poolStylePonds || lotUi_.graphicsOptions().display().realisticWater;
    realisticSea_ = options.poolStyleSea || lotUi_.graphicsOptions().display().realisticWater;
    realisticSky_ = lotUi_.graphicsOptions().display().realisticSky;
    for (auto* panel : {&lotUi_.graphicsOptions(), &hoodUi_.graphicsOptions()}) {
        panel->setUiScale(uiPercent_);
    }
    frameLimit_ = lotUi_.graphicsOptions().display().frameLimit;
    backgroundRate_ = lotUi_.graphicsOptions().display().backgroundRate;
    applyFrameLimit();
    const int mostSamples = renderer_.capabilities().mostSmoothEdgeSamples;
    lotUi_.graphicsOptions().setMostSmoothEdges(mostSamples);
    hoodUi_.graphicsOptions().setMostSmoothEdges(mostSamples);
    renderer_.setSmoothEdges(lotUi_.graphicsOptions().display().smoothEdges);
    renderer_.setTerrainTiles(app::GraphicsOptionsPanel::terrainTiles(lotUi_.graphicsOptions().display().terrainDetail));
    renderer_.setAmbientOcclusion(ts2::content::kAmbientOcclusionStrengths[static_cast<std::size_t>(lotUi_.graphicsOptions().display().ambientOcclusion)]);
    renderer_.setAmbientOcclusionHalfSize(lotUi_.graphicsOptions().display().occlusionHalfSize);
    // Index the sound packages beside the menu, so a lot opened later can play at once.
    ensureAudio();
    // The main menu plays the opening music.
    if (audio_ && options_.shot.empty()) {
        audio_->startMusic("splash");
    }
    screen_.setPressHandler([this](int window) { playPressSound(window); });
    if (!options_.playSound.empty() && audio_) {
        const double seconds = audio_->playName(options_.playSound);
        ts2::diag::info(seconds > 0 ? std::format("audio: played {} for {:.2f} s", options_.playSound, seconds)
                                    : std::format("audio: {} did not play", options_.playSound));
    }
}

void Game::setUpMenu() {
    screen_.setSize(uiWidth_, uiHeight_);
    screen_.setTextSharpness(uiScale_);
    // Placed in the middle of the screen (as the game places it at 1920 x 1080).
    menu_ = screen_.load(kScripts, kMainMenu, 0, 0);
    if (menu_ < 0) {
        throw std::runtime_error("the main menu's UI script is missing");
    }
    menuX_ = (uiWidth_ - screen_.width(menu_)) / 2;
    menuY_ = (uiHeight_ - screen_.height(menu_)) / 2;
    screen_.move(menu_, menuX_, menuY_);
    // At start the blurred neighborhood picture shows behind the menu.
    screen_.setVisible(screen_.find(menu_, kBackdrop), true);
    fitBackdrop();
    plumbob_ = screen_.find(menu_, kPlumbob);
    playPlumbob();
}

// The game shows the picture at its own size in the middle of the screen, which leaves a border
// around it on screens larger than those of its day. Here it is scaled to cover the whole screen,
// keeping its shape, and still centred, so a little of it may be cut off at two sides. The picture
// is 1024 x 768 inside a clear border 10 wide, which is left out with one pixel more, so that the
// smoothing of the stretched picture doesn't blend the border into its edges.
void Game::fitBackdrop() {
    constexpr int kBorder = 11;
    const int backdrop = screen_.find(menu_, kBackdrop);
    const auto [iw, ih] = screen_.imageSize(backdrop);
    if (backdrop < 0 || iw <= 2 * kBorder || ih <= 2 * kBorder) {
        return;
    }
    const int pw = iw - 2 * kBorder, ph = ih - 2 * kBorder;
    const double scale = std::max(static_cast<double>(uiWidth_) / pw, static_cast<double>(uiHeight_) / ph);
    const int w = static_cast<int>(std::ceil(pw * scale)), h = static_cast<int>(std::ceil(ph * scale));
    screen_.resize(backdrop, w, h);
    screen_.setImagePart(backdrop, {kBorder, kBorder, iw - kBorder, ih - kBorder});
    screen_.move(backdrop, (uiWidth_ - w) / 2 - menuX_, (uiHeight_ - h) / 2 - menuY_);
}

// The game plays it once the menu is made, 31 frames at its 30 a second over and over, by the
// clock, not the game's speed. Once it or the menu is hidden it stops where it is.
void Game::playPlumbob() {
    plumbobFrames_.reset();
    if (plumbob_ < 0) {
        return;
    }
    ts2::ui::AnimatedBitmap frames(screen_.childTexts(screen_.find(plumbob_, kAnimationConstants)), screen_.imageSize(plumbob_)[0],
                                   screen_.width(plumbob_));
    if (!frames.play(0)) {
        return;
    }
    plumbobFrames_ = std::move(frames);
    plumbobStart_ = ts2::platform::ticksNs() / 1'000'000;
    showPlumbob();
}

void Game::showPlumbob() {
    if (!plumbobFrames_) {
        return;
    }
    for (int w = plumbob_; w >= 0; w = screen_.parent(w)) {
        if (!screen_.visible(w)) {
            plumbobFrames_.reset();
            return;
        }
    }
    const auto ms = ts2::platform::ticksNs() / 1'000'000 - plumbobStart_;
    const int frame = plumbobFrames_->at(static_cast<std::uint32_t>(std::min<std::uint64_t>(ms, UINT32_MAX))).frame;
    // Each frame is drawn as it is, from the picture's top.
    const int w = screen_.width(plumbob_);
    screen_.setImagePart(plumbob_, {w * frame, 0, w * (frame + 1), std::min(screen_.height(plumbob_), screen_.imageSize(plumbob_)[1])});
}

// A Sim in the upper left and one in the lower right, each one of the pictures listed in the
// menu's table of constants (kUpperLeft, kLowerRight). Which one the game picks is not known yet.
void Game::pickMenuSims() {
    std::mt19937 random(static_cast<unsigned>(ts2::platform::ticksNs()));
    for (const auto& line : screen_.childTexts(screen_.find(menu_, kConstants))) {
        const auto eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string name = line.substr(0, eq);
        const std::uint32_t target = name == "kUpperLeft" ? kUpperLeftSim : name == "kLowerRight" ? kLowerRightSim : 0;
        std::vector<std::uint32_t> pictures;
        for (std::size_t at = eq + 1; at < line.size();) {
            const auto end = line.find(';', at);
            const std::string id = line.substr(at, end == std::string::npos ? std::string::npos : end - at);
            if (!id.empty()) {
                pictures.push_back(static_cast<std::uint32_t>(std::strtoul(id.c_str(), nullptr, 16)));
            }
            at = end == std::string::npos ? line.size() : end + 1;
        }
        if (target == 0 || pictures.empty()) {
            continue;
        }
        if (auto picture = data_.image(kImages, pictures[random() % pictures.size()])) {
            screen_.setImage(screen_.find(menu_, target), std::move(*picture));
        }
    }
}

// A tile per neighborhood in the thumbnail strip, three to a page, 4 apart, the row centered in
// the strip both ways (as the game shows them).
void Game::setUpTiles() {
    hoods_ = ts2::content::listNeighborhoods(options_.user / "Neighborhoods");
    ts2::diag::info(std::format("{} neighborhoods", hoods_.size()));
    const int thumbs = screen_.find(menu_, kThumbs);
    for (int i = 0; i < kPerPage; ++i) {
        tiles_.push_back(screen_.load(kScripts, kNeighborhoodTile, 0, 0, thumbs));
        tileNames_.emplace_back().attach(screen_, screen_.find(tiles_.back(), kTileName), kTileNameCharacters, true);
    }
    const int tileWidth = screen_.width(tiles_[0]), tileHeight = screen_.height(tiles_[0]);
    const int left = (screen_.width(thumbs) - (kPerPage * tileWidth + (kPerPage - 1) * kTileGap)) / 2;
    for (int i = 0; i < kPerPage; ++i) {
        screen_.move(tiles_[static_cast<std::size_t>(i)], left + i * (tileWidth + kTileGap), (screen_.height(thumbs) - tileHeight) / 2);
    }
    // Each tile plays its neighborhood's moving picture (<hood>_Neighborhood.reia) over and over,
    // from its first frame when the page is shown (not known yet).
    readVideos();
    playing_.resize(kPerPage);
    pages_ = std::max(1, (static_cast<int>(hoods_.size()) + kPerPage - 1) / kPerPage);
}

// The videos are read in the background as the menu opens and kept while it shows, so a page
// shows at once. They take about 100 MB, so they go while the menu is put away.
void Game::readVideos() {
    for (const auto& hood : hoods_) {
        const auto path = hood.folder / (hood.folder.filename().u8string() + u8"_Neighborhood.reia");
        videos_.push_back(std::async(std::launch::async, [path] {
            std::ifstream in(path, std::ios::binary);
            return std::vector<std::uint8_t>{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        }).share());
    }
}

// The tiles keep the picture they last showed, and the videos they point into go.
void Game::dropVideos() {
    for (auto& p : playing_) {
        p.video = {};
        p.frame = 0;
    }
    videos_.clear();
    videosComing_ = false;
}

void Game::showPage() {
    for (int i = 0; i < kPerPage; ++i) {
        const std::size_t n = static_cast<std::size_t>(page_ * kPerPage + i);
        const int tile = tiles_[static_cast<std::size_t>(i)];
        Playing& p = playing_[static_cast<std::size_t>(i)];
        p = {};
        screen_.setVisible(tile, n < hoods_.size());
        if (n >= hoods_.size()) {
            continue;
        }
        tileNames_[static_cast<std::size_t>(i)].setText(screen_, hoods_[n].name);
        screen_.setTip(screen_.find(tile, kTileButton), data_.text(kNeighborhoodText, kTileTip));
        p.window = screen_.find(tile, kTilePicture);
        p.video = ts2::reia::parse(videos_[n].get());
        if (!p.video.frames.empty() && ts2::reia::decodeFrame(p.video, 0, p.picture)) {
            screen_.setImage(p.window, p.picture, true);
        } else if (auto picture = readImage(hoods_[n].thumbnail)) {
            screen_.setImage(p.window, std::move(*picture));
        }
    }
    screen_.setVisible(screen_.find(menu_, kPrevious), page_ > 0);
    screen_.setVisible(screen_.find(menu_, kNext), page_ + 1 < pages_);
    pageShown_ = ts2::platform::ticksNs();
}

void Game::showPreview() {
    for (auto& name : tileNames_) {
        name.unfocus(screen_);
    }
    const auto& hood = hoods_[chosen_];
    screen_.setText(screen_.find(preview_, kPreviewName), hood.name);
    description_.setText(screen_, hood.description.empty() ? data_.text(kNeighborhoodText, kNoDescription) : hood.description);
    if (auto picture = readImage(hood.thumbnail)) {
        screen_.setImage(screen_.find(preview_, kPreviewPicture), std::move(*picture));
    }
    // A pack's button greys out until the neighborhood has a sub-neighborhood of its kind from that
    // pack. Then its tip names the neighborhood.
    const auto ids = ts2::content::neighborhoodIds(options_.user / "Neighborhoods");
    const std::string prefix = hood.folder.filename().string();
    for (std::size_t b = 0; b < std::size(kSubHoodButtons); ++b) {
        const auto& button = kSubHoodButtons[b];
        const int window = shownChild(screen_, preview_, button.id);
        if (window < 0 || (installedPacks_ & (1u << button.pack)) == 0) {
            continue;
        }
        const bool vacation = button.type == 5;
        const auto count = std::count_if(ids.begin(), ids.end(), [&](const auto& entry) {
            const auto& n = entry.second;
            const bool kind = vacation ? n.type >= 5 && n.type <= 7 : n.type == button.type;
            return n.prefix == prefix && !n.subPrefix.empty() && kind && n.pack == button.pack;
        });
        screen_.setEnabled(window, count > 0);
        if (count > 0 && b < subHoodTips_.size()) {
            std::string tip = subHoodTips_[b];
            if (const auto at = tip.find("%s"); at != std::string::npos) {
                tip.replace(at, 2, hood.name);
            }
            screen_.setTip(window, tip);
        }
    }
    screen_.setVisible(preview_, true);
    screen_.setModal(preview_);
}

void Game::playVideos() {
    // A chooser opened over a neighborhood or lot reads the videos again. Its page starts once its own are in.
    if (videosComing_) {
        for (int i = 0; i < kPerPage; ++i) {
            const std::size_t n = static_cast<std::size_t>(page_ * kPerPage + i);
            if (n < videos_.size() && loading(videos_[n])) {
                return;
            }
        }
        videosComing_ = false;
        showPage();
    }
    const double seconds = static_cast<double>(ts2::platform::ticksNs() - pageShown_) / 1e9;
    for (auto& p : playing_) {
        if (p.video.frames.empty()) {
            continue;
        }
        const auto count = p.video.frames.size();
        const auto at = static_cast<std::size_t>(seconds * p.video.rateNumerator / p.video.rateDenominator) % count;
        if (at == p.frame) {
            continue;
        }
        // Frames build on the ones before, so a broken one stops the video at the picture so far.
        bool broken = false;
        if (at < p.frame) {  // round again
            p.picture = {};
            p.frame = 0;
            broken = !ts2::reia::decodeFrame(p.video, 0, p.picture);
        }
        while (!broken && p.frame < at) {
            broken = !ts2::reia::decodeFrame(p.video, ++p.frame, p.picture);
        }
        if (broken) {
            ts2::diag::warning(std::format("menu video: frame {} is broken; the video stops there", p.frame));
            p.video.frames.clear();
        }
        screen_.setImage(p.window, p.picture, true);
    }
}

void Game::menuClicked(int window, std::uint32_t id) {
    const auto tile = std::find(tiles_.begin(), tiles_.end(), screen_.parent(window));
    if (subHoods_.isOpen()) {
        subHoodAnswer(subHoods_.clicked(screen_, window));
        return;
    }
    if (screen_.visible(preview_)) {
        // Closing or playing keeps what the description box holds, unless it was emptied.
        if ((id == kPreviewClose || id == kPreviewPlay) && chosen_ < hoods_.size()) {
            if (!description_.text().empty()) {
                hoods_[chosen_].description = description_.text();
            }
            description_.unfocus(screen_);
        }
        if (id == kPreviewClose) {
            screen_.setVisible(preview_, false);
            screen_.setModal(-1);
        } else if (id == kPreviewPlay && inLot_) {
            screen_.setVisible(preview_, false);
            screen_.setModal(-1);
            closeChooser();
            askToLeave(chosen_);
        } else if (id == kPreviewPlay) {
            openNeighborhood();
        } else if (id == kSubHoodButtons[0].id && window == shownChild(screen_, preview_, id)) {
            openSubHoodChooser();
        }
    } else if (id == kChooserClose && chooserOpen()) {
        closeChooser();
    } else if (id == kChooserQuit && chooserOpen()) {
        // As in the game: the chooser closes and the quit box asks.
        closeChooser();
        openQuitBox();
    } else if (id == kQuit) {
        // At the start the quit box asks over the open chooser.
        openQuitBox();
    } else if (id == kNext && page_ + 1 < pages_) {
        ++page_;
        showPage();
    } else if (id == kPrevious && page_ > 0) {
        --page_;
        showPage();
    } else if (id == kTileButton && tile != tiles_.end()) {
        // A second click on the same tile soon after opens its neighborhood without the preview.
        // Otherwise the preview opens once the wait is over. The wait is the one the game uses for
        // clicks on lots. The tiles' own wait is not known yet.
        const auto index = static_cast<std::size_t>(page_ * kPerPage + (tile - tiles_.begin()));
        const std::uint64_t now = ts2::platform::ticksNs();
        if (clickedTile_ == index && now - tileClickedAt_ <= kDoubleClickNs) {
            clickedTile_.reset();
            if (inLot_) {
                closeChooser();
                askToLeave(index);
                return;
            }
            chosen_ = index;
            openNeighborhood();
        } else {
            clickedTile_ = index;
            tileClickedAt_ = now;
        }
    }
}

void Game::openNeighborhood(std::optional<CollegePick> college) {
    if (building_.valid()) {
        return;
    }
    // The game keeps placed decorations when another neighborhood or a college opens. When it
    // writes them is not known yet, so they are written here, as on Main Menu.
    if (inNeighborhood_) {
        saveDecorations();
    }
    const auto folder = hoods_[chosen_].folder;
    openHood_ = chosen_;
    openName_ = college ? college->name : hoods_[chosen_].name;
    openFolder_ = folder;
    openPackage_ = college ? college->package : ts2::content::neighborhoodPackage(folder);
    ts2::diag::step("opening neighborhood " + ts2::diag::utf8(openPackage_.filename()));
    hoodLoadStarted_ = ts2::platform::ticksNs();
    building_ = startNeighborhoodBuild(openPackage_);
    loadingScreen_.open(screen_, uiWidth_, uiHeight_,
                        {kHoodVideo, kHoodIcon, data_.text(kNeighborhoodText, kLoadingText), openName_, kHoodVideoSweep}, hoodLoadStarted_);
}

// The preview's College button lists the neighborhood's colleges, the first one picked. Play opens
// the picked college as the preview's Play opens the neighborhood, and Close goes back to the
// preview.
void Game::openSubHoodChooser() {
    if (chosen_ >= hoods_.size()) {
        return;
    }
    std::vector<app::SubHoodChooser::Item> items;
    for (const auto& c : app::neighborhoodColleges(hoods_[chosen_].folder)) {
        // A college's picture is beside its package, with the package's name.
        items.push_back({c.name, c.description, readImage(c.picture), std::filesystem::path(c.picture).replace_extension(".package")});
    }
    subHoods_.open(screen_, data_, preview_, hoods_[chosen_].name, std::move(items));
}

void Game::subHoodAnswer(const app::SubHoodChooser::Answer& answer) {
    using Kind = app::SubHoodChooser::Answer::Kind;
    if (answer.kind == Kind::Closed) {
        subHoods_.close(screen_);
    } else if (answer.kind == Kind::Play && chosen_ < hoods_.size()) {
        const auto& item = subHoods_.item(answer.played);
        CollegePick college{item.package, item.name};
        subHoods_.close(screen_);
        if (!description_.text().empty()) {
            hoods_[chosen_].description = description_.text();
        }
        description_.unfocus(screen_);
        if (inLot_) {
            screen_.setVisible(preview_, false);
            screen_.setModal(-1);
            closeChooser();
            leaveToCollege_ = std::move(college);
            askToLeave(chosen_);
        } else {
            openNeighborhood(std::move(college));
        }
    }
}

// Opens a college as the main menu opens a neighborhood, with the same loading screen. The game
// shows a college's loading screen with its own picture, which is not ported yet. What the game
// saves or asks when the main neighborhood is left this way is not known yet.
void Game::openCollege(const std::filesystem::path& package, const std::string& name) {
    if (building_.valid() || hoodRefreshing_.valid() || inLot_ || !inNeighborhood_) {
        return;
    }
    colleges_.close(screen_);
    saveDecorations();
    openName_ = name;
    openPackage_ = package;
    ts2::diag::step("opening college " + ts2::diag::utf8(package.filename()));
    hoodLoadStarted_ = ts2::platform::ticksNs();
    building_ = startNeighborhoodBuild(openPackage_);
    loadingScreen_.open(screen_, uiWidth_, uiHeight_,
                        {kHoodVideo, kHoodIcon, data_.text(kNeighborhoodText, kLoadingText), openName_, kHoodVideoSweep}, hoodLoadStarted_);
}

// What a first load of the neighborhood names things with: the packs' titles (UIText "EP Titles")
// and Make New Character's name tables.
app::FirstLoadTexts Game::firstLoadTexts() {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kPackTitles = 1;  // a string id, leakcheck: ok
    app::FirstLoadTexts texts;
    for (std::uint32_t pack = 0; pack < 32; ++pack) {
        // Strings are counted from 1, pack 0 (the base game) being the first.
        texts.packTitles.push_back(data_.text(kUiText, kPackTitles << 16 | (pack + 1)));
    }
    for (const std::uint16_t table : kNameTables) {
        texts.names[table] = data_.texts(kLiveText, table);
        texts.languageNames[table] = data_.languageTexts(kLiveText, table);
    }
    return texts;
}

std::future<Game::Built> Game::startNeighborhoodBuild(const std::filesystem::path& hoodPackage) {
    const std::filesystem::path folder = hoodPackage.parent_path();
    const auto highImposters =
        hoodHighImposters() ? imposterCache(folder, liveHoodPonds(realisticSea_, realisticPonds_)) : std::filesystem::path{};
    // Households whose pictures were drawn before and are kept unsaved need no new ones.
    std::set<std::uint32_t> drawnBefore = unsavedPictureFamilies(folder);
    return std::async(std::launch::async, [assets = assets_, install = install_, folder, hoodPackage, user = options_.user, seed = options_.seed,
                                                lock = options_.lock, firstLoadTexts = firstLoadTexts(), drawnBefore = std::move(drawnBefore),
                                                highImposters, poolStyleSea = realisticSea_, poolStylePonds = realisticPonds_, realisticSky = realisticSky_,
                                                smoothLotSkirts = options_.smoothLotSkirts,
                                                &renderer = renderer_] {
        assets.get()->setRealisticSky(realisticSky);
        ts2::scene::SceneBuilder builder(*assets.get());
        builder.setPoolStyleSea(poolStyleSea);
        builder.setPoolStylePonds(poolStylePonds);
        builder.setSmoothLotSkirts(smoothLotSkirts);
        Built b;
        b.welcomePack = app::setUpFirstLoad(install, user, folder, lock, *assets.get(), firstLoadTexts, seed.value_or(0));
        app::moveStoryAlbums(user, hoodPackage, lock);
        // The panel reads only the neighborhood's files, so its missing family pictures can be
        // built while the rest of the neighborhood is.
        b.panel = app::NeighborhoodUi::read(hoodPackage, user, install);
        if (lock) {
            auto missing = app::NeighborhoodUi::householdsWithoutPictures(b.panel);
            std::erase_if(missing, [&](std::uint32_t family) { return drawnBefore.contains(family); });
            b.pictures = app::startFamilyPictureWorker(install, folder, std::move(missing));
        }
        b.effects = std::make_unique<ts2::content::EffectsFiles>(install);
        auto& effects = *b.effects;
        b.stats = app::buildNeighborhood(builder, install, hoodPackage, effects, seed, &b.times, highImposters);
        app::addPlumbobs(builder, effects, folder, b.stats, b.plumbobs);
        b.scene = std::move(builder.scene());
        app::neighborhoodCamera(b.camera, install, b.stats);
        b.freeRig = ts2::content::findCamera(install, "CameraManNH");
        b.realisticSea = poolStyleSea;
        b.realisticPonds = poolStylePonds;
        if (const auto* file = effects.all()) {
            b.drift = ts2::scene::HoodDrift::load(*file, static_cast<std::uint32_t>(ts2::platform::ticksNs()));
            if (!b.drift) {
                ts2::diag::warning("the neighborhood camera won't drift: the effects file has no usable nhoodcam effect");
            }
        }
        b.id = app::neighborhoodId(hoodPackage);
        // The story album opens on a neighborhood's first visit: when its package's name is not in
        // userProps.xml's visitedNeighborhoods, which then takes it.
        const std::string visitName = ts2::diag::utf8(hoodPackage.stem());
        const auto visited = ts2::content::readUserStringSet(user, kVisitedNeighborhoods);
        if (b.id && std::find(visited.begin(), visited.end(), visitName) == visited.end()) {
            b.storyAlbum = ts2::content::readStoryAlbum(folder, *b.id);
            if (lock) {
                ts2::content::saveToUserStringSet(user, kVisitedNeighborhoods, visitName);
            }
        }
        {
            ts2::diag::Timer timer("neighborhood: make texture levels");
            ts2::scene::makeBlockLevels(b.scene);
        }
        b.gpu = renderer.prepare(b.scene);
        return b;
    });
}

// Shows a neighborhood that finished building with its panel, the menu put away.
void Game::showNeighborhood(Built built) {
    // The last neighborhood's effects play from its effects file, which goes with it.
    hoodEffectPlayer_.reset();
    // The last neighborhood's baking stops.
    freeImposterBaker();
    forgetDecorating();
    hood_ = std::move(built);
    keepUnsavedHoodPictures();
    hoodPictures_.reset();
    tenantPortraits_.reset();
    // Showing another neighborhood makes the one shown before it the last one. Showing the same one
    // again changes neither.
    if (hood_.id && static_cast<std::int16_t>(*hood_.id) != currentHoodId_) {
        lastHoodId_ = currentHoodId_;
        currentHoodId_ = static_cast<std::int16_t>(*hood_.id);
    }
    // Nothing else uses the assets now (no lot loads while a neighborhood does), so the
    // problems noted while loading the last neighborhood can go.
    assets_.get()->warnings.clear();
    ts2::diag::info(std::format("neighborhood {} x {} tiles, {} lots, {} plants, {} decorations, {} of {} lot imposter objects, built in {:.1f} s",
                                hood_.stats.width, hood_.stats.height, hood_.stats.imposters, hood_.stats.plantsShown,
                                hood_.stats.decorationsShown, hood_.stats.imposterObjectsShown, hood_.stats.imposterObjects,
                                secondsSince(hoodLoadStarted_)));
    renderer_.upload(std::move(hood_.gpu));
    renderer_.setImposterLight(hood_.times.now().imposters);
    highlightedLot_ = 0;
    renderer_.show(hoodShown());
    startHoodEffects();
    hoodShownAt_ = ts2::platform::ticksNs();
    orbit_ = hood_.camera;
    hoodDrift_ = hood_.drift;
    hoodFreeRig_ = std::move(hood_.freeRig);
    hoodSea_ = hood_.realisticSea;
    hoodPonds_ = hood_.realisticPonds;
    const std::int32_t hoodType = hood_.panel.hoodType;
    // A sub-neighborhood's top bar names the main neighborhood on its Return button.
    const bool subNeighborhood = openPackage_ != ts2::content::neighborhoodPackage(openFolder_);
    hoodUi_.open(openFolder_, openName_, std::move(hood_.panel), subNeighborhood && openHood_ < hoods_.size() ? hoods_[openHood_].name : std::string{});
    startFamilyPictures(std::move(hood_.pictures));
    startTenantPortraits();
    if (options_.bin == "families") {
        hoodUi_.showBin(app::NeighborhoodUi::Bin::Families);
        drawMissingBinPictures();
    } else if (options_.bin == "lots") {
        hoodUi_.showBin(app::NeighborhoodUi::Bin::Lots);
    } else if (options_.bin == "decorations") {
        hoodUi_.showBin(app::NeighborhoodUi::Bin::Decorations);
    } else if (options_.bin == "options") {
        hoodUi_.showOptions(true);
    } else if (options_.bin == "gameoptions") {
        hoodUi_.showOptions(true);
        hoodUi_.gameOptions().show(true);
    } else if (options_.bin == "audiooptions") {
        waitForAudioIndex();
        hoodUi_.showOptions(true);
        hoodUi_.audioOptions().show(true);
    } else if (options_.bin == "graphicsoptions") {
        hoodUi_.showOptions(true);
        hoodUi_.graphicsOptions().show(true);

    }
    screen_.setVisible(menu_, false);
    screen_.setVisible(preview_, false);
    screen_.setModal(-1);
    // The Welcome dialog takes every click until its OK, as the game runs it modal. So it opens
    // after the chooser's hold on the mouse is let go. Showing a neighborhood takes the pack to
    // welcome, but University's waits for a college to be open: in any other neighborhood it is
    // kept for later.
    constexpr std::uint32_t kUniversityPack = 1;
    constexpr std::int32_t kCollegeType = 2;
    if (hood_.welcomePack != 0) {
        packJustInstalled_ = hood_.welcomePack;
    }
    std::uint32_t welcomePack = std::exchange(packJustInstalled_, 0);
    if (welcomePack == kUniversityPack && hoodType != kCollegeType) {
        packJustInstalled_ = welcomePack;
        welcomePack = 0;
    }
    if (hood_.storyAlbum) {
        storyAlbum_.open(screen_, uiWidth_, uiHeight_, openName_, std::move(*hood_.storyAlbum));
    }
    welcome_.open(screen_, uiWidth_, uiHeight_, welcomePack);
    dropVideos();
    if (options_.bin == "chooser") {
        showChooser();
    } else if (options_.bin == "quit") {
        openQuitBox();
    }
    renderer_.setClearColor(0, 0, 0);
    inNeighborhood_ = true;
    // The opening music fades out over 6 s as the neighborhood's begins.
    if (audio_ && options_.shot.empty()) {
        audio_->fadeOutMusic("splash", 6000);
        audio_->startMusic("nhood");
    }
    startImposterBaker(hoodHighImposters());
    if (options_.createSim) {
        enterCreateSim();
    } else if (options_.lot > 0) {
        enterLot(static_cast<std::uint32_t>(options_.lot));
    } else if (options_.clickX >= 0) {
        const auto id = lotAt(orbit_.camera(), width_, height_, static_cast<float>(options_.clickX), static_cast<float>(options_.clickY),
                              hood_.stats.lotFootprints);
        ts2::diag::step(std::format("clicked lot {}", id));
        if (id) {
            enterLot(id);
        }
    } else if (options_.cardX >= 0) {
        const auto id = lotAt(orbit_.camera(), width_, height_, static_cast<float>(options_.cardX), static_cast<float>(options_.cardY),
                              hood_.stats.lotFootprints);
        if (!hoodUi_.binOpen() && (hoodUi_.forSale(id) || hoodUi_.communityType(id) != 0)) {
            showEmptyLotMessage(id);
        } else if (hoodUi_.clickable(id)) {
            showLotCard(id);
        }
    }
}

// Main Menu in the neighborhood (top bar or options) or in a lot (Advanced Neighborhood Options)
// shows the neighborhood chooser over it, as the game does: no backdrop, and the "from neighborhood"
// buttons, Close and Quit, in place of the start's Quit. The panels under it hide until it closes.
// Picking a neighborhood there opens it as at the start, and from a lot it first leaves the lot.
void Game::showChooser() {
    endCameraDrag();
    screen_.setVisible(screen_.find(menu_, kBackdrop), false);
    screen_.setVisible(screen_.find(menu_, kStartButtons), false);
    screen_.setVisible(screen_.find(menu_, kNeighborhoodButtons), true);
    if (inLot_) {
        lotUi_.hideForFreeCamera(true);
    } else {
        hoodUi_.hideAll(true);
        hoodUi_.showTag(0, 0, 0);
    }
    orbit_.keysOn = false;
    cursors_.show(app::Cursors::kArrow);
    screen_.setVisible(menu_, true);
    if (videos_.empty()) {
        readVideos();
        videosComing_ = true;
    }
    // Opened again, the plumbob plays from its start. Whether the game's does is not known yet.
    playPlumbob();
    screen_.raise(menu_);
    screen_.raise(preview_);  // the preview a tile opens stays over the chooser
    screen_.setModal(menu_);
}

void Game::closeChooser() {
    clickedTile_.reset();  // a tile clicked just before has no preview to open now
    for (auto& name : tileNames_) {
        name.unfocus(screen_);
    }
    screen_.setVisible(menu_, false);
    screen_.setModal(-1);
    if (inLot_) {
        lotUi_.hideForFreeCamera(false);
    } else {
        hoodUi_.hideAll(false);
    }
    orbit_.keysOn = true;
}

// The quit box, with any tile click still waiting for its second click dropped, so no preview
// opens over the box. The camera takes no input while it is open.
void Game::openQuitBox(bool askSave, bool leaving, bool newNeighborhood) {
    clickedTile_.reset();
    clickedLot_ = 0;
    // The box takes the mouse, so a camera drag or turn under way ends here, as its button coming
    // up would never reach the camera.
    endCameraDrag();
    if (inNeighborhood_) {
        hoodUi_.showTag(0, 0, 0);
        cursors_.show(app::Cursors::kArrow);
    }
    orbit_.keysOn = false;
    // On a lot the game pauses while the box is open.
    if (inLot_ && lotLife_ && !quitBox_.isOpen()) {
        pausedBeforeQuitBox_ = lotLife_->paused();
        lotLife_->setPaused(true);
    }
    quitBox_.open(screen_, data_, uiWidth_, uiHeight_, askSave, leaving, newNeighborhood);
}

// The game asks for names when a baby is born, and pauses while it asks. OK puts the speed back as it
// was. Only human babies have their panel shown so far. For others the names stay as they are, as OK
// on the untouched boxes would leave them.
void Game::updateBabyNames() {
    constexpr std::size_t kAge = 0x3A, kGender = 0x41, kSpecies = 0xBA;
    constexpr std::int16_t kBaby = 1;
    auto& world = lotLife_->simulation().world();
    const std::vector<std::int16_t>& asked = world.namesAsked();
    if (asked.empty()) {
        babyNames_.close(screen_);
        return;
    }
    if (babyNames_.isOpen()) {
        return;
    }
    // The game picks the panel by the first Sim (temp 0) and whether a second (temp 1) is there.
    // One Sim older than a baby gets a rename panel, a pet a pet panel, a robot the robot panel.
    // Anyone else gets the baby panel, or the twins panel with a second Sim. Only the panel's
    // boxes are named, the other Sims asked keep their names.
    const std::int16_t first = asked[0], second = asked.size() > 1 ? asked[1] : std::int16_t{0};
    const bool onlyFirst = std::all_of(asked.begin() + 1, asked.end(), [](std::int16_t id) { return id == 0; });
    const bool rename = first != 0 && onlyFirst && world.neighborPersonValue(first, kAge) > kBaby;
    const bool pet = first != 0 && world.neighborPersonValue(first, kSpecies) != 0;
    std::vector<app::BabyNameDialog::Baby> babies;
    for (const std::int16_t id : {first, second}) {
        if (id != 0) {
            const auto name = lotLife_->neighborName(id);
            babies.push_back({world.neighborPersonValue(id, kGender) == 1, name ? name->first : std::string{}});
        }
    }
    // Robots aren't told apart yet and get the baby panels.
    if (first != 0 && !rename && !pet && babyNames_.open(screen_, uiWidth_, uiHeight_, babies)) {
        endCameraDrag();  // the dialog takes the mouse, as the quit box does
        pausedBeforeBabyNames_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("baby names: only the baby and twins panels are shown so far, other names are kept");
        world.answerNames(true, {});
    }
}

namespace {
// The error dialog's buttons, in the game's order.
constexpr std::uint32_t kErrorCancel = 1, kErrorReset = 2, kErrorDelete = 3;
} // namespace

void Game::updateObjectErrors() {
    if (!lotLife_ || errorBox_.isOpen() || quitBox_.isOpen() || babyNames_.isOpen() || phoneBook_.isOpen() || typePicker_.isOpen() ||
        destination_.isOpen() || changeAppearance_.isOpen() || planOutfit_.isOpen() || messageBox_.isOpen()) {
        return;
    }
    auto& sim = lotLife_->simulation();
    if (sim.objectErrors().empty()) {
        return;
    }
    const auto& error = sim.objectErrors().front();
    const auto* object = sim.world().find(error.object);
    const std::string name = object != nullptr ? object->definition.name : std::string("?");
    // The stack trace goes where the game puts its own, the Logs folder of the user folder, named alike.
    // Its lines are the engine's own: the game's file also dumps every global and object.
    const auto logs = openFolder_.parent_path().parent_path() / "Logs";
    const auto file = logs / std::format("ObjectError_{}_t{}.txt", ts2::diag::utf8(openFolder_.filename()), error.tick);
    std::ofstream out;
    if (std::error_code made; !openFolder_.empty() && (std::filesystem::create_directories(logs, made), !made)) {
        out.open(file);
    }
    out << "Build: " << app::buildVersion() << "\n\nObject id: " << error.object << "\nname: " << name << "\nError: " << error.text << "\n";
    // An error from a tree another object ran on it carries only that error's text.
    if (error.run.group != 0) {
        const auto tree = sim.code().behavior(error.run.group, error.run.instance);
        out << "Tree: id " << error.run.instance << " name '" << (tree ? tree->name : std::string()) << "' group "
            << std::format("0x{:08X}", error.run.group) << "\nNode: " << error.run.pc << "\n";
    }
    if (!error.run.calls.empty()) {
        out << "Stack from the bottom: " << error.run.calls << "\n";
    }
    const bool saved = out.is_open() && out.good();
    out.close();
    // The game's text: a first line from its program, the error, then where the trace went.
    std::string body = std::format("An error occurred in object \"{}\" #{}, \nError: {}\n", name, error.object, error.text);
    // The game writes the path with forward slashes.
    std::string path = ts2::diag::utf8(file);
    std::ranges::replace(path, '\\', '/');
    body += saved ? std::format(" The stack trace is saved in \"{}\".", path) : std::string(" The stack trace could not be saved.");
    errorBox_.open(screen_, uiWidth_, uiHeight_, "Object Error", body, {{kErrorCancel, "Cancel"}, {kErrorReset, "Reset"}, {kErrorDelete, "Delete"}});
    endCameraDrag();
    pausedBeforeErrorBox_ = lotLife_->paused();
    lotLife_->setPaused(true);
}

void Game::answerObjectError(std::uint32_t button) {
    using Answer = ts2::sim::LotSimulation::ErrorAnswer;
    if (lotLife_) {
        lotLife_->simulation().answerObjectError(button == kErrorReset ? Answer::Reset : button == kErrorDelete ? Answer::Delete : Answer::Cancel);
        if (pausedBeforeErrorBox_) {
            lotLife_->setPaused(*pausedBeforeErrorBox_);
        }
    }
    pausedBeforeErrorBox_.reset();
    errorBox_.close(screen_);
}

void Game::answerBabyNames() {
    if (lotLife_) {
        lotLife_->simulation().world().answerNames(true, babyNames_.names());
        if (pausedBeforeBabyNames_) {
            lotLife_->setPaused(*pausedBeforeBabyNames_);
        }
    }
    pausedBeforeBabyNames_.reset();
    babyNames_.close(screen_);
}

// The Personal Phonebook lists the Sims the phone call's script put in its object array, with the
// caller's relationship marks, and gives the script the Sim picked. The game pauses while it is
// open, and closing it puts the pause back as it was.
void Game::updatePhoneBook() {
    constexpr std::uint16_t kDialogTexts = 0x12D;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.phoneBookAsked();
    if (asked == nullptr) {
        closePhoneBook();
        return;
    }
    auto pictureOf = [&](std::int16_t neighbor) { return lotUi_.phoneBookPicture(*lotLife_, neighbor); };
    if (phoneBook_.isOpen()) {
        phoneBook_.updatePictures(screen_, pictureOf);
        return;
    }
    // The caller's relationship records towards each Sim: friend or best friend (bits 4 and 5),
    // enemy (7), love (1) and crush (0), and daily plus lifetime for the relationship sort.
    std::map<std::int16_t, app::LotLife::Relationship> relationships;
    for (const auto& r : lotLife_->relationships(asked->asker)) {
        relationships[r.neighbor] = r;
    }
    std::vector<app::PhoneBookDialog::Entry> entries;
    for (const std::int16_t id : asked->neighbors) {
        app::PhoneBookDialog::Entry e;
        e.neighbor = id;
        if (const auto name = lotLife_->neighborName(id)) {
            e.first = name->first;
            e.last = name->last;
        }
        e.picture = pictureOf(id);
        if (const auto it = relationships.find(id); it != relationships.end()) {
            const int flags = it->second.flags;
            e.friendMark = (flags & 0x30) != 0;
            e.enemy = (flags & 0x80) != 0;
            e.love = (flags & 0x02) != 0;
            e.crush = (flags & 0x01) != 0;
            e.relationship = it->second.daily + it->second.lifetime;
        }
        entries.push_back(std::move(e));
    }
    auto& code = lotLife_->simulation().code();
    auto text = [&](std::uint16_t number) {
        return number == 0 ? std::string{} : code.string(asked->textGroup, kDialogTexts, number - 1u).value_or(std::string{});
    };
    if (phoneBook_.open(screen_, uiWidth_, uiHeight_, text(asked->title), text(asked->caption), std::move(entries))) {
        endCameraDrag();  // the dialog takes the mouse, as the quit box does
        pausedBeforePhoneBook_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("phone book: its UI script is missing, the first Sim is called");
        world.answerPhoneBook(asked->neighbors.empty() ? std::nullopt : std::optional<std::int16_t>(asked->neighbors.front()));
    }
}

void Game::answerPhoneBook(std::optional<std::int16_t> picked) {
    if (lotLife_) {
        lotLife_->simulation().world().answerPhoneBook(picked);
    }
    closePhoneBook();
}

void Game::closePhoneBook() {
    if (lotLife_ && pausedBeforePhoneBook_) {
        lotLife_->setPaused(*pausedBeforePhoneBook_);
    }
    pausedBeforePhoneBook_.reset();
    phoneBook_.close(screen_);
}

// The object type picker (Dialog type 0x34) lists object types by catalog name, "Call Sim Options"
// and the Service and Delivery Phonebooks among them, and gives the script the type picked. The game
// pauses while it is open, and closing it puts the pause back as it was.
void Game::updateTypePicker() {
    constexpr std::uint16_t kDialogTexts = 0x12D;
    constexpr std::uint32_t kTypePicture = 1;  // the caption's icon, the picked type's picture 1 (UI-57)
    constexpr std::uint32_t kIconSide = 64;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.typePickerAsked();
    if (asked == nullptr) {
        closeTypePicker();
        return;
    }
    if (typePicker_.isOpen()) {
        return;
    }
    auto& code = lotLife_->simulation().code();
    std::vector<app::TypePickerDialog::Option> options;
    for (const std::uint32_t guid : asked->types) {
        const auto* type = code.objectType(guid);
        if (type == nullptr) {
            ts2::diag::warnOnce("object type picker: an unknown object type is left out of the list (UI-57)");
            continue;
        }
        const auto set = static_cast<std::uint16_t>(type->definition.field(ts2::objd::field::kCatalogStringsId));
        options.push_back({guid, code.catalogString(type->group, set, 0).value_or(std::string{}), code.image(type->group, kTypePicture, kIconSide)});
    }
    auto text = [&](std::uint16_t number) {
        return number == 0 ? std::string{} : code.string(asked->textGroup, kDialogTexts, number - 1u).value_or(std::string{});
    };
    if (typePicker_.open(screen_, uiWidth_, uiHeight_, text(asked->title), text(asked->caption), std::move(options))) {
        endCameraDrag();  // the dialog takes the mouse, as the quit box does
        pausedBeforeTypePicker_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("object type picker: its UI script is missing, the first type is picked");
        world.answerTypePicker(asked->types.empty() ? std::nullopt : std::optional<std::uint32_t>(asked->types.front()));
    }
}

void Game::answerTypePicker(std::optional<std::uint32_t> picked) {
    if (lotLife_) {
        lotLife_->simulation().world().answerTypePicker(picked);
    }
    closeTypePicker();
}

void Game::closeTypePicker() {
    if (lotLife_ && pausedBeforeTypePicker_) {
        lotLife_->setPaused(*pausedBeforeTypePicker_);
    }
    pausedBeforeTypePicker_.reset();
    typePicker_.close(screen_);
}

// "Where would you like to go?" (Dialog type 0x1E) lists the lots the trip can go to by the names
// and descriptions their neighborhood saved, with the line the asking script names, and gives the
// script the lot picked. The game pauses while it is open, and closing it puts the pause back.
void Game::updateDestination() {
    constexpr std::uint16_t kDialogTexts = 0x12D;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.destinationAsked();
    if (asked == nullptr) {
        closeDestination();
        return;
    }
    if (destination_.isOpen()) {
        return;
    }
    // The lot descriptions of the neighborhood's packages, its own and its sub-neighborhoods'.
    std::map<std::int32_t, ts2::nhood::LotDescription> descriptions;
    const std::filesystem::path folder = lotFile_.parent_path().parent_path();
    std::error_code ec;
    for (const auto& file : std::filesystem::directory_iterator(folder, ec)) {
        if (file.path().extension() != ".package") {
            continue;
        }
        try {
            ts2::dbpf::Package package{file.path()};
            for (const auto& e : package.entries()) {
                if (e.key.type == ts2::nhood::kLotDescriptionType) {
                    descriptions[static_cast<std::int32_t>(e.key.instance)] = ts2::nhood::parseLotDescription(package.read(e));
                }
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("destination box: a neighborhood package that can't be read is left out: ") + ex.what());
        }
    }
    std::vector<app::DestinationDialog::Lot> lots;
    for (const std::int32_t id : asked->lots) {
        const auto it = descriptions.find(id);
        lots.push_back({id, it != descriptions.end() ? it->second.name : std::string{}, it != descriptions.end() ? it->second.description : std::string{}});
    }
    auto& code = lotLife_->simulation().code();
    const std::string message = asked->message == 0 ? std::string{} : code.string(asked->textGroup, kDialogTexts, asked->message - 1u).value_or(std::string{});
    if (destination_.open(screen_, uiWidth_, uiHeight_, message, std::move(lots))) {
        endCameraDrag();  // the dialog takes the mouse, as the quit box does
        pausedBeforeDestination_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("destination box: its UI script is missing, the trip is cancelled");
        world.answerDestination(std::nullopt);
    }
}

void Game::answerDestination(std::optional<std::int32_t> lot) {
    if (lotLife_) {
        auto& world = lotLife_->simulation().world();
        const auto* asked = world.destinationAsked();
        world.answerDestination(lot && asked ? std::optional(ts2::sim::World::Destination{asked->neighborhood, *lot}) : std::nullopt);
    }
    closeDestination();
}

void Game::closeDestination() {
    if (lotLife_ && pausedBeforeDestination_) {
        lotLife_->setPaused(*pausedBeforeDestination_);
    }
    pausedBeforeDestination_.reset();
    destination_.close(screen_);
}

namespace {

// The game's cache of Create-A-Sim pictures, read as the dialog asks, with the pictures drawn while
// it is open added in one write when it closes.
class CasPictureCache {
public:
    explicit CasPictureCache(std::filesystem::path file) : file_(std::move(file)), cache_(file_, ts2::content::ObjectThumbnails::kCasType) {}
    CasPictureCache(const CasPictureCache&) = delete;
    CasPictureCache& operator=(const CasPictureCache&) = delete;
    ~CasPictureCache() {
        if (!drawn_.empty()) {
            cache_ = ts2::content::ObjectThumbnails(std::filesystem::path{});  // closes the file before it is written
            ts2::content::storeThumbnails(file_, drawn_);
        }
    }
    // The picture filed under instance `low` and high instance `high` (0 for face overlays, a clothing
    // piece's own instance for its picture), the game's or one drawn this time.
    std::optional<ts2::tga::Pixels> picture(std::uint32_t low, std::uint32_t high = 0) {
        constexpr std::uint32_t kMaxSide = 256;
        for (const auto& [key, picture] : drawn_) {
            if (key.instance == low && key.instanceHigh == high) {
                return picture;
            }
        }
        return cache_.pictureAt(high, low, kMaxSide);
    }
    void add(std::uint32_t low, const ts2::tga::Pixels& picture, std::uint32_t high = 0) {
        constexpr std::uint32_t kOwnGroup = 0xFFFFFFFF;
        drawn_.push_back({{ts2::content::ObjectThumbnails::kCasType, kOwnGroup, low, high}, picture});
    }

private:
    std::filesystem::path file_;
    ts2::content::ObjectThumbnails cache_;
    std::vector<std::pair<ts2::dbpf::ResourceKey, ts2::tga::Pixels>> drawn_;
};

} // namespace

// The appearance editor (Dialog type 0x15) opens on the Sim at a mirror or dresser. The game pauses
// while it is open, and closing it puts the pause back as it was.
void Game::updateChangeAppearance() {
    auto& world = lotLife_->simulation().world();
    if (world.changeAppearanceAsked() == nullptr) {
        closeChangeAppearance();
        return;
    }
    // Another Sim's request shown in place of the one open (its Sim was removed) gets its own dialog.
    if (changeAppearance_.isOpen() && changeAppearanceSim_ != world.changeAppearanceAsked()->asker) {
        closeChangeAppearance();
    }
    if (changeAppearance_.isOpen()) {
        changeAppearance_.update(screen_, appearanceShown_ && tickViewSim(appearanceShown_->sim));
        return;
    }
    if (changeAppearance_.open(screen_, uiWidth_, uiHeight_)) {
        changeAppearanceSim_ = world.changeAppearanceAsked()->asker;
        const auto offered = lotLife_->appearanceHairs(world.changeAppearanceAsked()->asker);
        auto shared = std::make_shared<const LotLife::AppearanceHairs>(offered);
        app::ChangeAppearanceDialog::HairSource source;
        source.hairsOf = [this, shared](const std::string& tone, bool onlyTone) { return lotLife_->appearanceHairs(*shared, tone, onlyTone); };
        source.pictureOf = [this, age = offered.age, gender = offered.gender](const auto& hair) { return drawHairPicture(age, gender, hair); };
        source.toneOf = [this](const auto& hair) { return lotLife_->hairTone(hair); };
        source.outfitHair = [this, shared](const auto& hair, std::uint32_t category, const std::string& tone, bool customTones) {
            return lotLife_->outfitHair(*shared, hair, category, tone, customTones);
        };
        source.simView = [this, shared](const ts2::scene::HairSlots& slots, const std::vector<std::string>& faceFamilies,
                                        const std::string& faceTone, const std::string& tone, unsigned width, unsigned height, float turn) {
            return drawSimView(*shared, slots, faceFamilies, faceTone, tone, width, height, turn);
        };
        // The worn makeup comes first, as the Sim view drawn with the hairs shows it.
        app::ChangeAppearanceDialog::OverlaySource overlays;
        overlays.overlaysOf = [this, shared](const std::vector<std::uint32_t>& subtypes, const std::vector<std::uint32_t>& bins,
                                             const std::string& hairTone) {
            std::vector<app::ChangeAppearanceDialog::OverlayChoice> choices;
            for (const auto& o : lotLife_->appearanceOverlays(*shared, hairTone, subtypes, bins)) {
                choices.push_back({o.family, o.product, o.icon, o.subtype, o.bin, o.mesh});
            }
            return choices;
        };
        overlays.binOf = [this, shared](const std::string& family) { return lotLife_->overlayBin(*shared, family); };
        // A picture the game has drawn before is read from its cache, as the game reads it. Only the
        // others are drawn, and each is added to the cache as the game adds the pictures it draws.
        auto casPictures = std::make_shared<CasPictureCache>(openFolder_.parent_path().parent_path() / "Thumbnails" / "CASThumbnails.package");
        overlays.pictureOf = [this, casPictures, age = offered.age, gender = offered.gender](
                                 const app::ChangeAppearanceDialog::OverlayChoice& choice, const std::string& hairTone) {
            const std::string name = lotLife_->overlayPictureName(age, gender, choice.family, hairTone);
            if (!name.empty()) {
                if (auto cached = casPictures->picture(ts2::hash::crc32(name))) {
                    return cached;
                }
            }
            // The game shows eyebrows (overlays of kind 1, mesh ones too) close up, every other overlay on the whole face.
            constexpr std::uint32_t kEyebrows = 1;
            auto picture = drawOverlayPicture(age, gender, choice.family, choice.subtype == kEyebrows, hairTone);
            if (picture && !name.empty()) {
                casPictures->add(ts2::hash::crc32(name), *picture);
            }
            return picture;
        };
        constexpr std::uint32_t kElder = 0x10;
        changeAppearance_.setOverlays(screen_, std::move(overlays), lotLife_->appearanceWornOverlays(offered),
                                      LotLife::facialHairTone(offered), (offered.age & kElder) != 0);
        changeAppearance_.setHairs(screen_, offered.tone, offered.slots, std::move(source));
        changeAppearance_.setTabs(screen_, lotLife_->appearanceTabs(offered));
        endCameraDrag();  // the dialog takes the mouse, as the quit box does
        pausedBeforeChangeAppearance_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("Change Appearance: its UI script is missing, the look is left as it is");
        world.answerChangeAppearance(false);
    }
}

void Game::updatePlanOutfit() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.planOutfitAsked();
    if (asked == nullptr) {
        closePlanOutfit();
        return;
    }
    // Another Sim's request shown in place of the one open (its Sim was removed) gets its own dialog.
    if (planOutfit_.isOpen() && planOutfitSim_ != asked->asker) {
        closePlanOutfit();
    }
    if (planOutfit_.isOpen()) {
        planOutfit_.update(screen_, planOutfitShown_ && tickViewSim(planOutfitShown_->sim));
        return;
    }
    if (!planOutfit_.open(screen_, uiWidth_, uiHeight_)) {
        ts2::diag::warnOnce("Plan Outfit: its UI script is missing, the outfit is left as it is");
        world.answerPlanOutfit(false);
        return;
    }
    planOutfitSim_ = asked->asker;
    const std::uint32_t category = asked->category;
    auto sim = std::make_shared<const LotLife::AppearanceHairs>(lotLife_->appearanceHairs(asked->asker));
    // The pieces the Sim wears in the category: the first of each of its lists there.
    const auto worn = [&](std::uint32_t part) -> std::optional<ts2::scenegraph::Link> {
        const auto it = sim->data.lists.find(category << 16 | part);
        return it != sim->data.lists.end() && !it->second.empty() ? std::optional(it->second.front()) : std::nullopt;
    };
    constexpr std::uint32_t kTop = 0x04, kBody = 0x08, kBottom = 0x10;
    // A picture the game has drawn before is read from its cache, as the game reads it. Only the
    // others are drawn, and each is added to the cache as the game adds the pictures it draws.
    auto casPictures = std::make_shared<CasPictureCache>(openFolder_.parent_path().parent_path() / "Thumbnails" / "CASThumbnails.package");
    app::PlanOutfitDialog::Source source;
    source.pictureOf = [this, sim, casPictures](const ts2::scenegraph::Link& piece, bool) {
        const std::string name = lotLife_->clothingPictureName(sim->age, sim->gender, piece);
        if (!name.empty()) {
            if (auto cached = casPictures->picture(ts2::hash::crc32(name), piece.instance)) {
                return cached;
            }
        }
        auto picture = drawClothingPicture(sim->age, sim->gender, piece);
        if (picture && !name.empty()) {
            casPictures->add(ts2::hash::crc32(name), *picture, piece.instance);
        }
        return picture;
    };
    source.worn = ts2::scene::wornOutfit(sim->data, category);
    source.planned = [sim, category](const ts2::scene::OutfitPick& pick) { return ts2::scene::plannedOutfit(sim->data, category, pick); };
    source.simView = [this, sim](const auto& planned, unsigned width, unsigned height, float turn) {
        return drawPlanOutfitView(*sim, planned, width, height, turn);
    };
    planOutfit_.setRack(screen_, lotLife_->outfitRack(*sim, category), worn(kTop), worn(kBottom), worn(kBody), std::move(source));
    endCameraDrag();  // the dialog takes the mouse, as the quit box does
    pausedBeforePlanOutfit_ = lotLife_->paused();
    lotLife_->setPaused(true);
}

void Game::answerPlanOutfit(bool ok) {
    if (lotLife_) {
        auto& world = lotLife_->simulation().world();
        const auto* asked = world.planOutfitAsked();
        bool changed = false;
        if (ok && asked != nullptr && planOutfit_.isOpen() && planOutfitSim_ == asked->asker) {
            changed = lotLife_->wearPlannedOutfit(asked->asker, asked->category, planOutfit_.planned());
            // The game drops the Sim's portrait pictures here, so they are drawn again from its outfits.
            if (changed) {
                portraitRedraw_ = asked->asker;
                portraitFromData_ = true;
            }
        }
        // An OK that changed nothing is a Cancel, as the game answers it.
        world.answerPlanOutfit(ok && changed);
    }
    closePlanOutfit();
}

void Game::closePlanOutfit() {
    if (planOutfit_.turning()) {
        pf::showCursor();
    }
    if (lotLife_ && pausedBeforePlanOutfit_) {
        lotLife_->setPaused(*pausedBeforePlanOutfit_);
    }
    pausedBeforePlanOutfit_.reset();
    planOutfitSim_.reset();
    dropPlanOutfitSim();
    planOutfit_.close(screen_);
}

Game::ViewSim Game::keepViewSim(ts2::scene::Actor actor) {
    renderer_.addMaterials(lot_);
    renderer_.addMeshes(lot_);
    // Hidden, it is drawn in the view only and never on the lot.
    const auto hide = [&](std::size_t instance) {
        lot_.instances[instance].hidden = true;
        renderer_.setInstance(lot_, instance);
    };
    for (const auto& s : actor.skinned) {
        hide(s.instance);
    }
    for (const auto& h : actor.held) {
        hide(h.instance);
    }
    return {std::move(actor), {}};
}

void Game::dropViewSim(const ViewSim& sim) {
    if (!lotLife_) {
        return;
    }
    lotLife_->removePictureSim(lot_, sim.actor);
    for (const auto& s : sim.actor.skinned) {
        renderer_.setInstance(lot_, s.instance);
    }
    for (const auto& h : sim.actor.held) {
        renderer_.setInstance(lot_, h.instance);
    }
}

// The view runs on real time, at most 100 ms a frame.
bool Game::tickViewSim(ViewSim& sim) {
    constexpr std::uint64_t kLongestNs = 100'000'000;
    const std::uint64_t now = ts2::platform::ticksNs();
    sim.frame = static_cast<double>(std::min(now - viewSimTickedAt_, kLongestNs)) / 1e9;
    viewSimTickedAt_ = now;
    return ts2::scene::hairSwings(sim.hair.motion);
}

void Game::dropAppearanceSim() {
    if (appearanceShown_) {
        dropViewSim(appearanceShown_->sim);
    }
    appearanceShown_.reset();
}

void Game::dropPlanOutfitSim() {
    if (planOutfitShown_) {
        dropViewSim(planOutfitShown_->sim);
    }
    planOutfitShown_.reset();
}

std::optional<ts2::tga::Pixels> Game::drawClothingPicture(std::uint32_t age, std::uint32_t gender, const ts2::scenegraph::Link& piece) {
    if (!lotLife_) {
        return std::nullopt;
    }
    const auto view = lotLife_->clothingPictureView(age, piece);
    const auto actor = view ? lotLife_->addClothingPictureSim(lot_, age, gender, piece) : std::nullopt;
    return actor ? drawCasPicture(age, *actor, *view,
                                  ts2::scene::clothingPicturePose(ts2::scene::pictureAge(age), lotLife_->pieceParts(piece)))
                 : std::nullopt;
}

std::optional<ts2::tga::Pixels> Game::drawPlanOutfitView(const LotLife::AppearanceHairs& sim,
                                                         const std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>& planned,
                                                         unsigned width, unsigned height, float turn) {
    if (!lotLife_) {
        return std::nullopt;
    }
    // Building the Sim takes most of the time, so turning it uses the one built for the outfit.
    if (!planOutfitShown_ || planOutfitShown_->outfit != planned) {
        dropPlanOutfitSim();
        auto built = lotLife_->addPlanOutfitSim(lot_, sim, planned);
        if (!built) {
            return std::nullopt;
        }
        planOutfitShown_ = PlanOutfitShown{planned, keepViewSim(std::move(*built))};
    }
    auto& shown = planOutfitShown_->sim;
    shown.hair.seconds += std::exchange(shown.frame, 0);
    auto view = app::drawOutfitView(lot_, renderer_, lotLife_->animations(), shown.actor, ts2::scene::simViewPose(shown.actor.age), width,
                                    height, turn, shown.hair);
    renderer_.show(lotShown());
    return view;
}

std::optional<ts2::tga::Pixels> Game::drawHairPicture(std::uint32_t age, std::uint32_t gender, const ts2::scenegraph::Link& hair) {
    if (!lotLife_) {
        return std::nullopt;
    }
    const auto view = lotLife_->hairPictureView(age);
    const auto actor = view ? lotLife_->addHairPictureSim(lot_, age, gender, hair) : std::nullopt;
    return actor ? drawCasPicture(age, *actor, *view) : std::nullopt;
}

std::optional<ts2::tga::Pixels> Game::drawOverlayPicture(std::uint32_t age, std::uint32_t gender, const std::string& family, bool brows,
                                                         const std::string& hairTone) {
    if (!lotLife_) {
        return std::nullopt;
    }
    const auto view = lotLife_->overlayPictureView(age, brows);
    const auto actor = view ? lotLife_->addOverlayPictureSim(lot_, age, gender, family, hairTone) : std::nullopt;
    return actor ? drawCasPicture(age, *actor, *view) : std::nullopt;
}

std::optional<ts2::tga::Pixels> Game::drawCasPicture(std::uint32_t age, const ts2::scene::Actor& actor, const ts2::scene::PictureView& view,
                                                     const std::string& pose) {
    const auto send = [&] {
        for (const auto& s : actor.skinned) {
            renderer_.setInstance(lot_, s.instance);
        }
        for (const auto& h : actor.held) {
            renderer_.setInstance(lot_, h.instance);
        }
    };
    renderer_.addMaterials(lot_);
    renderer_.addMeshes(lot_);
    send();
    auto picture = app::drawPartPicture(lot_, renderer_, lotLife_->animations(), actor,
                                        pose.empty() ? ts2::scene::picturePose(ts2::scene::pictureAge(age)) : pose, view);
    // The Sim leaves the lot at once, so it is never drawn there.
    lotLife_->removePictureSim(lot_, actor);
    send();
    renderer_.show(lotShown());
    return picture;
}

std::optional<ts2::tga::Pixels> Game::drawObjectPicture(std::uint32_t guid, std::uint32_t named) {
    return lotLife_ ? drawPicture(lotLife_->addObjectPicture(lot_, guid, named)) : std::nullopt;
}

std::optional<ts2::tga::Pixels> Game::drawColourPicture(const std::string& model, const std::vector<std::pair<std::string, std::string>>& colours) {
    if (!lotLife_) {
        return std::nullopt;
    }
    std::vector<ts2::scenegraph::MaterialOverride> overrides;
    for (const auto& [material, subset] : colours) {
        overrides.push_back({material, ts2::scene::lower(subset)});
    }
    return drawPicture(lotLife_->addModelPicture(lot_, model, overrides));
}

std::optional<ts2::tga::Pixels> Game::drawPicture(const std::optional<LotLife::ObjectPicture>& picture) {
    if (!picture) {
        return std::nullopt;
    }
    renderer_.addMaterials(lot_);
    renderer_.addMeshes(lot_);
    renderer_.setInstance(lot_, picture->instance);
    std::vector<std::uint8_t> visible(lot_.instances.size(), 0);
    visible[picture->instance] = 1;
    renderer_.show(std::move(visible));
    const auto& view = picture->view;
    ts2::render::Camera camera;
    camera.eye = view.eye;
    camera.target = view.target;
    camera.up = view.up;
    camera.fovY = view.fovY;
    camera.nearPlane = view.nearPlane;
    camera.farPlane = view.farPlane;
    auto image = renderer_.drawInstancesToImage(camera, ts2::scene::kObjectPictureSize, ts2::scene::kObjectPictureSize, view.lighting, true);
    // The model leaves the lot at once, so it is never drawn there.
    lotLife_->removeObjectPicture(lot_, picture->instance);
    renderer_.setInstance(lot_, picture->instance);
    renderer_.show(lotShown());
    if (!image) {
        return std::nullopt;
    }
    return ts2::tga::Pixels{image->width, image->height, std::move(image->rgba)};
}

std::optional<ts2::tga::Pixels> Game::drawSimView(const LotLife::AppearanceHairs& sim, const ts2::scene::HairSlots& slots,
                                                  const std::vector<std::string>& faceFamilies, const std::string& faceTone,
                                                  const std::string& tone, unsigned width, unsigned height, float turn) {
    if (!lotLife_) {
        return std::nullopt;
    }
    // The Sim is rebuilt only when its looks change. Its hair then starts anew.
    AppearanceLooks looks{slots, faceFamilies, faceTone, tone};
    if (!appearanceShown_ || appearanceShown_->looks != looks) {
        dropAppearanceSim();
        auto built = lotLife_->addSimViewSim(lot_, sim, slots, faceFamilies, faceTone, tone);
        if (!built) {
            return std::nullopt;
        }
        appearanceShown_ = AppearanceShown{std::move(looks), keepViewSim(std::move(*built))};
    }
    auto& shown = appearanceShown_->sim;
    shown.hair.seconds += std::exchange(shown.frame, 0);
    auto view = app::drawSimView(lot_, renderer_, lotLife_->animations(), shown.actor, ts2::scene::simViewPose(shown.actor.age), width, height,
                                 turn, shown.hair);
    renderer_.show(lotShown());
    return view;
}

void Game::answerChangeAppearance(bool ok) {
    if (lotLife_) {
        auto& world = lotLife_->simulation().world();
        if (const auto* asked = world.changeAppearanceAsked();
            ok && asked != nullptr && changeAppearance_.isOpen() && changeAppearanceSim_ == asked->asker) {
            lotLife_->wearAppearanceHairs(asked->asker, changeAppearance_.hairSlots(), changeAppearance_.hairTone());
            if (changeAppearance_.faceChanged()) {
                lotLife_->wearAppearanceFace(asked->asker, changeAppearance_.faceFamilies(), changeAppearance_.faceTone());
            }
            portraitRedraw_ = asked->asker;
        }
        world.answerChangeAppearance(ok);
    }
    closeChangeAppearance();
}

void Game::closeChangeAppearance() {
    if (changeAppearance_.turning()) {
        pf::showCursor();
    }
    if (lotLife_ && pausedBeforeChangeAppearance_) {
        lotLife_->setPaused(*pausedBeforeChangeAppearance_);
    }
    pausedBeforeChangeAppearance_.reset();
    changeAppearanceSim_.reset();
    dropAppearanceSim();
    changeAppearance_.close(screen_);
}

// The message box's buttons by the game's ids, the first button 2. A button with no text of its
// own reads OK (type 0 and 4), Yes, No or Cancel from the UI texts. The game pauses while it is
// open, and the box stays until a button is pressed.
void Game::updateMessage() {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C;
    constexpr std::uint32_t kOkText = 0x008E0001, kCancelText = 0x008E0002, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
    constexpr std::uint32_t kFirstButton = 2;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.messageAsked();
    if (asked == nullptr) {
        closeMessage();
        return;
    }
    // Another request in the shown one's place (its asker left the lot, or asked anew) shows in its own box.
    if (messageBox_.isOpen() && (asked->asker != messageAsker_ || asked->message != messageText_)) {
        closeMessage();
    }
    if (messageBox_.isOpen()) {
        // Unanswered, a box presses its last button once its time is up, the game paused or not.
        if (messageTimeoutNs_ != 0 && ts2::platform::ticksNs() >= messageTimeoutNs_) {
            answerMessage(static_cast<std::uint8_t>(asked->buttons.empty() ? 0 : asked->buttons.size() - 1));
        }
        return;
    }
    std::optional<ts2::tga::Pixels> picture;
    if (asked->pictureNeighbor != 0 || asked->pictureType != 0) {
        // A Sim shows the middle of its portrait, its head and shoulders.
        picture = framedPicture(lotUi_.messagePicture(*lotLife_, asked->pictureNeighbor, asked->pictureType));
        // The box waits a moment for a portrait still being read.
        constexpr std::uint64_t kMostWaitNs = 2'000'000'000;
        const std::uint64_t now = ts2::platform::ticksNs();
        if (!picture && messageAskedAt_ == 0) {
            messageAskedAt_ = now;
        }
        if (!picture && now - messageAskedAt_ < kMostWaitNs) {
            return;
        }
    }
    messageAskedAt_ = 0;
    const bool yesNo = asked->buttons.size() > 1;
    const std::array<std::uint32_t, 3> usual{yesNo ? kYesText : kOkText, kNoText, kCancelText};
    std::vector<app::DialogBox::Button> buttons;
    for (std::size_t i = 0; i < asked->buttons.size() && i < usual.size(); ++i) {
        const std::string& own = asked->buttons[i];
        buttons.push_back({kFirstButton + static_cast<std::uint32_t>(i), own.empty() ? data_.text(kUiText, usual[i]) : own});
    }
    messageBox_.open(screen_, uiWidth_, uiHeight_, asked->title, asked->message, buttons, picture ? &*picture : nullptr);
    messageAsker_ = asked->asker;
    messageText_ = asked->message;
    // Every type but 4 has a time limit: 13 seconds and a quarter second for each letter of its text.
    constexpr std::uint64_t kTimeoutNs = 13'000'000'000, kTimeoutPerLetterNs = 250'000'000;
    constexpr std::uint8_t kMessageNoTimeout = 4;
    const auto letters = static_cast<std::uint64_t>(std::ranges::count_if(asked->message, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
    messageTimeoutNs_ = asked->type == kMessageNoTimeout ? 0 : ts2::platform::ticksNs() + kTimeoutNs + letters * kTimeoutPerLetterNs;
    endCameraDrag();  // the dialog takes the mouse, as the quit box does
    pausedBeforeMessage_ = lotLife_->paused();
    lotLife_->setPaused(true);
}

// A message box's 40 x 40 picture in its frame, 44 x 44: the UI's background picture, the picture
// in its middle, the frame over both, and the shape picture's alpha cutting the corners. None when
// there is no picture or the UI pictures are missing.
std::optional<ts2::tga::Pixels> Game::framedPicture(const std::optional<ts2::tga::Pixels>& picture) {
    constexpr std::uint32_t kBackground = 0xE9000005, kFrame = 0xE9000006, kShape = 0xE9000007;
    if (!picture) {
        return std::nullopt;
    }
    auto out = screen_.data().image(kImages, kBackground);
    const auto frame = screen_.data().image(kImages, kFrame);
    const auto shape = screen_.data().image(kImages, kShape);
    if (!out || !frame || !shape || frame->width != out->width || frame->height != out->height || shape->width != out->width ||
        shape->height != out->height || picture->width > out->width || picture->height > out->height) {
        ts2::diag::warnOnce("message box: its picture frame is missing, the picture is left out");
        return std::nullopt;
    }
    // Draws `top` over `out` at (x, y) by its alpha.
    auto over = [&](const ts2::tga::Pixels& top, std::uint32_t x, std::uint32_t y) {
        for (std::uint32_t ty = 0; ty < top.height; ++ty) {
            for (std::uint32_t tx = 0; tx < top.width; ++tx) {
                const std::size_t from = (static_cast<std::size_t>(ty) * top.width + tx) * 4;
                const std::size_t to = (static_cast<std::size_t>(ty + y) * out->width + tx + x) * 4;
                const int a = top.rgba[from + 3];
                for (int c = 0; c < 3; ++c) {
                    out->rgba[to + c] = static_cast<std::uint8_t>((top.rgba[from + c] * a + out->rgba[to + c] * (255 - a) + 127) / 255);
                }
            }
        }
    };
    over(*picture, (out->width - picture->width) / 2, (out->height - picture->height) / 2);
    over(*frame, 0, 0);
    for (std::size_t i = 3; i < out->rgba.size(); i += 4) {
        out->rgba[i] = shape->rgba[i];
    }
    return out;
}

void Game::answerMessage(std::uint8_t button) {
    if (lotLife_) {
        lotLife_->simulation().world().answerMessage(button);
    }
    closeMessage();
}

void Game::closeMessage() {
    if (lotLife_ && pausedBeforeMessage_) {
        lotLife_->setPaused(*pausedBeforeMessage_);
    }
    pausedBeforeMessage_.reset();
    messageAskedAt_ = 0;
    messageTimeoutNs_ = 0;
    messageBox_.close(screen_);
}

// A script's Exit Lot goes as the game's leave-lot command does without its save question: a lot
// that has changed is saved first, then the neighborhood it is in opens. A failed save stays on the
// lot. The game opens another neighborhood for another id and the main menu for an id it doesn't
// know, which only the tutorial asks for. Neither is done yet.
void Game::updateExitLot() {
    constexpr std::size_t kCurrentNeighborhoodGlobal = 0x28;
    const auto id = lotLife_->simulation().world().takeExitLot();
    if (!id || !inLot_ || afterShownSave_) {
        return;
    }
    const auto globals = lotLife_->simulation().globals();
    if (globals.size() <= kCurrentNeighborhoodGlobal || static_cast<std::uint16_t>(globals[kCurrentNeighborhoodGlobal]) != *id) {
        ts2::diag::warnOnce(std::format("Exit Lot to neighborhood {} isn't done yet, only to the one the lot is in", *id));
        return;
    }
    ts2::diag::step("Exit Lot (script)");
    if (!lotChanged()) {
        leaveFor(std::nullopt);
        return;
    }
    saveLotShown([this](const std::string& problem) {
        if (!problem.empty()) {
            ts2::diag::error("the lot could not be saved: " + problem);
            return;
        }
        if (inLot_) {
            leaveFor(std::nullopt);
        }
    });
}

// A script's ask to go to another lot. The game saves the lot left with its neighborhood when the
// lot may be saved (flags 0x7900), as when its family leaves home, else only the neighborhood, as when
// it leaves a community lot for home. Then the other lot opens with no family and with the trip,
// which is over once the family heads home. Lot 0 is the neighborhood. Here the neighborhood shows
// between the two lots, where the game shows its loading screen.
void Game::updateTravel() {
    constexpr std::size_t kCurrentNeighborhoodGlobal = 0x28;
    constexpr std::uint32_t kSavedFlags = 0x7900;
    // A request waits while a save the player asked for is under way.
    if (!inLot_ || afterShownSave_) {
        return;
    }
    ts2::sim::World& world = lotLife_->simulation().world();
    const auto request = world.takeTravel();
    if (!request) {
        return;
    }
    const auto globals = lotLife_->simulation().globals();
    if (globals.size() <= kCurrentNeighborhoodGlobal || globals[kCurrentNeighborhoodGlobal] != request->neighborhood) {
        ts2::diag::warnOnce(std::format("travel to neighborhood {} isn't done yet, only to lots of the one the lot is in", request->neighborhood));
        return;
    }
    const std::uint32_t lot = static_cast<std::uint32_t>(request->lot);
    const auto trip = world.tripEnded() ? std::nullopt : std::optional(world.lotTrip());
    ts2::diag::step(std::format("travel to lot {}", lot));
    // The game saves for a trip without the "Saving Lot" box.
    if (const std::string problem = saveLot((request->flags & kSavedFlags) == kSavedFlags); !problem.empty()) {
        ts2::diag::error("the lot could not be saved: " + problem);
        return;
    }
    if (lot != 0) {
        travelTo_ = lot;
        travelTrip_ = trip;
    }
    leaveFor(std::nullopt);
}

void Game::askToLeave(std::optional<std::size_t> hood, bool newNeighborhood) {
    if (!lotChanged()) {
        leaveFor(hood);
        return;
    }
    leaveTo_ = hood;
    openQuitBox(true, true, newNeighborhood);
}

void Game::leaveFor(std::optional<std::size_t> hood) {
    if (hood_.gpu.get() == nullptr && inLot_) {
        leavingFor_ = hood;
        if (!hoodPreparing_.valid()) {
            if (lotLife_) {
                lotLife_->setPaused(true);
            }
            hoodPreparing_ = std::async(std::launch::async, [&renderer = renderer_, &scene = hood_.scene] { return renderer.prepare(scene); });
        }
        return;
    }
    leaveLotFor(hood);
}

void Game::leaveLotFor(std::optional<std::size_t> hood) {
    leaveLot();
    if (!collegesAfterLot_.empty()) {
        lotAfterColleges_ = enteredLot_;
        const auto templates = app::collegeTemplates(install_, openFolder_);
        const auto first = std::find_if(templates.begin(), templates.end(), [&](const auto& t) { return t.id == collegesAfterLot_.front(); });
        showCollegeLoading(first != templates.end() ? first->name : std::string{});
    }
    auto college = std::exchange(leaveToCollege_, std::nullopt);
    if (hood && college && *hood < hoods_.size()) {
        chosen_ = *hood;
        openNeighborhood(std::move(college));
    } else if (hood && *hood != openHood_ && *hood < hoods_.size()) {
        chosen_ = *hood;
        openNeighborhood();
    }
}

void Game::closeQuitBox() {
    if (inLot_ && lotLife_ && quitBox_.isOpen() && pausedBeforeQuitBox_) {
        lotLife_->setPaused(*pausedBeforeQuitBox_);
    }
    pausedBeforeQuitBox_.reset();
    quitBox_.close(screen_);
    orbit_.keysOn = !chooserOpen();
}

// A click on a lot starts a short wait: a second click within it enters a lot a household lives
// on, a lot for sale or a community lot no neighbor owns, otherwise the lot's card opens when it
// ends. A click on no lot that can be clicked closes the card. With no bin open a lot for sale or a
// community lot shows a message instead.
void Game::lotClicked(float x, float y) {
    const auto id = lotAt(orbit_.camera(), width_, height_, x, y, hood_.stats.lotFootprints);
    if (hoodUi_.movingFamily() != nullptr) {
        moveInClicked(id);
        return;
    }
    if (!hoodUi_.clickable(id)) {
        clickedLot_ = 0;
        hoodUi_.hideCard();
        return;
    }
    if (!hoodUi_.binOpen() && (hoodUi_.forSale(id) || hoodUi_.communityType(id) != 0)) {
        clickedLot_ = 0;
        showEmptyLotMessage(id);
        return;
    }
    const std::uint64_t now = ts2::platform::ticksNs();
    const auto& lived = hoodUi_.occupiedLots();
    if (clickedLot_ == id && now - clickedAt_ <= kDoubleClickNs &&
        (hoodUi_.enterableEmpty(id) || std::find(lived.begin(), lived.end(), id) != lived.end())) {
        clickedLot_ = 0;
        hoodUi_.hideCard();
        enterLot(id);
        return;
    }
    clickedLot_ = id;
    clickedAt_ = now;
}

// The message a lot for sale or a community lot shows when clicked with no bin open. A community lot
// of type 1 has its own text and picture. Other community lots show the lot for sale's.
void Game::showEmptyLotMessage(std::uint32_t lot) {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001;  // a string id, leakcheck: ok
    // "To play this lot, select a family and move them in..." (Neighborhood text 0x82, string 0x0E).
    constexpr std::uint32_t kForSaleText = 0x0082000E;  // a string id, leakcheck: ok
    // "This is a Community Lot. To build on this lot, click the Lots & Houses button..." (string 0x0F).
    constexpr std::uint32_t kCommunityText = 0x0082000F;  // a string id, leakcheck: ok
    constexpr std::uint32_t kForSaleIcon = 0xA9601494, kCommunityIcon = 0xA9601493, kOkButton = 2;
    const bool community = hoodUi_.communityType(lot) == 1;
    endCameraDrag();
    const auto picture = data_.image(kImages, community ? kCommunityIcon : kForSaleIcon);
    hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, data_.text(kNeighborhoodText, community ? kCommunityText : kForSaleText),
                      {{kOkButton, data_.text(kUiText, kOkText)}}, picture ? &*picture : nullptr);
}

namespace {

// `text` with its first "%s" replaced by `value`.
std::string withValue(std::string text, const std::string& value) {
    if (const auto at = text.find("%s"); at != std::string::npos) {
        text.replace(at, 2, value);
    }
    return text;
}

// The Bulldoze tool's texts (Neighborhood text 0x83 and 0xDF, numbered from 1 as the game asks for
// them) and its picture, a bulldozer.
constexpr std::uint32_t kBulldozeAskText = 0x0083001B;    // "Are you sure you want to bulldoze the lot: %s?", leakcheck: ok
constexpr std::uint32_t kBulldozeFamilyText = 0x0083001E; // "You must first move the %s family from this lot...", leakcheck: ok
constexpr std::uint32_t kBulldozeTenantsText = 0x00DF0007; // "You must remove all tenants from this lot...", leakcheck: ok
constexpr std::uint32_t kBulldozeIcon = 0xCCC30315;
// The question's buttons, by the ids the game gives them.
constexpr std::uint32_t kYesButton = 0x5301814C, kNoButton = 0x53018149;

} // namespace

// As the game's Bulldoze tool: a lot a household lives on, or an apartment building with tenants,
// can't be bulldozed and says why. Any other lot asks first. The game also refuses a lot a household
// is visiting. That check is not ported yet.
void Game::bulldozeClicked(std::uint32_t lot) {
    const auto where = std::find_if(hood_.stats.lotFootprints.begin(), hood_.stats.lotFootprints.end(),
                                    [&](const ts2::scene::LotFootprint& f) { return f.id == lot; });
    if (lot == 0 || where == hood_.stats.lotFootprints.end()) {
        return;
    }
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
    constexpr std::uint32_t kOkButton = 2;
    endCameraDrag();
    const auto picture = data_.image(kImages, kBulldozeIcon);
    const auto* card = hoodUi_.card(lot);
    const auto& lived = hoodUi_.occupiedLots();
    if (std::find(lived.begin(), lived.end(), lot) != lived.end()) {
        hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, withValue(data_.text(kNeighborhoodText, kBulldozeFamilyText), card ? card->name : std::string{}),
                          {{kOkButton, data_.text(kUiText, kOkText)}}, picture ? &*picture : nullptr);
        return;
    }
    if (where->apartments && !where->apartments->empty()) {
        hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, data_.text(kNeighborhoodText, kBulldozeTenantsText), {{kOkButton, data_.text(kUiText, kOkText)}},
                          picture ? &*picture : nullptr);
        return;
    }
    bulldozeLot_ = lot;
    bulldozeAsk_.open(screen_, uiWidth_, uiHeight_, {}, withValue(data_.text(kNeighborhoodText, kBulldozeAskText), card ? card->address : std::string{}),
                      {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}}, picture ? &*picture : nullptr);
}

void Game::answerBulldoze(bool yes) {
    bulldozeAsk_.close(screen_);
    if (!yes) {
        bulldozeLot_ = 0;
        return;
    }
    bulldozingPopup_.open(screen_, uiWidth_, uiHeight_);
    // Answered while handling a frame's events: that frame draws the box and the next one bulldozes.
    bulldozeFrames_ = 2;
}

// As the game: a household moves into a lot only when it can pay the lot's value, the For Sale
// card's price. Moving into a lot a household lives on (merging), an apartment, a dorm or a lot of
// another kind is not ported yet, so those lots take no click.
void Game::moveInClicked(std::uint32_t lot) {
    // "Move %s family into this lot?" and "Cost to move in:" (Neighborhood text 0x82), the For Sale picture.
    constexpr std::uint32_t kMoveInAskText = 0x00820006, kMoveInCostText = 0x00820007;  // string ids, leakcheck: ok
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
    constexpr std::uint32_t kForSaleIcon = 0xA9601494;
    constexpr std::uint8_t kResidential = 0;
    const app::NeighborhoodUi::BinItem* family = hoodUi_.movingFamily();
    const auto* card = hoodUi_.card(lot);
    if (family == nullptr || card == nullptr || card->lotType != kResidential || card->family != 0 || card->apartmentLot || !card->value ||
        *card->value > family->funds) {
        return;
    }
    endCameraDrag();
    moveInLot_ = lot;
    moveIn_ = app::MoveIn{family->household, static_cast<std::int32_t>(*card->value)};
    const std::string text = withValue(data_.text(kNeighborhoodText, kMoveInAskText), family->familyName) + "\n" +
                             data_.text(kNeighborhoodText, kMoveInCostText) + ts2::content::moneyText(*card->value);
    const auto picture = data_.image(kImages, kForSaleIcon);
    moveInAsk_.open(screen_, uiWidth_, uiHeight_, {}, text, {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}},
                    picture ? &*picture : nullptr);
}

void Game::answerMoveIn(bool yes) {
    moveInAsk_.close(screen_);
    const std::uint32_t lot = std::exchange(moveInLot_, 0);
    if (!yes || lot == 0) {
        return;
    }
    hoodUi_.hideCard();
    hoodUi_.dropMovingFamily();
    enterLot(lot, moveIn_);
}

// The open neighborhood's colleges as the college chooser shows them.
std::vector<app::CollegeDialogs::College> Game::chooserColleges() {
    std::vector<app::CollegeDialogs::College> colleges;
    for (const auto& c : app::neighborhoodColleges(openFolder_)) {
        // A college's picture is beside its package, with the package's name.
        colleges.push_back({c.name, c.description, readImage(c.picture), std::filesystem::path(c.picture).replace_extension(".package")});
    }
    return colleges;
}

// The college chooser and Create a College. As in the game, Play makes the colleges one by one, each
// under the loading screen with its name, and then opens the last one made.
void Game::collegeClicked(int window) {
    collegeAnswer(colleges_.clicked(screen_, window));
}

void Game::openCollegeChooser() {
    if (inLot_) {
        endCameraDrag();
        lotUi_.hideForFreeCamera(true);
        orbit_.keysOn = false;
        cursors_.show(app::Cursors::kArrow);
    } else {
        hoodUi_.hideCard();
        hoodUi_.showBin(app::NeighborhoodUi::Bin::None);
        hoodUi_.showOptions(false);
    }
    // The title names the main neighborhood, also in a college. Quit is off on a lot.
    const std::string& name = openHood_ < hoods_.size() ? hoods_[openHood_].name : openName_;
    if (!colleges_.openChooser(screen_, data_, uiWidth_, uiHeight_, name, chooserColleges(), !inLot_)) {
        closeCollegeChooser();
    }
}

void Game::closeCollegeChooser() {
    colleges_.close(screen_);
    if (inLot_) {
        lotUi_.hideForFreeCamera(false);
        orbit_.keysOn = true;
    }
}

void Game::collegeAnswer(const app::CollegeDialogs::Answer& answer) {
    using Kind = app::CollegeDialogs::Answer::Kind;
    if (answer.kind == Kind::Closed) {
        closeCollegeChooser();
    } else if (answer.kind == Kind::Quit) {
        colleges_.close(screen_);
        openQuitBox();
    } else if (answer.kind == Kind::Create) {
        std::vector<app::CollegeDialogs::Template> templates;
        for (const auto& t : app::collegeTemplates(install_, openFolder_)) {
            templates.push_back({t.id, t.name, t.description, readImage(t.picture)});
        }
        // The game adds the row that makes every template only when Bon Voyage is installed.
        constexpr std::uint32_t kBonVoyage = 0x400;
        const bool addAll = (ts2::content::installedPacksMask(ts2::content::inGameOrder(ts2::content::findProducts(install_))) & kBonVoyage) != 0;
        colleges_.openCreate(screen_, data_, uiWidth_, uiHeight_, std::move(templates), addAll);
    } else if (answer.kind == Kind::Play && !answer.college.empty() && !collegeMaking_.valid()) {
        if (!inLot_) {
            openCollege(answer.college, answer.collegeName);
            return;
        }
        closeCollegeChooser();
        if (answer.college == openPackage_) {
            askToLeave(std::nullopt);
        } else {
            leaveToCollege_ = CollegePick{answer.college, answer.collegeName};
            askToLeave(openHood_);
        }
    } else if (answer.kind == Kind::Make && !answer.templates.empty() && !collegeMaking_.valid()) {
        closeCollegeChooser();
        if (!inLot_) {
            makeColleges(answer.templates);
            return;
        }
        collegesAfterLot_ = answer.templates;
        askToLeave(std::nullopt, true);
    }
}

void Game::makeColleges(const std::vector<std::string>& ids) {
    collegeFolder_ = openFolder_;
    collegesToMake_.clear();
    const auto templates = app::collegeTemplates(install_, openFolder_);
    for (const auto& id : ids) {
        const auto t = std::find_if(templates.begin(), templates.end(), [&](const auto& t) { return t.id == id; });
        collegesToMake_.push_back({id, t != templates.end() ? t->name : std::string{}});
    }
    madeCollege_.reset();
    makeNextCollege();
}

void Game::showCollegeLoading(const std::string& name) {
    loadingScreen_.open(screen_, uiWidth_, uiHeight_, {kHoodVideo, kHoodIcon, data_.text(kNeighborhoodText, kLoadingText), name, kHoodVideoSweep},
                        ts2::platform::ticksNs());
}

// Makes the next college Play asked for in the background, under the loading screen with its name.
void Game::makeNextCollege() {
    const auto [id, name] = collegesToMake_.front();
    collegesToMake_.erase(collegesToMake_.begin());
    collegesBefore_.clear();
    for (const auto& c : app::neighborhoodColleges(openFolder_)) {
        collegesBefore_.push_back(c.picture);
    }
    showCollegeLoading(name);
    collegeMaking_ = std::async(std::launch::async, [assets = assets_, install = install_, user = options_.user, folder = openFolder_, lock = options_.lock,
                                                     texts = firstLoadTexts(), seed = options_.seed, ids = std::vector<std::string>{id}] {
        return app::addColleges(install, user, folder, lock, *assets.get(), texts, seed.value_or(0), ids);
    });
}

void Game::finishCollege() {
    if (!collegesAfterLot_.empty() && !inLot_ && !collegeMaking_.valid()) {
        if (inNeighborhood_ && !hoodSavedInLot_ && !householdsReading_.valid() && !hoodRefreshing_.valid()) {
            makeColleges(std::exchange(collegesAfterLot_, {}));
        } else {
            loadingScreen_.tick(screen_, ts2::platform::ticksNs());
        }
        return;
    }
    if (!collegeMaking_.valid()) {
        return;
    }
    if (collegeMaking_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        loadingScreen_.tick(screen_, ts2::platform::ticksNs());
        return;
    }
    const std::string problem = collegeMaking_.get();
    // A college made leaves University's Welcome dialog for when a college is next open.
    constexpr std::uint32_t kUniversityPack = 1;
    if (problem.empty()) {
        packJustInstalled_ = kUniversityPack;
    }
    const bool here = inNeighborhood_ && collegeFolder_ == openFolder_;
    if (!problem.empty() || !here) {
        if (!problem.empty()) {
            ts2::diag::error("the college could not be made: " + problem);
        }
        collegesToMake_.clear();
        loadingScreen_.close(screen_);
        madeCollege_.reset();
        lotAfterColleges_.reset();
        if (here) {
            hoodUi_.showSubNeighborhoodChoosers(openFolder_);
        }
        return;
    }
    for (const auto& c : app::neighborhoodColleges(openFolder_)) {
        if (std::find(collegesBefore_.begin(), collegesBefore_.end(), c.picture) == collegesBefore_.end()) {
            madeCollege_ = {std::filesystem::path(c.picture).replace_extension(".package"), c.name};
        }
    }
    if (!collegesToMake_.empty()) {
        makeNextCollege();
        return;
    }
    hoodUi_.showSubNeighborhoodChoosers(openFolder_);
    loadingScreen_.close(screen_);
    // Colleges made from a lot aren't entered. The player goes back to the lot.
    if (lotAfterColleges_) {
        madeCollege_.reset();
        travelTo_ = lotAfterColleges_;
        return;
    }
    if (madeCollege_) {
        const auto [package, name] = *std::exchange(madeCollege_, std::nullopt);
        openCollege(package, name);
    }
}

void Game::runShownBulldoze() {
    if (bulldozeFrames_ == 0 || --bulldozeFrames_ > 0) {
        return;
    }
    const std::uint32_t lot = bulldozeLot_;
    bulldozeLot_ = 0;
    std::string problem;
    try {
        if (options_.lock == nullptr) {
            throw std::runtime_error("the save folder is not held by this game");
        }
        const auto readFile = [](const std::filesystem::path& path) {
            std::ifstream in(path, std::ios::binary);
            return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        };
        // The open neighborhood's own package holds its lots' descriptions, a college's too. Its
        // decoration changes are written first, so that the neighborhood read again keeps them.
        saveDecorations();
        const auto hoodFile = openPackage_;
        const std::vector<std::uint8_t> hoodBytes = readFile(hoodFile);
        if (hoodBytes.empty()) {
            throw std::runtime_error("the neighborhood's package could not be read");
        }
        ts2::dbpf::PackageImage hood = ts2::dbpf::readImage(hoodBytes);
        if (const std::string why = ts2::sim::removePlacedLot(hood, static_cast<std::int16_t>(lot)); !why.empty()) {
            throw std::runtime_error(why);
        }
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(hoodFile, ts2::dbpf::writeImage(hood), ts2::content::SaveTarget::Replace);
        const auto lotFile = openFolder_ / "Lots" /
                             (openFolder_.filename().u8string() + u8"_Lot" + std::u8string(reinterpret_cast<const char8_t*>(std::to_string(lot).c_str())) + u8".package");
        if (std::filesystem::exists(lotFile)) {
            writer.remove(lotFile);
        }
        writer.commit();
        ts2::diag::info(std::format("bulldozed lot {}", lot));
    } catch (const std::exception& ex) {
        problem = ex.what();
    }
    if (!problem.empty()) {
        bulldozingPopup_.close(screen_);
        ts2::diag::error("the lot could not be bulldozed: " + problem);
        return;
    }
    hoodUi_.hideCard();
    // As in the game, the lot is gone while the box still shows, its highlight left on the ground.
    // The box goes once the neighborhood is read again without it (its scene, bins and cards).
    bulldozedLot_ = lot;
    renderer_.setImpostersLeftOut({lot});
    showHoodInstances();
    refreshNeighborhood();
    if (!hoodRefreshing_.valid()) {
        bulldozingPopup_.close(screen_);
    }
}

// The tag of the lot under the mouse (not under the panels), placed by where the camera shows the
// lot's centre, 2 below its ground.
// The neighborhood's plumbobs as they are now, their sprites facing the camera.
void Game::placePlumbobs(std::uint64_t now) {
    if (hood_.plumbobs.empty()) {
        return;
    }
    const auto camera = orbit_.camera();
    const auto forward = ts2::render::normalize(ts2::render::sub(camera.target, camera.eye));
    // Looking straight down, the world's y stands in for up so right stays defined (as the renderer does).
    const auto side = ts2::render::cross(forward, {0, 0, 1});
    const auto right = ts2::render::normalize(ts2::render::dot(side, side) > 1e-8f ? side : ts2::render::cross(forward, {0, 1, 0}));
    const auto up = ts2::render::cross(right, forward);
    plumbobPlaces_.clear();
    hood_.plumbobs.place(static_cast<double>(now - hoodShownAt_) / 1e9, right, up, plumbobPlaces_);
    for (const auto& [instance, place] : plumbobPlaces_) {
        renderer_.setPlace(instance, place);
    }
}

namespace {

// A key's Windows virtual-key code, which the game's key tables bind. Where the system gives none,
// it is taken from the key itself.
std::uint16_t virtualKey(const pf::Event& e) {
    if (e.systemKey != 0) {
        return e.systemKey;
    }
    using K = pf::Key;
    switch (e.key) {
    case K::A: return 'A';
    case K::C: return 'C';
    case K::D: return 'D';
    case K::E: return 'E';
    case K::F: return 'F';
    case K::G: return 'G';
    case K::H: return 'H';
    case K::I: return 'I';
    case K::J: return 'J';
    case K::L: return 'L';
    case K::P: return 'P';
    case K::Q: return 'Q';
    case K::R: return 'R';
    case K::S: return 'S';
    case K::T: return 'T';
    case K::W: return 'W';
    case K::X: return 'X';
    case K::Y: return 'Y';
    case K::Z: return 'Z';
    case K::Num1: return '1';
    case K::Num2: return '2';
    case K::Num3: return '3';
    case K::Pad0: return 0x60;
    case K::Pad1: return 0x61;
    case K::Pad2: return 0x62;
    case K::Pad3: return 0x63;
    case K::PadPlus: return 0x6B;
    case K::PadMinus: return 0x6D;
    case K::Comma: return 0xBC;
    case K::Period: return 0xBE;
    case K::Minus: return 0xBD;
    case K::Equals: return 0xBB;
    case K::Grave: return 0xC0;
    case K::Tab: return 0x09;
    case K::Escape: return 0x1B;
    case K::Pause: return 0x13;
    case K::Backspace: return 0x08;
    case K::Delete: return 0x2E;
    case K::Return: return 0x0D;
    case K::PageUp: return 0x21;
    case K::PageDown: return 0x22;
    case K::Home: return 0x24;
    case K::End: return 0x23;
    case K::F1: return 0x70;
    case K::F2: return 0x71;
    case K::F3: return 0x72;
    case K::F5: return 0x74;
    case K::Up: return 0x26;
    case K::Down: return 0x28;
    case K::Left: return 0x25;
    case K::Right: return 0x27;
    case K::Shift: return 0x10;
    case K::Unknown: return 0;
    }
    return 0;
}

}  // namespace

std::optional<ts2::ui::Accelerators::Binding> Game::keyBinding(const pf::Event& e) const {
    const std::uint16_t key = virtualKey(e);
    const bool released = e.type == pf::Event::Type::KeyUp;
    // A mode's own tables are asked before the shared one. Which the game asks first is not known
    // yet. It matters for C and V, which the neighborhood's table and the shared one bind differently.
    std::array<const ts2::ui::Accelerators*, 3> tables{};
    if (inLot_) {
        const bool holding = lotLife_ && buyHand_.carrying() && lotUi_.handMode();
        tables = {holding ? &objectKeys_ : nullptr, &lotKeys_, &mostModesKeys_};
    } else if (inNeighborhood_) {
        // The lot tools take the object tools' table's Rotate command while they carry a lot.
        const bool carrying = moveLot_.lot != 0 || placeLot_.carrying();
        tables = {carrying ? &objectKeys_ : nullptr, &hoodKeys_, &mostModesKeys_};
    }
    for (const ts2::ui::Accelerators* table : tables) {
        if (table == nullptr) {
            continue;
        }
        if (const auto binding = table->find(key, e.shift, e.ctrl, e.alt, released)) {
            return binding;
        }
    }
    return std::nullopt;
}

void Game::showLotTag() {
    if (neighborhoodCovered()) {
        return;
    }
    float x = 0, y = 0;
    pf::mousePosition(x, y);
    if (options_.hoverX >= 0) {
        x = static_cast<float>(options_.hoverX);
        y = static_cast<float>(options_.hoverY);
    }
    std::uint32_t lot = 0;
    const auto [ux, uy] = toUi(x, y);
    const bool overPanels = screen_.over(ux, uy);
    // The lot under the mouse keeps its highlight while the left button is held.
    const std::uint32_t under = overPanels ? 0 : lotAt(orbit_.camera(), width_, height_, x, y, hood_.stats.lotFootprints);
    if (!down_) {
        lot = under;
    }
    // The household chosen in the family bin follows the mouse over the neighborhood, not over panels.
    hoodUi_.showMovingFamily(!overPanels, ux, uy);
    // Choosing another tool lets go of what the last one carried: the Move or Rotate Lot tool puts its
    // lot back, the decorations bin's tool and Place Lot drop what they hold.
    finishLotPlacing();
    if (hoodUi_.tool() != app::NeighborhoodUi::Tool::MoveLot) {
        putLotBack();
    }
    if (hoodUi_.tool() != app::NeighborhoodUi::Tool::Decorate) {
        stopDecorating();
    }
    if (hoodUi_.tool() != app::NeighborhoodUi::Tool::PlaceLot) {
        stopPlacingLot();
    }
    // The Move or Rotate Lot tool shows its own cursors and no tags.
    if (hoodUi_.tool() == app::NeighborhoodUi::Tool::MoveLot) {
        highlightLot(0);
        showMoveLot(overPanels, under);
        hoodUi_.showTag(0, 0, 0);
        return;
    }
    // The decorations bin's tool and placing a new lot show their own cursors and no tags.
    if (hoodUi_.tool() == app::NeighborhoodUi::Tool::Decorate) {
        highlightLot(0);
        hoodCursor_ = !overPanels && decorating_.cursor != 0 ? decorating_.cursor : app::Cursors::kArrow;
        if (!dragFrom_ && !turnFrom_) {
            cursors_.show(hoodCursor_);
        }
        hoodUi_.showTag(0, 0, 0);
        return;
    }
    if (hoodUi_.tool() == app::NeighborhoodUi::Tool::PlaceLot) {
        highlightLot(0);
        hoodCursor_ = overPanels ? app::Cursors::kArrow : (placeLot_.cursor != 0 ? placeLot_.cursor : app::Cursors::kArrow);
        if (!dragFrom_ && !turnFrom_) {
            cursors_.show(hoodCursor_);
        }
        hoodUi_.showTag(0, 0, 0);
        return;
    }
    // The Bulldoze tool shows its cursor over the whole neighborhood and its highlight over the lot
    // under the mouse, and no tags.
    if (hoodUi_.tool() == app::NeighborhoodUi::Tool::Bulldoze) {
        hoodCursor_ = overPanels ? app::Cursors::kArrow : app::Cursors::kBulldoze;
        if (!dragFrom_ && !turnFrom_) {
            cursors_.show(hoodCursor_);
        }
        highlightLot(lot);
        hoodUi_.showTag(0, 0, 0);
        return;
    }
    // The lot under the mouse shows its highlight, by its lot type. Every lot can be picked here, as
    // no family is being moved in. Opening its card takes the highlight away.
    highlightLot(under != hoodUi_.cardLot() ? under : 0);
    const auto where = std::find_if(hood_.stats.lotFootprints.begin(), hood_.stats.lotFootprints.end(),
                                    [&](const ts2::scene::LotFootprint& f) { return f.id == lot; });
    // A lot under the mouse shows the cursor of something that can be used. A camera drag or turn
    // keeps its own cursor.
    hoodCursor_ = where == hood_.stats.lotFootprints.end() ? app::Cursors::kArrow : app::Cursors::kLiveObjectAvailable;
    if (!dragFrom_ && !turnFrom_) {
        cursors_.show(hoodCursor_);
    }
    if (where == hood_.stats.lotFootprints.end()) {
        hoodUi_.showTag(0, 0, 0);
        return;
    }
    const auto at = app::screenPoint(orbit_.camera(), width_, height_, {(where->x0 + where->x1) / 2, (where->y0 + where->y1) / 2, where->z - 2});
    const auto [tagX, tagY] = toUi(at[0], at[1]);
    hoodUi_.showTag(lot, tagX, tagY);
}

// The card opens beside the lot's centre as the camera shows it.
void Game::showLotCard(std::uint32_t lot) {
    if (neighborhoodCovered()) {
        return;
    }
    if (const auto ui = lotCentreOnUi(lot)) {
        drawMissingFamilyPicture(lot);
        hoodUi_.showCard(lot, (*ui)[0], (*ui)[1]);
    }
}

std::optional<std::array<int, 2>> Game::lotCentreOnUi(std::uint32_t lot) const {
    const auto where = std::find_if(hood_.stats.lotFootprints.begin(), hood_.stats.lotFootprints.end(),
                                    [&](const ts2::scene::LotFootprint& f) { return f.id == lot; });
    if (where == hood_.stats.lotFootprints.end()) {
        return std::nullopt;
    }
    const auto at = app::screenPoint(orbit_.camera(), width_, height_, {(where->x0 + where->x1) / 2, (where->y0 + where->y1) / 2, where->z - 2});
    return toUi(at[0], at[1]);
}

namespace {

// Each named joint of `rig` with its place relative to its parent, from `nodes`, the rig's nodes
// posed in the model's space. Nullopt when they don't fit the rig.
std::optional<std::vector<ts2::cobject::PosedJoint>> localJoints(const ts2::scene::Rig& rig, const std::vector<ts2::scene::Transform>& nodes) {
    if (nodes.size() != rig.nodes.size()) {
        return std::nullopt;
    }
    const auto word = [](float v) { return std::bit_cast<ts2::cobject::Word>(v); };
    std::vector<ts2::cobject::PosedJoint> joints;
    for (std::size_t node = 0; node < rig.nodes.size(); ++node) {
        if (rig.nodes[node].name.empty()) {
            continue;
        }
        // The rig's nodes are posed in the model's space, so a joint's own place is its parent's undone.
        const int parent = rig.nodes[node].parent;
        const ts2::scene::Transform local = parent >= 0 ? nodes[static_cast<std::size_t>(parent)].rigidInverse() * nodes[node] : nodes[node];
        const auto& m = local.m;
        const std::array<float, 4> q = local.rotation();
        joints.push_back({rig.nodes[node].name, {word(m[3]), word(m[7]), word(m[11]), word(q[0]), word(q[1]), word(q[2]), word(q[3])}});
    }
    return joints;
}

// Each named joint of `rig` at rest, with its place relative to its parent.
std::vector<ts2::cobject::PosedJoint> restJoints(const ts2::scene::Rig& rig) {
    const auto word = [](float v) { return std::bit_cast<ts2::cobject::Word>(v); };
    std::vector<ts2::cobject::PosedJoint> joints;
    for (const auto& node : rig.nodes) {
        if (!node.name.empty()) {
            const auto& t = node.translation;
            const auto& q = node.rotation;
            joints.push_back({node.name, {word(t[0]), word(t[1]), word(t[2]), word(q[0]), word(q[1]), word(q[2]), word(q[3])}});
        }
    }
    return joints;
}

} // namespace

// Where a Sim or an object is drawn on the lot, as its scene record saves it: the position, then the
// rotation as a quaternion, in the lot's own frame. A Sim in a slot is where the slot's bone holds it.
std::optional<ts2::cobject::Place> Game::drawnSimPlace(std::int16_t sim) const {
    const auto actor = std::find_if(lot_.actors.begin(), lot_.actors.end(),
                                    [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(sim); });
    std::optional<ts2::scene::Transform> drawn;
    if (actor != lot_.actors.end()) {
        drawn = actor->lotFrame.rigidInverse() * actor->place;
    } else if (const auto placed = std::find_if(lot_.placedObjects.begin(), lot_.placedObjects.end(),
                                                [&](const ts2::scene::PlacedObject& p) { return p.object == static_cast<std::uint32_t>(sim); });
               placed != lot_.placedObjects.end() && placed->instance < lot_.instances.size()) {
        // An object a Sim holds hangs where its hand put it as last posed. Any other is drawn where its
        // instance is.
        const auto hung = lotPose_.drawnAt.find(placed->object);
        drawn = placed->lotFrame.rigidInverse() * (hung != lotPose_.drawnAt.end() ? hung->second : lot_.instances[placed->instance].transform);
    }
    if (!drawn) {
        return std::nullopt;
    }
    const auto& m = drawn->m;
    const std::array<float, 4> q = drawn->rotation();
    const auto word = [](float v) { return std::bit_cast<ts2::cobject::Word>(v); };
    return ts2::cobject::Place{word(m[3]), word(m[7]), word(m[11]), word(q[0]), word(q[1]), word(q[2]), word(q[3])};
}

std::optional<std::vector<ts2::cobject::PosedJoint>> Game::drawnSimJoints(std::int16_t sim) const {
    for (const auto& [index, nodes] : lotPose_.nodes) {
        if (index >= lot_.actors.size() || lot_.actors[index].object != static_cast<std::uint32_t>(sim) || !lot_.actors[index].rig) {
            continue;
        }
        return localJoints(*lot_.actors[index].rig, nodes);
    }
    // An object its clips move is posed on its model's joints, as a book held open is.
    const auto actor = std::find_if(lot_.objectActors.begin(), lot_.objectActors.end(),
                                    [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(sim); });
    const auto nodes = lotPose_.objectNodes.find(static_cast<std::uint32_t>(sim));
    if (actor != lot_.objectActors.end() && actor->rig && nodes != lotPose_.objectNodes.end()) {
        return localJoints(*actor->rig, nodes->second);
    }
    return std::nullopt;
}

// Delete in the inventory and rewards panel's hand. In the reward tabs it drops a reward not put
// down yet and refuses a lifted object (placement error 0x93). The inventory tab sells what the hand
// holds as Buy mode does, an inventory item not put down yet too.
void Game::deleteInInventoryHand() {
    constexpr int kNoDeleteHere = 0x93;
    if (lotUi_.rewardsInventoryTab()) {
        sellHeld();
    } else if (buyHand_.takingOut()) {
        buyHand_.cancel(*lotLife_);
        cursors_.show(app::Cursors::kArrow);
    } else {
        refusedHand({app::BuyHand::Paid::What::Refused, 0, kNoDeleteHere, buyHand_.carried()});
    }
}

void Game::openLifetimeBenefits() {
    namespace lb = ts2::sim::lifetime_benefits;
    if (!lotLife_ || lotLife_->selected() == 0) {
        return;
    }
    auto& code = lotLife_->simulation().code();
    const auto tables = lb::loadTables(code);
    const auto state = lb::load(lotLife_->simulation().world(), lotLife_->selected());
    if (!tables || !state) {
        return;
    }
    // The aspiration tracks' headers: STR# 0x93 (toddlers, children, the secondary aspiration's
    // placeholder, Grow Up) or the aspiration's name in STR# 0x94.
    constexpr std::uint16_t kHeaders = 0x93, kAspirationNames = 0x94;
    constexpr std::size_t kNotToddlers = 0, kNotChildren = 1, kSecondary = 2, kPrimary = 3;
    const auto line = [&](std::uint16_t table, std::size_t index) { return code.string(lb::kControllerGroup, table, index).value_or(""); };
    const auto nameOf = [&](int aspiration) {
        const int entry = aspiration + 2;
        const int group = entry >= 0 && static_cast<std::size_t>(entry) < tables->translation.size() ? tables->translation[static_cast<std::size_t>(entry)] : 0;
        return line(kAspirationNames, static_cast<std::size_t>(group));
    };
    app::LifetimeBenefitsDialog::Texts texts;
    constexpr std::uint16_t kBenefits = 0x95;
    constexpr std::size_t kMaxBenefits = 256;  // far more than the game's 44, against a broken table
    for (std::size_t i = 0; i < kMaxBenefits; ++i) {
        auto text = code.string(lb::kControllerGroup, kBenefits, i);
        if (!text) {
            break;
        }
        texts.benefits.push_back(std::move(*text));
    }
    lifetimeBenefitLines_ = texts.benefits;
    const auto name = lotLife_->simName(state->sim);
    texts.name = name.last.empty() ? name.first : name.first + " " + name.last;
    if (state->toddler || state->child) {
        texts.aspiration = texts.secondary = line(kHeaders, state->toddler ? kNotToddlers : kNotChildren);
    } else {
        texts.aspiration = state->growUp ? line(kHeaders, kPrimary) : nameOf(state->primary);
        texts.secondary = state->secondary < 0 ? line(kHeaders, kSecondary) : nameOf(state->secondary);
    }
    // A benefit's picture is image `index` of the controller's group.
    constexpr std::uint32_t kMaxPictureSide = 256;
    lifetimePictures_.clear();
    auto pictureOf = [this, &code](int index) -> const ts2::tga::Pixels* {
        auto it = lifetimePictures_.find(index);
        if (it == lifetimePictures_.end()) {
            it = lifetimePictures_.emplace(index, code.image(lb::kControllerGroup, static_cast<std::uint32_t>(index), kMaxPictureSide)).first;
        }
        return it->second ? &*it->second : nullptr;
    };
    lifetimeBenefits_.open(screen_, uiWidth_, uiHeight_, *state, *tables, texts, pictureOf);
}

void Game::answerLifetimeBenefits(bool accepted) {
    namespace lb = ts2::sim::lifetime_benefits;
    if (lotLife_) {
        auto& simulation = lotLife_->simulation();
        auto state = lifetimeBenefits_.state();
        if (accepted) {
            lb::accept(simulation.world(), simulation.vm(), simulation.code(), lifetimeBenefits_.tables(), state);
        } else if (state.saved[4] == 0 && state.pending[4] > 0) {
            // Cancel takes back a secondary aspiration chosen while the dialog was open.
            lb::dropSecondary(simulation.world(), state);
        }
    }
    secondaryAspiration_.close(screen_);
    lifetimeBenefits_.close(screen_);
    lifetimePictures_.clear();
}

void Game::lifetimeBenefitsClicked(int window) {
    namespace lb = ts2::sim::lifetime_benefits;
    bool accepted = false;
    if (secondaryAspiration_.isOpen()) {
        if (secondaryAspiration_.clicked(screen_, window, accepted)) {
            answerSecondaryAspiration(accepted);
        }
        return;
    }
    if (lifetimeBenefits_.clicked(screen_, window, accepted)) {
        answerLifetimeBenefits(accepted);
        return;
    }
    if (lifetimeBenefits_.takeSecondaryAsked()) {
        openSecondaryAspiration();
    }
    if (lotLife_) {
        auto& code = lotLife_->simulation().code();
        constexpr std::uint16_t kHeaders = 0x93;
        constexpr std::size_t kSecondaryHeader = 2;
        if (lifetimeBenefits_.takeSecondaryDropped(screen_, code.string(lb::kControllerGroup, kHeaders, kSecondaryHeader).value_or(""))) {
            auto state = lifetimeBenefits_.state();
            lb::dropSecondary(lotLife_->simulation().world(), state);
        }
    }
}

void Game::openSecondaryAspiration() {
    namespace lb = ts2::sim::lifetime_benefits;
    if (!lotLife_) {
        return;
    }
    const auto& state = lifetimeBenefits_.state();
    const auto data = lotLife_->personData(state.sim);
    const auto personValue = [&](std::size_t index) { return index < data.size() ? static_cast<int>(data[index]) : 0; };
    constexpr std::size_t kAspiration = 0x2E, kGender = 0x41, kFlags = 0x54;
    constexpr int kRomanceFamilyBlocked = 0x200;
    constexpr std::uint32_t kNightlife = 1u << 2;
    app::SecondaryAspirationDialog::Inputs in;
    const int secondary = state.secondary >= 0 ? 1 << state.secondary : -1;
    in.secondary = secondary;
    in.primary = personValue(kAspiration) ^ (secondary > 0 ? secondary : 0);
    in.romanceFamilyBlocked = (personValue(kFlags) & kRomanceFamilyBlocked) != 0;
    in.pleasureAvailable = (lotLife_->simulation().installedPacks() & kNightlife) != 0;
    // The question (STR# 0xC9 of the Live texts, line 10 for a Sim whose person data 0x41 is 1,
    // else 9) names the Sim.
    constexpr std::uint32_t kQuestions = 0xC9;
    const auto name = lotLife_->simName(state.sim);
    const std::string full = name.last.empty() ? name.first : name.first + " " + name.last;
    const std::uint32_t questionLine = personValue(kGender) == 1 ? 10 : 9;
    in.question = ts2::content::formatted(screen_.data().text(kLiveText, kQuestions << 16 | questionLine), {full});
    const auto* wants = lotLife_->simulation().world().wantDefinitions();
    for (const int flag : {1, 2, 4, 0x10, 0x20, 0x40, 0x80, 0x100}) {
        auto text = app::aspirationText(screen_.data(), flag);
        in.descriptions[flag] = {std::move(text.title), std::move(text.description)};
        if (wants != nullptr) {
            in.wants[flag] = app::lifetimeWants(*wants, flag);
        }
    }
    if (const auto* portrait = lotUi_.portrait(state.sim)) {
        in.portrait = *portrait;
    }
    in.translation = lifetimeBenefits_.tables().translation;
    in.benefits = lifetimeBenefitLines_;
    auto& code = lotLife_->simulation().code();
    constexpr std::uint32_t kMaxPictureSide = 256;
    auto pictureOf = [this, &code](int index) -> const ts2::tga::Pixels* {
        auto it = lifetimePictures_.find(index);
        if (it == lifetimePictures_.end()) {
            it = lifetimePictures_.emplace(index, code.image(lb::kControllerGroup, static_cast<std::uint32_t>(index), kMaxPictureSide)).first;
        }
        return it->second ? &*it->second : nullptr;
    };
    secondaryAspiration_.open(screen_, uiWidth_, uiHeight_, std::move(in), pictureOf);
}

void Game::answerSecondaryAspiration(bool accepted) {
    namespace lb = ts2::sim::lifetime_benefits;
    const int flag = secondaryAspiration_.secondary();
    secondaryAspiration_.close(screen_);
    if (!accepted || flag <= 0 || !lotLife_) {
        lifetimeBenefits_.secondaryChosen(screen_, -1, "");
        return;
    }
    // The chooser gives the Sim its secondary aspiration at once, and the benefits dialog chooses
    // the track's first level with it. The header is the aspiration's name in STR# 0x94.
    auto state = lifetimeBenefits_.state();
    lb::setSecondary(lotLife_->simulation().world(), state, flag);
    auto& code = lotLife_->simulation().code();
    const auto& translation = lifetimeBenefits_.tables().translation;
    const int entry = state.secondary + 2;
    const int group = entry >= 0 && static_cast<std::size_t>(entry) < translation.size() ? translation[static_cast<std::size_t>(entry)] : 0;
    constexpr std::uint16_t kAspirationNames = 0x94;
    lifetimeBenefits_.secondaryChosen(screen_, state.secondary, code.string(lb::kControllerGroup, kAspirationNames, static_cast<std::size_t>(group)).value_or(""));
}

// The Family Tree of the selected Sim, from the neighborhood's family ties. The game pauses while
// it is open, and closing it puts the pause back as it was.
void Game::openFamilyTree() {
    if (!lotLife_ || lotLife_->selected() == 0 || familyTree_.isOpen()) {
        return;
    }
    auto& world = lotLife_->simulation().world();
    app::FamilyTreeDialog::Family family;
    family.ties = [&world](std::int16_t id, ts2::famt::TieType type) { return world.familyTies(id, type); };
    family.hasTies = [&world](std::int16_t id) { return world.hasFamilyTies(id); };
    family.exists = [&world](std::int16_t id) { return world.neighbor(id) != nullptr; };
    family.name = [this](std::int16_t id) {
        const auto name = lotLife_->neighborName(id);
        return name ? app::fullName(name->first, name->last) : std::string{};
    };
    family.grey = [&world](std::int16_t id) {
        // Person data 0x44 bit 0: the Sim has died.
        constexpr std::size_t kGreyPersonData = 0x44;
        const auto* n = world.neighbor(id);
        return n != nullptr && n->personData.size() > kGreyPersonData && (n->personData[kGreyPersonData] & 1) != 0;
    };
    family.picture = [this](std::int16_t id) { return lotUi_.familyTreePicture(*lotLife_, id); };
    lotUi_.clearFamilyTreePictures();
    if (familyTree_.open(screen_, uiWidth_, uiHeight_, lotLife_->neighborId(lotLife_->selected()), std::move(family))) {
        endCameraDrag();
        pausedBeforeFamilyTree_ = lotLife_->paused();
        lotLife_->setPaused(true);
    }
}

void Game::familyTreeClicked(int window) {
    if (familyTree_.clicked(screen_, window)) {
        closeFamilyTree();
    }
}

void Game::closeFamilyTree() {
    if (lotLife_ && pausedBeforeFamilyTree_) {
        lotLife_->setPaused(*pausedBeforeFamilyTree_);
    }
    pausedBeforeFamilyTree_.reset();
    familyTree_.close(screen_);
}

// Writes the lot being played back to its package, as the game's save does, into the neighborhood
// package the descriptions of the Sims on the lot and the lot's own, and a character file for each
// Sim born this run. All go as one save. An existing character file changes only when its Sim's
// look changed at a mirror, and then only in its age data.
std::string Game::saveLot(bool writeLot) {
    if (!inLot_ || !lotLife_ || lotFile_.empty()) {
        return "no lot is being played";
    }
    if (options_.lock == nullptr) {
        return "the save folder is not held by this game";
    }
    // Nothing the hand holds or has only put aside may go into the save.
    settleHand();
    // The game saves from Options, where Live mode's tool is off.
    lotLife_->simulation().setLiveTool(false);
    try {
        // Each file is closed again before the save, which moves it aside.
        const auto readFile = [](const std::filesystem::path& path) {
            std::ifstream in(path, std::ios::binary);
            return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        };
        const std::vector<std::uint8_t> file = readFile(lotFile_);
        if (file.empty()) {
            return "the lot's package could not be read";
        }
        const auto hoodFile = openFolder_ / (openFolder_.filename().u8string() + u8"_Neighborhood.package");
        const std::vector<std::uint8_t> hoodBytes = readFile(hoodFile);
        if (hoodBytes.empty()) {
            return "the neighborhood's package could not be read";
        }
        // A college's or other sub-neighborhood's lot keeps its own records in that neighborhood's package.
        const bool subHood = openPackage_ != ts2::content::neighborhoodPackage(openFolder_);
        const std::vector<std::uint8_t> subHoodBytes = subHood ? readFile(openPackage_) : std::vector<std::uint8_t>{};
        if (subHood && subHoodBytes.empty()) {
            return "the neighborhood's package could not be read";
        }
        ts2::dbpf::PackageImage package = ts2::dbpf::readImage(file);
        if (!ts2::sim::canSaveLot(package)) {
            return "the lot was last saved by an older version of the game, which NeoTS2 cannot write yet";
        }
        std::optional<ts2::sim::LotCameraView> view;
        if (orbit_.rig) {
            // The game saves the view in the lot's own coordinates, so the lot's place in its
            // neighborhood is taken back out.
            float at[3] = {orbit_.target[0], orbit_.target[1], orbit_.target[2]};
            lotPlace_.rigidInverse().apply(at, true);
            ts2::savedcamera::ViewState state;
            state.target = {at[0], at[1], at[2]};
            state.distance = orbit_.distance;
            state.zoomingTo = orbit_.distanceGoal;
            state.yaw = orbit_.yaw - std::atan2(lotPlace_.m[4], lotPlace_.m[0]);
            state.pitchBlend = orbit_.pitchBlend;
            state.storey = lotView_.view.level - lotView_.ground;
            state.wallMode = lotView_.wallMode();
            view.emplace();
            view->rig = *orbit_.rig;
            view->state = ts2::savedcamera::swappedAxes(state);
            if (loadedView_ && orbit_.target == loadedView_->target) {
                view->state.target = loadedView_->saved.target;
            }
            if (loadedView_ && orbit_.yaw == loadedView_->yaw) {
                view->state.yaw = loadedView_->saved.yaw;
            }
        }
        // Sims born this run are saved with their character files, or not at all.
        ts2::sim::NewCharacterFiles made = lotLife_->newCharacterFiles(openFolder_);
        if (!made.problem.empty()) {
            ts2::diag::warning("save: the Sims made this run are left out: " + made.problem);
        }
        const ts2::sim::LotSaveCounts counts =
            ts2::sim::fillLotPackage(
                package, lotLife_->simulation(), view ? &*view : nullptr, made.neighbors, [this](std::int16_t sim) { return drawnSimPlace(sim); },
                [this](std::int16_t sim) { return drawnSimJoints(sim); }, runningEffectsOf(),
                [this](std::int16_t object) { return lotLife_->drawnMorphs(lot_, lotPose_, object); },
                [this](const std::string& model) -> std::optional<std::vector<ts2::cobject::PosedJoint>> {
                    const auto rig = lotLife_->objectMaterials().objectRig(model, {});
                    return rig && !rig->nodes.empty() ? std::optional(restJoints(*rig)) : std::nullopt;
                });
        // Walls, floors and coverings built and painted in Build mode. A lot nothing was built on keeps
        // its build data byte for byte as loaded.
        const bool built = !wallsBuilt_.empty() || !floorsLaid_.empty() || !paintsDone_.empty() || !platformsSmashed_.empty() || !levelled_.empty() || stairsLevelled_;
        const int buildRecords = built && lotContent_ ? ts2::content::putBuildRecords(package, *lotContent_) : 0;
        if (installedPacksRecord_.empty()) {
            installedPacksRecord_ = app::installedPacksRecordOf(install_, firstLoadTexts().packTitles);
        }
        if (!installedPacksRecord_.empty()) {
            ts2::sim::putInstalledPacks(package, installedPacksRecord_);
        }
        ts2::dbpf::PackageImage hood = ts2::dbpf::readImage(hoodBytes);
        const ts2::sim::NewNeighbors newNeighbors = made.problem.empty() ? ts2::sim::NewNeighbors::Written : ts2::sim::NewNeighbors::LeftOut;
        ts2::sim::HoodSaveCounts hoodCounts = ts2::sim::fillNeighborhoodPackage(
            hood, package, enteredLot_, lotLife_->simulation().world(), lotLife_->simulation().globals(), newNeighbors,
            subHood ? ts2::sim::HoodPart::Sims : ts2::sim::HoodPart::All);
        ts2::content::SaveWriter writer(*options_.lock);
        if (writeLot) {
            writer.add(lotFile_, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
        }
        // Objects put away in the global and lot inventories go into the neighborhood's package as
        // archives, with its archive counter, as the game writes them. In a sub-neighborhood where
        // they go is not known yet, so they keep waiting.
        std::vector<std::pair<std::uint32_t, std::int16_t>> archived;  // id and owner of each archive written
        std::vector<std::int16_t> archivesDeleted;                     // owners whose deleted archives are gone
        auto& world = lotLife_->simulation().world();
        std::vector<std::uint8_t> hoodImage = ts2::dbpf::writeImage(hood);
        if (!subHood) {
            std::vector<std::uint32_t> deleted;
            for (const auto& [id, owner] : world.deletedArchives()) {
                if (owner == 0) {
                    deleted.push_back(id);
                }
            }
            std::vector<ts2::sim::ArchiveBytes> written;
            for (const ts2::sim::WrittenArchive& a : counts.archives) {
                if (a.owner == 0) {
                    written.push_back({a.id, a.bytes});
                }
            }
            if (!deleted.empty() || !written.empty()) {
                try {
                    hoodImage = ts2::sim::withArchives(hoodImage, deleted, written, world.lastArchiveId(0));
                    for (const auto& a : written) {
                        archived.emplace_back(a.id, std::int16_t{0});
                    }
                    archivesDeleted.push_back(std::int16_t{0});
                } catch (const std::exception& ex) {
                    ts2::diag::warning("save: objects put in or taken out of the neighborhood's inventories are left out: " + std::string(ex.what()));
                }
            }
        }
        writer.add(hoodFile, std::move(hoodImage), ts2::content::SaveTarget::Replace);
        if (subHood) {
            ts2::dbpf::PackageImage own = ts2::dbpf::readImage(subHoodBytes);
            const ts2::sim::HoodSaveCounts place = ts2::sim::fillNeighborhoodPackage(
                own, package, enteredLot_, lotLife_->simulation().world(), lotLife_->simulation().globals(), newNeighbors,
                ts2::sim::HoodPart::Place);
            hoodCounts.lotDescription = place.lotDescription;
            hoodCounts.weather = place.weather;
            hoodCounts.inventories += place.inventories;
            writer.add(openPackage_, ts2::dbpf::writeImage(own), ts2::content::SaveTarget::Replace);
        }
        for (ts2::sim::NewCharacterFile& newFile : made.files) {
            writer.add(newFile.path, std::move(newFile.bytes), ts2::content::SaveTarget::Create);
        }
        // The household's family picture is drawn anew, as the game's save draws it.
        if (auto picture = familyPictureFile()) {
            writer.add(picture->first, std::move(picture->second), ts2::content::SaveTarget::Replace);
        }
        // A Sim whose look changed gets its character file's look rewritten, as the game's save does.
        const auto looks = lotLife_->changedLooks();
        // A look that can't be written yet is left out alone, the rest of the save going ahead.
        std::vector<std::filesystem::path> rewritten;
        std::map<std::filesystem::path, std::vector<std::uint8_t>> characters;  // each rewritten file's bytes
        std::vector<std::int16_t> facesSaved;
        std::optional<std::set<std::uint64_t>> takenMaterials;  // read once, when a face is saved
        auto bios = lotLife_->simulation().world().neighborBios();
        int biosSaved = 0;
        // The file with the bio written in. A bio that can't be written is left out with a warning.
        const auto withBio = [&](std::span<const std::uint8_t> file, const std::string& text) -> std::optional<std::vector<std::uint8_t>> {
            try {
                std::vector<std::uint8_t> out = ts2::sim::rewriteBio(file, text, ts2::str::textLanguage());
                ++biosSaved;
                return out;
            } catch (const std::exception& ex) {
                ts2::diag::warning("save: a Sim's bio is left out: " + std::string(ex.what()));
                return std::nullopt;
            }
        };
        for (const auto& changed : looks) {
            const std::vector<std::uint8_t> character = readFile(changed.file);
            if (character.empty()) {
                return "a character file could not be read";
            }
            std::vector<std::uint8_t> bytes;
            try {
                bytes = ts2::sim::rewriteOutfitLook(character, changed.look);
            } catch (const std::exception& ex) {
                ts2::diag::warning("save: a Sim's changed look is left out: " + std::string(ex.what()));
                continue;
            }
            // A makeup change has the game build the Sim's face anew. A face that can't be is left
            // as saved, the rest of the look still written.
            if (changed.face) {
                if (!takenMaterials) {
                    takenMaterials = ts2::sim::characterMaterials(changed.file.parent_path());
                }
                try {
                    // The face lists name the new face's parts only when the face is written too.
                    ts2::sim::OutfitLook withFace = changed.look;
                    for (const auto& [key, keys] : changed.faceLists) {
                        withFace.lists[key] = keys;
                    }
                    bytes = ts2::sim::rebuildFace(ts2::sim::rewriteOutfitLook(character, withFace), *changed.face, changed.guid, *takenMaterials);
                    facesSaved.push_back(changed.neighbor);
                } catch (const std::exception& ex) {
                    ts2::diag::warning("save: a Sim's new face is left out: " + std::string(ex.what()));
                }
            }
            if (const auto bio = bios.find(changed.neighbor); bio != bios.end()) {
                if (auto with = withBio(bytes, bio->second)) {
                    bytes = std::move(*with);
                }
                bios.erase(bio);
            }
            characters[changed.file] = std::move(bytes);
        }
        // An edited bio goes into the Sim's character file, as the game's save writes it.
        for (const auto& [neighbor, text] : bios) {
            const auto path = lotLife_->simulation().characterFile(neighbor);
            if (!path) {
                continue;
            }
            const std::vector<std::uint8_t> character = readFile(*path);
            if (character.empty()) {
                ts2::diag::warning("save: a Sim's bio is left out: its character file could not be read");
                continue;
            }
            if (auto bytes = withBio(character, text)) {
                characters[*path] = std::move(*bytes);
            }
        }
        // A surname a script changed goes into the Sim's character file the same way. A Sim made this
        // run has it in its new file already.
        for (const std::int16_t neighbor : lotLife_->simulation().world().renamedSurnames()) {
            const auto path = lotLife_->simulation().characterFile(neighbor);
            const auto surname = lotLife_->simulation().world().neighborSurname(neighbor);
            if (!path || !surname || std::ranges::any_of(made.files, [&](const auto& f) { return f.path == *path; })) {
                continue;
            }
            const auto kept = characters.find(*path);
            const std::vector<std::uint8_t> base = kept != characters.end() ? kept->second : readFile(*path);
            if (base.empty()) {
                ts2::diag::warning("save: a Sim's surname is left out: its character file could not be read");
                continue;
            }
            try {
                characters[*path] = ts2::sim::rewriteSurname(base, *surname, ts2::str::textLanguage());
            } catch (const std::exception& ex) {
                ts2::diag::warning("save: a Sim's surname is left out: " + std::string(ex.what()));
            }
        }
        // Objects put away in a Sim's inventory go into its character file as archives, with the file's
        // archive counter, and the archives of objects taken out are deleted. A Sim whose file can't take
        // them keeps them waiting for the next save.
        std::map<std::int16_t, std::pair<std::vector<std::uint32_t>, std::vector<const ts2::sim::WrittenArchive*>>> archivesByOwner;
        for (const auto& [id, owner] : world.deletedArchives()) {
            if (owner > 0) {
                archivesByOwner[owner].first.push_back(id);
            }
        }
        for (const ts2::sim::WrittenArchive& a : counts.archives) {
            if (a.owner > 0) {
                archivesByOwner[a.owner].second.push_back(&a);
            }
        }
        for (const auto& [owner, lists] : archivesByOwner) {
            const auto& [deleted, written] = lists;
            const auto path = lotLife_->simulation().characterFile(owner);
            const auto lastId = world.lastArchiveId(owner);
            if (!path || (!written.empty() && !lastId)) {
                continue;
            }
            const auto kept = characters.find(*path);
            const std::vector<std::uint8_t> base = kept != characters.end() ? kept->second : readFile(*path);
            std::vector<ts2::sim::ArchiveBytes> bytes;
            for (const auto* a : written) {
                bytes.push_back({a->id, a->bytes});
            }
            try {
                characters[*path] = ts2::sim::withArchives(base, deleted, bytes, lastId);
                for (const auto* a : written) {
                    archived.emplace_back(a->id, owner);
                }
                archivesDeleted.push_back(owner);
            } catch (const std::exception& ex) {
                ts2::diag::warning("save: objects put in or taken out of a Sim's inventory are left out: " + std::string(ex.what()));
            }
        }
        for (auto& [path, bytes] : characters) {
            writer.add(path, std::move(bytes), ts2::content::SaveTarget::Replace);
            rewritten.push_back(path);
        }
        writer.commit();
        unsavedNewLot_.reset();
        for (const std::int16_t owner : archivesDeleted) {
            world.forgetDeletedArchives(owner);
        }
        // The objects of an archive now written are deleted, the archive giving them back.
        for (const auto& [id, owner] : archived) {
            if (const auto pending = world.takePendingArchive(id, owner)) {
                for (const auto& object : pending->objects) {
                    for (const std::int16_t part : object.parts) {
                        if (auto* o = world.findIncludingRemoved(part)) {
                            world.remove(*o);
                        }
                    }
                }
            }
        }
        if (hoodCounts.savedFunds) {
            lotLife_->simulation().world().setFamilyLastSavedFunds(hoodCounts.savedFunds->first, hoodCounts.savedFunds->second);
        }
        for (const ts2::sim::NewCharacterFile& newFile : made.files) {
            lotLife_->simulation().addCharacterFile(newFile.neighbor, newFile.path);
        }
        // What has read a rewritten character file reads it again, as its places in the file moved.
        for (const auto& path : rewritten) {
            try {
                assets_.get()->refreshCharacterFile(path);
                lotLife_->simulation().refreshPackage(path);
            } catch (const std::exception& ex) {
                ts2::diag::warning("save: a rewritten character file could not be read again: " + std::string(ex.what()));
            }
        }
        for (const std::int16_t neighbor : facesSaved) {
            lotLife_->faceSaved(neighbor);
        }
        ts2::diag::info(std::format("saved the lot: {} objects, {} of them new, {} left out, {} build records, {} Sim descriptions, {} new character "
                                    "files, {} rewritten character files, {} faces, {} bios, {} inventory archives ({} left out)",
                                    counts.objects, counts.objectsAdded, counts.objectsUnnamed, buildRecords, hoodCounts.descriptions,
                                    made.files.size(), rewritten.size(), facesSaved.size(), biosSaved, archived.size(),
                                    counts.archivesLeftOut));
        // Nothing has happened since, so leaving the lot has nothing to ask about.
        lotRan_ = false;
        buyHand_.lotSaved();
        hoodSavedInLot_ = true;
        return {};
    } catch (const std::exception& ex) {
        return ex.what();
    }
}

// The effects each object plays now, as a save writes them. Nothing before the lot's effects start,
// so a save then keeps the effects the lot was loaded with.
std::function<std::vector<ts2::xobj::Effect>(std::int16_t)> Game::runningEffectsOf() {
    if (!lotEffects_) {
        return {};
    }
    return [this](std::int16_t object) {
        std::vector<ts2::xobj::Effect> out;
        for (const auto& e : lotEffects_->saved(object)) {
            out.push_back({e.name, e.bone, static_cast<std::uint32_t>(e.number), static_cast<std::uint32_t>(e.kind), e.keep});
        }
        return out;
    };
}

void Game::saveLotShown(std::function<void(const std::string& problem)> after) {
    savingPopup_.open(screen_, uiWidth_, uiHeight_);
    afterShownSave_ = std::move(after);
    // Asked while handling a frame's events: that frame draws the box and the next one saves.
    shownSaveFrames_ = 2;
}

void Game::runShownSave() {
    if (shownSaveFrames_ == 0 || --shownSaveFrames_ > 0) {
        return;
    }
    const std::string problem = inLot_ ? saveLot() : "not on a lot";
    savingPopup_.close(screen_);
    if (auto after = std::move(afterShownSave_)) {
        afterShownSave_ = nullptr;
        after(problem);
    }
}

// Builds a lot of the open neighborhood in the background. It shows once built.
void Game::enterLot(std::uint32_t id, std::optional<app::MoveIn> moveIn) {
    if (freeCam_ && hoodOrbitBefore_) {
        toggleFreeCamera();
    }
    enteredLot_ = id;
    hoodSavedInLot_ = false;
    const auto file = openFolder_ / "Lots" / (openFolder_.filename().u8string() + u8"_Lot" + std::u8string(reinterpret_cast<const char8_t*>(std::to_string(id).c_str())) + u8".package");
    lotFile_ = file;
    ts2::diag::step(std::format("entering lot {}", id));
    buildNeverEnteredLot(id, file);
    buildLot(id, file, moveIn, {});
}

void Game::buildLot(std::uint32_t id, const std::filesystem::path& file, std::optional<app::MoveIn> moveIn, const std::filesystem::path& neighborhoodPackage) {
    lotLoadStarted_ = ts2::platform::ticksNs();
    // The ground around it, as in the game's lot view.
    const auto where = std::find_if(hood_.stats.lotFootprints.begin(), hood_.stats.lotFootprints.end(),
                                    [&](const ts2::scene::LotFootprint& f) { return f.id == id; });
    std::optional<ts2::scene::LotFootprint> footprint;
    if (where != hood_.stats.lotFootprints.end()) {
        footprint = *where;
    }
    const ts2::scene::Scene* hoodScene = &hood_.scene;
    const std::string terrainType = hood_.stats.terrainType;
    lotSimBuilding_ = std::async(std::launch::async, [install = install_, file, neighborhoodPackage, last = lastHoodId_, moveIn, trip = std::exchange(travelTrip_, std::nullopt),
                                                      stations = audio_ ? audio_->customStationNames() : std::vector<std::string>{}]() mutable {
        return app::loadSimulation(install, file, std::nullopt, last, moveIn, std::move(stations), trip, neighborhoodPackage);
    });
    lotUi_.setObjectThumbnails(openFolder_.parent_path().parent_path() / "Thumbnails" / "ObjectThumbnails.package");
    const app::GameOptionsPanel::LotView lotViewOptions = lotUi_.gameOptions().lotView();
    for (HouseWorker& worker : houseWorkers_) {
        if (footprint && lotViewOptions.realHouses && !worker.assets && !worker.opening.valid()) {
            worker.opening = std::async(std::launch::async, [install = install_] {
                ts2::diag::Timer timer("house: open assets");
                return std::make_shared<ts2::scene::Assets>(install);
            });
        }
    }
    lotCasters_.reset();
    if (footprint && app::neighborhoodSun() && lotViewOptions.realHouses) {
        std::vector<app::LotCasters::Lot> lots;
        for (const ts2::scene::LotFootprint& f : hood_.stats.lotFootprints) {
            lots.push_back({f.id, openFolder_ / "Lots" / (openFolder_.filename().u8string() + u8"_Lot" + std::u8string(reinterpret_cast<const char8_t*>(std::to_string(f.id).c_str())) + u8".package"),
                            f.place, f.x0, f.y0, f.x1, f.y1});
        }
        lotCasters_ = std::make_shared<app::LotCasters>(std::move(lots));
    }
    lotBuilding_ = std::async(std::launch::async, [assets = assets_, file, install = install_, footprint, hoodScene, terrainType, &renderer = renderer_,
                                                 lotViewOptions, casters = lotCasters_, createSim = createSim_.has_value(),
                                                 poolStylePonds = realisticPonds_, poolStyleSea = realisticSea_,
                                                 smoothLotSkirts = options_.smoothLotSkirts, realisticSky = realisticSky_] {
        assets.get()->setRealisticSky(realisticSky);
        LotBuilt built;
        // The lot's ground heights, which the skirt meets at the lot's edges.
        std::shared_ptr<const ts2::scene::Heights> lotHeights;
        int groundLevel = 0;
        std::optional<ts2::content::WorldBounds> worldBounds;  // for the beach the skirt's sea covers
        ts2::scene::LotGroundLook groundLook;                  // blended onto the skirt with smooth lot skirts
        {
            ts2::scene::SceneBuilder builder(*assets.get());
            builder.setPoolStylePonds(poolStylePonds);
            builder.setSmoothLotSkirts(smoothLotSkirts);
            auto lot = ts2::content::loadLot(file);
            worldBounds = lot.worldBounds;
            if (footprint && hoodScene->terrain) {
                builder.setLotSea(ts2::scene::lotSea(*hoodScene->terrain, *footprint, worldBounds ? &*worldBounds : nullptr));
            }
            if (smoothLotSkirts) {
                groundLook = ts2::scene::lotGroundLook(lot);
            }
            if (const ts2::scene::Heights heights(lot); heights.grid() != nullptr) {
                lotHeights = std::make_shared<const ts2::scene::Heights>(std::make_shared<const ts2::array3d::Array3D>(*heights.grid()));
                groundLevel = ts2::content::groundGridLevel(lot);
            }
            // Where floors may go upstairs, for the storeys' Buy and Build grids.
            const auto support = app::floorSupport(lot, *assets.get());
            builder.setFloorAllowed([&support](int level, int x, int y) { return support.allowed(level, x, y); });
            ts2::scene::addLot(builder, lot, file);
            builder.setFloorAllowed({});
            built.lightState = createSim ? app::kCreateSimLighting : app::savedLightingState(assets.get()->lighting(), lot);
            const auto standing = footprint ? std::optional<app::LotStanding>(app::LotStanding{footprint->id, footprint->place, casters}) : std::nullopt;
            built.light = app::lightLot(*assets.get(), builder.scene(), lot, file, built.lightState, true, standing ? &*standing : nullptr);
            built.imageKeys = builder.imageKeys();
            built.lot = std::move(builder.scene());
            built.content = std::make_shared<ts2::content::Lot>(std::move(lot));
        }
        built.routeModels = app::readRouteModels(*assets.get(), file);
        built.view.start(built.lot, built.camera);
        // The game's live-mode camera gives the field of view, the zoom range and the pitch.
        if (auto rig = ts2::content::findCamera(install, "Live"); rig && !rig->levels.empty()) {
            built.camera.maxDistance = rig->levels.front().distance;
            built.camera.minDistance = rig->levels.back().distance;
            built.camera.rig = std::move(rig);
            built.camera.pivotHeight = 1;  // LiveCamera.txt's pivotheightabovefloor
            // The game's defaultcamerapitch: where the pitch starts between the zoom's least and most.
            built.camera.pitchBlend = built.camera.pitchBlendGoal = 0.15f;
            built.camera.zoomTo(built.camera.distance);
            built.camera.distanceGoal = built.camera.distance;
            built.camera.levelKeys = built.camera.lotKeys = true;
            // The view the lot was saved with, as the game's Live camera loads it.
            built.savedView = savedLotView(file, *built.camera.rig);
            if (built.savedView) {
                app::restoreView(built.camera, built.view, ts2::savedcamera::swappedAxes(*built.savedView));
            }
            // The studio is saved on its ground storey, but the game shows the walls above too.
            if (createSim) {
                built.view.view.level = built.view.top;
            }
        }
        built.freeRig = ts2::content::findCamera(install, "CameraMan");
        // Shown in its neighborhood, where its imposter was.
        if (footprint) {
            ts2::scene::Scene skirt;
            ts2::scene::SkirtArea area;
            if (hoodScene->terrain) {
                auto source = std::make_shared<SkirtSource>();
                source->assets = assets.get();
                source->hood = hoodScene;
                source->footprint = *footprint;
                source->terrainType = terrainType;
                source->roadTextures = ts2::content::lotSkirtRoadTextures(ts2::content::findProducts(install));
                source->lotHeights = lotHeights;
                source->groundLevel = groundLevel;
                source->worldBounds = worldBounds;
                source->groundLook = groundLook;
                source->poolStyleSea = poolStyleSea;
                source->smoothLotSkirts = smoothLotSkirts;
                source->defaultMargin = app::lotSkirtMargin(install);
                built.margin = lotViewOptions.skirtMargin.value_or(source->defaultMargin);
                std::tie(skirt, area) = makeSkirt(*source, built.margin);
                built.skirt = std::move(source);
            }
            built.lot = app::lotInNeighborhood(*hoodScene, std::move(built.lot), std::move(skirt), *footprint, area, &built.decorations,
                                               &built.surroundings, &built.firstImage);
            if (built.lot.terrain) {
                ts2::scene::markSeaCover(*built.lot.terrain, *footprint, worldBounds ? &*worldBounds : nullptr);
            }
            ts2::scene::lightLotSkirt(built.lot, built.lightState);
            app::placeCamera(built.camera, *footprint);
            built.place = footprint->place;
            built.camera.minFar = 2000;
            if (lotViewOptions.realHouses) {
                built.streetArea = app::streetShadowArea(footprint->x0, footprint->y0, footprint->x1, footprint->y1);
                if (built.streetArea.valid()) {
                    built.streetShadow = static_cast<int>(built.lot.images.size());
                    built.lot.images.push_back(app::emptyStreetShadow(built.streetArea));
                }
            }
        }
        ts2::scene::poolwater::lightPoolWater(built.lot, ts2::content::stateTime(built.lightState) != ts2::content::StateTime::Night);
        {
            ts2::diag::Timer timer("lot: make texture levels");
            ts2::scene::makeBlockLevels(built.lot);
        }
        built.gpu = renderer.prepare(built.lot);
        ts2::scene::dropPixelsDrawnFromBlocks(built.lot);
        return built;
    });
}

// Shows a lot that finished building instead of the neighborhood.
void Game::showLot(LotBuilt& built) {
    endCameraDrag();
    // Play changes the households, so the family pictures read them again back in the neighborhood.
    hoodPictures_.reset();
    tenantPortraits_.reset();
    unsavedHoodPictures_.clear();
    lot_ = std::move(built.lot);
    pixelsKeptFrom_ = lot_.images.size();
    sharedImages_.clear();
    for (std::size_t i = 0; i < built.imageKeys.size(); ++i) {
        if (!built.imageKeys[i].empty() && built.firstImage + i < lot_.images.size()) {
            sharedImages_.emplace(built.imageKeys[i], static_cast<int>(built.firstImage + i));
        }
    }
    lotRouteModels_ = std::move(built.routeModels);
    lotContent_ = std::move(built.content);
    wallManager_.reset();
    wallBuilder_.reset();
    floorBuilder_.reset();
    selectionImages_.clear();
    smashLit_.reset();
    floorsLaid_.clear();
    paintsDone_.clear();
    paintPlan_.clear();
    paintPlanCost_ = 0;
    paintPlanKey_.clear();
    paintPlanMode_.clear();
    paintHover_.reset();
    paintHeld_ = false;
    paintOutline_.reset();
    floorPlan_.clear();
    floorPlanWas_.clear();
    floorPlanKey_.clear();
    floorStart_.reset();
    floorHover_.reset();
    floorSupport_.reset();
    gridSupport_.reset();
    supportColumns_.clear();
    floorBlocked_.clear();
    wallPlanned_.clear();
    wallPlanWanted_.clear();
    wallsBuilt_.clear();
    platformsSmashed_.clear();
    levelled_.clear();
    stairsLevelled_ = false;
    stairsBuilt_.clear();
    wallPlanGround_ = {};
    wallPlanOk_ = true;
    wallDemolished_.clear();
    wallDemolishWanted_.clear();
    wallDemolishSold_.clear();
    wallDemolishOk_ = true;
    wallRefund_ = 0;
    cutsOf_.clear();
    liveDoorways_.reset();
    postTransModels_.clear();
    buyHand_.setWalls([this](std::uint32_t id, bool in) { toggleBuiltWalls(id, in); });
    buyHand_.setFloors([this](std::uint32_t id, bool in) { toggleFloors(id, in); });
    buyHand_.setPlatforms([this](std::uint32_t id, bool in) { togglePlatform(id, in); });
    buyHand_.setTerrain([this](std::uint32_t id, bool in) { toggleLevelled(id, in); });
    buyHand_.setPaint([this](std::uint32_t id, bool in) { togglePaint(id, in); });
    buyHand_.setStairs([this](std::uint32_t id, bool in) { toggleStairs(id, in); });
    // A career reward put down uses one of the Sim's tokens of it, an inventory item put down leaves
    // the inventory and an aspiration reward costs its points. Undo gives them back and redo takes
    // them again.
    buyHand_.setCareerUsed([this](std::uint32_t guid, std::int16_t owner, bool placed) {
        if (lotLife_) {
            lotLife_->useCareerReward(owner, guid, !placed);
        }
    });
    buyHand_.setTakenOut([this](std::uint32_t object, std::int16_t owner, bool reward, bool placed) {
        if (!lotLife_) {
            return;
        }
        if (reward) {
            lotLife_->spendRewardPoints(owner, object, !placed);
        } else if (placed) {
            lotLife_->inventoryPlaced(object);
        } else {
            lotLife_->inventoryUnplaced(object);
        }
    });
    {
        // Imposters around the lot take the lighting state's environment colour.
        const auto* state = ts2::content::findState(assets_.get()->lighting(), built.lightState);
        const std::array<float, 3> environment = state ? state->environment : std::array<float, 3>{1, 1, 1};
        renderer_.setImposterLight(environment);
        lotDaylight_ = std::make_unique<app::LotDaylight>(std::move(built.light), built.lightState, environment, built.place, !createSim_);
    }
    surroundings_.clear();
    skirtSource_ = built.skirt;
    margin_ = surroundingsKey(built.margin, skirtSource_ && skirtSource_->poolStyleSea);
    if (skirtSource_) {
        Surroundings& first = surroundings_[margin_];
        first.count = built.surroundings;
        first.decorations = built.decorations;
        if (lot_.terrain) {
            first.imposters = lot_.terrain->imposters;
        }
    }
    applyLotViewOptions();
    hoodOrbit_ = orbit_;
    // Toggle Ceiling stays as the player left it on the next lot, as the game keeps it in its properties.
    const bool ceilings = lotView_.view.ceilings;
    lotView_ = built.view;
    lotView_.view.ceilings = ceilings;
    orbit_ = built.camera;
    lotCameras_ = {};
    lotCamera_ = buyCamera_ = LotCamera::Live;
    orbit_.smoothFollow = options_.smoothFollow;
    orbit_.goal = orbit_.target;
    orbit_.useRigEasing();
    cameraHeight_ = {};
    lotPlace_ = built.place;
    streetShadow_ = built.streetShadow;
    streetArea_ = built.streetArea;
    renderer_.setStreetShadow(streetShadow_, app::streetShadowRows(streetArea_));
    applyNeighborHouses();
    if (orbit_.rig) {
        orbit_.limitGoal = keepNearLot(orbit_.rig->param("constraintwidth", 0));
        // The game sets a saved view's target as a goal, which keeps it near the lot.
        if (built.savedView && orbit_.limitGoal) {
            orbit_.limitGoal(*orbit_.goal);
            orbit_.target = *orbit_.goal;
        }
    }
    loadedView_.reset();
    if (built.savedView) {
        loadedView_ = LoadedView{*built.savedView, orbit_.target, orbit_.yaw};
    }
    freeCam_.reset();
    freeRig_ = std::move(built.freeRig);
    householdShown_ = false;
    stepTaken_ = true;
    hood_.gpu = renderer_.swap(std::move(built.gpu));
    if (renderer_.capabilities().threadedPrepare) {
        hoodLeft_ = std::move(hood_.gpu);
        hood_.gpu = {};
    }
    lotPicker_.prepare(lot_);
    hovered_ = 0;
    hoveredSim_ = false;
    spotTipObject_ = 0;
    spotTipShown_.reset();
    screen_.setSpotTip({});
    hideWorldTip();
    lotShown_ = ts2::platform::ticksNs();
    lotRealSeconds_ = 0;
    ts2::diag::info(std::format("lot {} shown after {:.1f} s", enteredLot_, secondsSince(lotLoadStarted_)));
    // The neighborhood's music fades out over 6 s once the lot is ready, as the opening music does.
    if (audio_) {
        audio_->fadeOutMusic("nhood", 6000);
    }

    screen_.setVisible(hoodUi_.root(), false);
    hoodUi_.showOptions(false);
    hoodUi_.showBin(app::NeighborhoodUi::Bin::None);
    hoodUi_.showTag(0, 0, 0);
    if (createSim_) {
        inNeighborhood_ = false;
        inLot_ = true;
        return;
    }
    lotUi_.setTestingCheats(cheats_.testingCheats());
    lotUi_.open();
    if (options_.bin == "audiooptions") {
        waitForAudioIndex();
        lotUi_.showOptions(true);
        lotUi_.audioOptions().show(true);
    }
    if (std::exchange(lotAfterColleges_, std::nullopt) == enteredLot_) {
        lotUi_.showOptions(true);
    }
    lotUi_.setNeighborhood(openName_);
    lotUi_.setChoosersWithoutPlus(app::choosersWithoutPlus(openFolder_));
    inNeighborhood_ = false;
    inLot_ = true;
}

// Back to the neighborhood, as it was.
void Game::leaveLot() {
    ts2::diag::step("back to the neighborhood");
    closeCreateSim();
    restoreUnsavedNewLot();
    saveDecorations();
    if (audio_) {
        audio_->stopAll();
    }
    endCameraDrag();
    moneyText_.hide(screen_);
    inLot_ = false;
    // Builds still running finish on the freeing thread below, so leaving doesn't wait for slow reads.
    std::future<SurroundingsBuilt> surroundingsBuilding = std::move(surroundingsBuilding_);
    surroundingsBuilding_ = {};
    neighborsToBuild_.clear();
    std::vector<std::shared_ptr<ts2::scene::Assets>> houseAssets;
    std::vector<std::future<std::shared_ptr<ts2::scene::Assets>>> houseAssetsOpening;
    std::vector<std::future<NeighborBuilt>> housesBuilding;
    for (HouseWorker& worker : houseWorkers_) {
        if (worker.building.valid()) {
            housesBuilding.push_back(std::move(worker.building));
        }
        houseAssets.push_back(std::move(worker.assets));
        houseAssetsOpening.push_back(std::move(worker.opening));
        worker = {};
    }
    neighborHouses_.clear();
    streetShadow_ = -1;
    renderer_.setStreetShadow(-1, {});
    sharedImages_.clear();
    neighborGrounds_.clear();
    renderer_.setNeighborGrounds(neighborGrounds_);
    renderer_.setImpostersLeftOut({});
    surroundings_.clear();
    skirtSource_.reset();
    unfadeImposters();
    // Freeing all of the lot at once took a fifth of a second.
    lotLeft_ = renderer_.swap(std::move(hood_.gpu));
    highlightedLot_ = 0;
    renderer_.show(hoodShown());
    stopLotEffects();
    lotFreeing_ = std::async(std::launch::async, [scene = std::move(lot_), life = std::move(lotLife_), daylight = std::move(lotDaylight_), houseAssets = std::move(houseAssets),
                                                 houseAssetsOpening = std::move(houseAssetsOpening), tv = std::move(tvStations_),
                                                 surroundingsBuilding = std::move(surroundingsBuilding), housesBuilding = std::move(housesBuilding)]() mutable {
        if (surroundingsBuilding.valid()) {
            surroundingsBuilding.wait();
        }
        for (auto& house : housesBuilding) {
            house.wait();
        }
        housesBuilding.clear();
        daylight.reset();
        scene = {};
        // The TV stations go after the lot, whose materials still point at them.
        life.reset();
        tv.reset();
        houseAssets.clear();
        houseAssetsOpening.clear();
    });
    lot_ = {};
    // Poses are kept by object id, and the next lot reuses ids.
    lotPose_ = {};
    lotRouteModels_.reset();
    if (freeCam_) {
        freeCam_.reset();
        freeMouse_.reset();
        lotUi_.hideForFreeCamera(false);
        pf::showCursor();
    }
    lotUi_.close();
    pieMenu_.close();
    babyNames_.close(screen_);
    pausedBeforeBabyNames_.reset();
    pausedBeforePhoneBook_.reset();
    phoneBook_.close(screen_);
    pausedBeforeTypePicker_.reset();
    typePicker_.close(screen_);
    pausedBeforeChangeAppearance_.reset();
    changeAppearance_.close(screen_);
    pausedBeforePlanOutfit_.reset();
    planOutfitSim_.reset();
    planOutfitShown_.reset();
    appearanceShown_.reset();
    planOutfit_.close(screen_);
    pausedBeforeMessage_.reset();
    messageBox_.close(screen_);
    hovered_ = 0;
    hoveredSim_ = false;
    spotTipObject_ = 0;
    spotTipShown_.reset();
    screen_.setSpotTip({});
    hideWorldTip();
    renderer_.setHighlight(0, 0);
    changeAppearanceSim_.reset();
    renderer_.setTileHighlight({});
    renderer_.setImposterLight(hood_.times.now().imposters);
    portraitRedraw_.reset();
    portraitFromData_ = false;
    // An upload made again from the scene has the light the neighborhood opened with, not the
    // Day/Night Toggle's.
    renderer_.setObjectLighting(hood_.times.now().objects);
    if (!hood_.times.now().sky.empty()) {
        renderer_.setNeighborhoodSky(hood_.times.now().sky);
    }
    renderer_.setImpostersShown(true);
    orbit_ = hoodOrbit_;
    orbit_.dragSpeed = {0, 0};
    screen_.setVisible(hoodUi_.root(), true);
    inNeighborhood_ = true;
    if (audio_ && options_.shot.empty()) {
        audio_->startMusic("nhood");
    }
    // Lot Imposters may have changed in the lot.
    if (hoodHighImposters() != highImposters_) {
        startImposterBaker(!highImposters_);
    }
    // So may Water.
    if (hoodWaterStale()) {
        refreshNeighborhood();
    }
}

void Game::refreshNeighborhood() {
    if (building_.valid() || hoodRefreshing_.valid() || !inNeighborhood_) {
        return;
    }
    // The build reads the package, so decorations placed or deleted since the last save are written
    // first. Otherwise deleted ones come back in the scene while the tool no longer has them.
    saveDecorations();
    hoodRefreshPackage_ = openPackage_;
    hoodRefreshing_ = startNeighborhoodBuild(openPackage_);
}

void Game::showRefreshedNeighborhood(Built built) {
    // Built for a neighborhood that is no longer the one shown, or while a lot opened: not wanted.
    if (!inNeighborhood_ || hoodRefreshPackage_ != openPackage_) {
        bulldozedLot_ = 0;
        renderer_.setImpostersLeftOut({});
        bulldozingPopup_.close(screen_);
        return;
    }
    // A bulldozed lot still in it was read before the bulldoze (a build already under way): it is
    // read again, and this one is not shown.
    if (bulldozedLot_ != 0 && std::any_of(built.stats.lotFootprints.begin(), built.stats.lotFootprints.end(),
                                          [&](const ts2::scene::LotFootprint& f) { return f.id == bulldozedLot_; })) {
        refreshNeighborhood();
        return;
    }
    // Decorations changed while it was built are not in it, so they are saved and it is built again.
    if (!decorating_.unsaved.empty()) {
        saveDecorations();
        refreshNeighborhood();
        return;
    }
    if (bulldozedLot_ != 0) {
        bulldozedLot_ = 0;
        renderer_.setImpostersLeftOut({});
        bulldozingPopup_.close(screen_);
    }
    hoodEffectPlayer_.reset();
    freeImposterBaker();
    const bool atNight = hood_.times.atNight;
    forgetDecorating();
    hood_.scene = std::move(built.scene);
    hoodPictures_.reset();
    hood_.stats = std::move(built.stats);
    hood_.plumbobs = std::move(built.plumbobs);
    hood_.times = std::move(built.times);
    hood_.effects = std::move(built.effects);
    hoodUi_.takeHouseholds(std::move(built.panel));
    startTenantPortraits();
    hoodSea_ = built.realisticSea;
    hoodPonds_ = built.realisticPonds;
    renderer_.upload(std::move(built.gpu));
    renderer_.setImposterLight(hood_.times.now().imposters);
    highlightedLot_ = 0;
    renderer_.show(hoodShown());
    // The time of day it was shown at.
    if (hood_.times.atNight != atNight) {
        toggleNight();
    }
    startHoodEffects();
    startImposterBaker(hoodHighImposters());
    ts2::diag::info("neighborhood: built again");
    if (hoodWaterStale()) {
        refreshNeighborhood();
    }
}

void Game::applySeaWater() {
    if (inLot_ && skirtSource_ && skirtSource_->poolStyleSea != realisticSea_) {
        auto source = std::make_shared<SkirtSource>(*skirtSource_);
        source->poolStyleSea = realisticSea_;
        skirtSource_ = std::move(source);
        showMargin(lotViewOptions_.skirtMargin.value_or(skirtSource_->defaultMargin));
    }
    if (inNeighborhood_ && hoodWaterStale()) {
        refreshNeighborhood();
    }
}

// The lot's speed, mode and quit commands from the game's key tables (P, Pause, ` or 0 on the
// number pad pause, 1, 2 and 3 pick a speed, F1, F2, F3 and F5 the modes and options, Q quits).
app::LotUi::Action Game::lotKey(const ts2::ui::Accelerators::Binding& binding) {
    using Action = app::LotUi::Action;
    switch (binding.command) {
    case app::command::kPause: return Action::Pause;
    case app::command::kSpeed:
        return binding.param == 0 ? Action::Normal : binding.param == 1 ? Action::High : binding.param == 2 ? Action::Ultra : Action::None;
    case app::command::kSetMode:
        switch (binding.param) {
        case 0: return lotUi_.modeKey(app::LotUi::Mode::Live);
        case 1: return lotUi_.modeKey(app::LotUi::Mode::Buy);
        case 2: return lotUi_.modeKey(app::LotUi::Mode::Build);
        case 4: {
            const bool wasLive = lotUi_.liveMode();
            lotUi_.showOptions(!lotUi_.optionsShown());
            return wasLive ? Action::LeftLiveMode : lotUi_.liveMode() ? Action::BackToLiveMode : Action::None;
        }
        default: return Action::None;
        }
    case app::command::kQuit: return Action::Quit;
    default: return Action::None;
    }
}

void Game::lotAction(app::LotUi::Action action) {
    using Action = app::LotUi::Action;
    if (action == Action::Neighborhood) {
        askToLeave(std::nullopt);
        return;
    }
    if (action == Action::MainMenu) {
        showChooser();
        return;
    }
    if (action == Action::CollegeChooser) {
        openCollegeChooser();
        return;
    }
    if (action == Action::Quit) {
        openQuitBox(lotChanged());
        return;
    }
    // Save writes the lot where it is, without asking, as the game's does, with its "Saving Lot" box.
    if (action == Action::Save) {
        if (!savingPopup_.isOpen()) {
            saveLotShown([](const std::string& problem) {
                if (!problem.empty()) {
                    ts2::diag::error("the lot could not be saved: " + problem);
                }
            });
        }
        return;
    }
    if (action == Action::FloorUp || action == Action::FloorDown) {
        lotView_.stepLevel(action == Action::FloorUp ? 1 : -1, orbit_);
        return;
    }
    if (action == Action::WallMode) {
        lotView_.setWallMode(lotUi_.pickedWallMode());
        return;
    }
    if (action == Action::ToggleCeiling) {
        lotView_.view.ceilings = !lotView_.view.ceilings;
        ts2::diag::step(lotView_.view.ceilings ? "view: ceilings on" : "view: ceilings off");
        return;
    }
    if (!lotLife_) {
        return;
    }
    switch (action) {
    case Action::Pause: lotLife_->setPaused(!lotLife_->paused()); break;
    // The pause sign resumes the game, without a sound.
    case Action::Resume: lotLife_->setPaused(false); break;
    case Action::Normal: lotLife_->setSpeed(ts2::sim::Speed::Normal); break;
    case Action::High: lotLife_->setSpeed(ts2::sim::Speed::High); break;
    case Action::Ultra: lotLife_->setSpeed(ts2::sim::Speed::Ultra); break;
    // Options, Buy and Build hold the game paused.
    case Action::LeftLiveMode:
        pausedBeforeOptions_ = lotLife_->paused();
        lotLife_->setPaused(true);
        break;
    case Action::BackToLiveMode:
        if (lotContent_) {
            // Nothing the hand holds and no planned floor may count in the lot's value.
            settleHand();
            stopFloorTool();
            lotLife_->simulation().enterLiveMode(*lotContent_);
        }
        lotLife_->setPaused(pausedBeforeOptions_);
        break;
    case Action::GraphicsOptionChanged:
        hoodUi_.graphicsOptions().takeSettings(lotUi_.graphicsOptions());
        applyGraphicsOptions();
        applyDisplayOptions();
        break;
    case Action::AudioOptionChanged:
        hoodUi_.audioOptions().takeSettings(lotUi_.audioOptions());
        applyAudioOptions();
        break;
    // The game turns the camera the new way the moment Camera Rotation is picked.
    case Action::GameOptionChanged:
        sims1Turn_ = lotUi_.gameOptions().flag("rotateCameraSims1Mode", sims1Turn_);
        hoodUi_.gameOptions().takeSettings(lotUi_.gameOptions());
        applyLotViewOptions();
        applyNeighborHouses();
        renderer_.show(lotShown());
        if (const auto freeWill = lotUi_.takeFreeWill(); freeWill && lotLife_) {
            lotLife_->simulation().globals()[ts2::sim::global::kFreeWill] = *freeWill ? 1 : 0;
        }
        break;
    case Action::RewardsOpened:
        pausedBeforeRewards_ = lotLife_->paused();
        lotLife_->setPaused(true);
        break;
    case Action::RewardsClosed: lotLife_->setPaused(pausedBeforeRewards_); break;
    case Action::SelectSim:
        // Clicking the selected Sim's thumbnail again centres the camera on the Sim and ends any
        // tracking.
        if (lotUi_.clickedSim() == lotLife_->selected()) {
            orbit_.subject = nullptr;
            centreOnSim(lotUi_.clickedSim());
        } else {
            lotLife_->select(lotUi_.clickedSim());
        }
        break;
    case Action::TrackSim: trackSim(lotUi_.clickedSim()); break;
    case Action::CloseNotification: lotUi_.closeClickedNotification(*lotLife_); break;
    case Action::SellHeld: sellHeld(); break;
    case Action::HandTool:
        // The catalog item not bought yet is dropped.
        if (lotLife_ && buyHand_.buying()) {
            buyHand_.cancel(*lotLife_);
        }
        buyTool_ = app::LotUi::Tool::Hand;
        cursors_.show(app::Cursors::kArrow);
        break;
    case Action::DesignTool: pickBuyTool(app::LotUi::Tool::Design); break;
    case Action::EyedropperTool: pickBuyTool(app::LotUi::Tool::Eyedropper); break;
    case Action::SledgehammerTool: pickBuyTool(app::LotUi::Tool::Sledgehammer); break;
    case Action::DayNight: toggleDayNight(); break;
    case Action::TopDownView: toggleLotCamera(LotCamera::TopDown); break;
    case Action::CeilingView: toggleLotCamera(LotCamera::Ceiling); break;
    case Action::Undo: undoHand(false); break;
    case Action::Redo: undoHand(true); break;
    case Action::CentreOnNeighbor:
        // A notification's Sim picture centres the camera on that Sim when it is on the lot.
        if (const auto sim = lotLife_->simulation().world().neighborData(lotUi_.clickedNeighbor(), 0); sim && *sim > 0) {
            orbit_.subject = nullptr;
            centreOnSim(*sim);
        }
        break;
    default: break;
    }
}

// A right click on a Sim's thumbnail: the camera centres on the Sim and tracks it, or stops
// tracking it when it already does. A Sim that isn't on the lot is not tracked.
void Game::trackSim(std::int16_t sim) {
    if (orbit_.subject && trackedSim_ == sim) {
        orbit_.subject = nullptr;
        return;
    }
    if (!centreOnSim(sim)) {
        return;
    }
    trackedSim_ = sim;
    orbit_.subject = [this, sim] { return simRoot(sim); };
}

// Centres the camera on a Sim on the lot, ending any tracking, and returns false for a Sim that
// isn't on it. The view first changes storey to the Sim's (see showSimStorey).
bool Game::centreOnSim(std::int16_t sim) {
    const auto root = simRoot(sim);
    if (!root) {
        return false;
    }
    if (const auto* object = lotLife_ ? lotLife_->simulation().world().find(sim) : nullptr) {
        showSimStorey(*object);
    }
    orbit_.centreOn(*root);
    return true;
}

// The view's storey for a Sim the camera centres on or tracks, as the game picks it: a Sim indoors
// gets its storey either way, a Sim outside only when the view is below it. So a tracked Sim walking
// down from a deck to the garden leaves the view on the deck's storey.
void Game::showSimStorey(const ts2::sim::SimObject& object) {
    if (object.level <= 0 || object.x == ts2::sim::kOffLot || object.y == ts2::sim::kOffLot) {
        return;
    }
    const int storey = lotView_.ground + object.level - 1;
    // Positions are kept in 1/65536 tiles.
    const float x = static_cast<float>(object.x) / 65536, y = static_cast<float>(object.y) / 65536;
    // Outside as the room's "outside" field has it: a room its outside layer's walls don't enclose.
    // A fenced yard is a room of its own but still outside.
    const auto& rooms = lotLife_->simulation().world().rooms();
    const ts2::sim::RoomInfo* room = rooms.room(rooms.roomAtPosition(object.level - 1, x, y));
    const bool indoors = room != nullptr && room->layerRegion[0] > 0;
    if (indoors || lotView_.view.level < storey) {
        lotView_.changeLevel(storey - lotView_.view.level, orbit_);
    }
}

// While the camera tracks a Sim, the view keeps to the Sim's storey by the same rule as centring:
// it moves as soon as the Sim reaches another storey or walks indoors from a deck or the yard. A
// storey change by the player ends the tracking, so the rule never fights the player.
void Game::followSimStorey() {
    if (const auto* object = orbit_.subject && lotLife_ ? lotLife_->simulation().world().find(trackedSim_) : nullptr) {
        showSimStorey(*object);
    }
}

// Where a Sim's joint (root_trans unless named) is in the world as last posed, none for a Sim not on
// the lot. A rig without that joint gives its root_trans.
std::optional<ts2::render::Vec3> Game::simRoot(std::int16_t sim, const char* joint) const {
    for (const auto& [actor, nodes] : lotPose_.nodes) {
        if (actor >= lot_.actors.size() || lot_.actors[actor].object != static_cast<std::uint32_t>(sim) || !lot_.actors[actor].rig) {
            continue;
        }
        int root = lot_.actors[actor].rig->find(joint);
        if (root < 0) {
            root = lot_.actors[actor].rig->find("root_trans");
        }
        if (root < 0 || static_cast<std::size_t>(root) >= nodes.size()) {
            return std::nullopt;
        }
        const auto place = lot_.actors[actor].place * nodes[static_cast<std::size_t>(root)];
        float at[3] = {0, 0, 0};
        place.apply(at, true);
        return ts2::render::Vec3{at[0], at[1], at[2]};
    }
    return std::nullopt;
}

// A click on the lot where no object is highlighted: on empty floor, ground or pool water the
// selected Sim's destination is made there and its pie menu opens. The water's point is on the pool's
// level, below the ground, as the game's Swim Here destination stands. False when nothing opens.
bool Game::openGroundMenu(float x, float y) {
    const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
    const auto& eye = orbit_.camera().eye;
    const auto hit = lotPicker_.pick(lot_, lotVisible_, eye, ray, &lotPose_);
    if (!hit || !lotLife_) {
        return false;
    }
    const auto& instance = lot_.instances[hit->instance];
    const bool water = instance.name == "pool water";
    const bool floor = instance.part == ts2::scene::Part::Floor;
    const bool terrain = instance.name == "terrain";
    if (instance.object != 0 || !(floor || terrain)) {
        return false;
    }
    constexpr int kPoolStorey = 0;
    const int storey = water ? kPoolStorey : terrain ? 1 : instance.level - lot_.groundLevel + 1;
    const std::array<float, 3> at{eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance, eye[2] + ray[2] * hit->distance};
    auto ground = lotLife_->groundPieMenu(at, storey);
    if (ground.choices.empty()) {
        return false;
    }
    pieObject_ = ground.object;
    const auto [ux, uy] = toUi(x, y);
    pieMenu_.open(std::move(ground.choices), ux, uy, uiWidth_, uiHeight_);
    return true;
}

// The right button held from a press on the lot or neighborhood drags the camera: a small square
// marks the press point, and once the mouse is more than 8 pixels from it (along either axis) the
// cursor is the turned drag arrow pointing from the press point to the mouse. Within those 8
// pixels it is the cursor for what is under the mouse.
void Game::cameraDrag(const pf::Event& e, float x, float y) {
    // The middle button turns the camera: the pointer hides and stays where it was pressed (the
    // game puts it back after every move), with the game's picture centred on that point.
    const auto [ux, uy] = toUi(x, y);
    if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Middle && !pieMenu_.isOpen() && !turnFrom_ && !screen_.over(ux, uy)) {
        turnFrom_ = {e.x, e.y};
        ts2::ui::Window mark;
        // Its magenta shows through, as it does in the game.
        const std::uint32_t markImage = inLot_ ? kTurnMark : kTurnMarkSides;
        mark.attributes = {{"iid", "IGZWinBMP"}, {"paint", "yes"}, {"area", "(0,0,1,1)"}, {"winflag_visible", "yes"}, {"winflag_pbufftrans", "yes"},
                           {"image", std::format("{{{:08x},{:08x}}}", kTurnMarkGroup, markImage)}};
        turnMark_ = screen_.addWindows({mark}, 0, 0);
        screen_.setPassive(turnMark_);
        if (const auto image = data_.image(kTurnMarkGroup, markImage)) {
            screen_.resize(turnMark_, static_cast<int>(image->width), static_cast<int>(image->height));
        }
        screen_.move(turnMark_, ux - screen_.width(turnMark_) / 2, uy - screen_.height(turnMark_) / 2);
        pf::hideCursor();
        return;
    }
    if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Middle && turnFrom_) {
        pf::showCursor();
        turnFrom_.reset();
        screen_.remove(turnMark_);
        turnMark_ = -1;
        return;
    }
    // Each move turns by how far the pointer went from the press point, and the pointer goes back
    // there (the move that causes lands on the press point and turns nothing).
    if (e.type == pf::Event::Type::MouseMotion && turnFrom_) {
        const float dx = e.x - (*turnFrom_)[0], dy = e.y - (*turnFrom_)[1];
        if (dx != 0 || dy != 0) {
            orbit_.turnMove[0] += sims1Turn_ ? -dx : dx;
            orbit_.turnMove[1] += dy;
            if (pf::Window* window = pf::mouseFocus()) {
                window->warpMouse((*turnFrom_)[0], (*turnFrom_)[1]);
            }
        }
        return;
    }
    if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Right && !pieMenu_.isOpen() && !screen_.over(ux, uy)) {
        dragFrom_ = {x, y};
        screen_.remove(pressMark_);
        pressMark_ = screen_.load(kUiScripts, kPressMark, 0, 0);
        screen_.setPassive(pressMark_);
        screen_.move(pressMark_, ux - screen_.width(pressMark_) / 2, uy - screen_.height(pressMark_) / 2);
    } else if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Right && dragFrom_) {
        dragFrom_.reset();
        orbit_.dragSpeed = {0, 0};
        screen_.remove(pressMark_);
        pressMark_ = -1;
        hoverAt_ = {x, y};  // the live cursor again, for what is under the mouse now
    } else if (e.type == pf::Event::Type::MouseMotion && dragFrom_) {
        const float dx = x - (*dragFrom_)[0], dy = y - (*dragFrom_)[1];
        // Every move scrolls (which ends any tracking), but within 8 pixels of the press point the
        // scroll speed is zero.
        const bool dragging = std::max(std::abs(dx), std::abs(dy)) > 8;
        orbit_.scrollBy(dragging ? dx * 0.25f : 0.0f, dragging ? dy * 0.25f : 0.0f, width_, height_);
        if (dragging) {
            cursors_.showDragArrow(-std::atan2(dy, dx));
        } else {
            cursors_.show(inLot_ ? liveCursor_ : hoodCursor_);
        }
    }
}

// Ends a camera drag or turn under way, as when the view changes before the button comes up: its
// marks go and the pointer shows again.
void Game::endCameraDrag() {
    dragFrom_.reset();
    orbit_.dragSpeed = {0, 0};
    screen_.remove(pressMark_);
    pressMark_ = -1;
    if (turnFrom_) {
        turnFrom_.reset();
        screen_.remove(turnMark_);
        turnMark_ = -1;
        pf::showCursor();
    }
}

// An open pie menu shows the arrow, not the live cursor of what is under it.
void Game::showPieCursor() {
    hoverAt_.reset();
    cursors_.show(app::Cursors::kArrow);
}

// As the game keeps its lot cameras' goals: between the lot's edges moved in by the camera's
// constraint width (negative: out past them), along each of the lot's axes, the far edge winning
// when they cross. Nothing is kept while the lot's size is unknown.
std::function<void(app::Vec3&)> Game::keepNearLot(float inset) const {
    if (lot_.lotSize[0] <= 0 || lot_.lotSize[1] <= 0) {
        return {};
    }
    return [place = lotPlace_, size = lot_.lotSize, inset](app::Vec3& goal) {
        float at[3] = {goal[0], goal[1], goal[2]};
        place.rigidInverse().apply(at, true);
        for (std::size_t k = 0; k < 2; ++k) {
            at[k] = std::min(std::max(at[k], inset), size[k] - inset);
        }
        place.apply(at, true);
        goal = {at[0], at[1], goal[2]};
    };
}

// Tab (or Y) in a lot turns the free camera on, and Tab, Y or Escape off. On, the pointer hides and
// is held in the middle of the window, where the mouse looks round from. Off, the lot camera takes
// over from its view. In the neighborhood Tab turns its own free camera on, Tab or Escape off,
// and the neighborhood camera comes back where it was.
void Game::toggleFreeCamera() {
    if (freeCam_ && hoodOrbitBefore_) {
        freeCam_.reset();
        freeMouse_.reset();
        orbit_ = std::move(*hoodOrbitBefore_);
        hoodOrbitBefore_.reset();
        hoodUi_.hidePuck(false);
        pf::showCursor();
        return;
    }
    if (!freeCam_ && inNeighborhood_) {
        if (!hoodFreeRig_ || !orbit_.rig) {
            return;
        }
        endCameraDrag();
        hoodOrbitBefore_ = orbit_;
        freeCam_.emplace(*hoodFreeRig_);
        freeCam_->enter(orbit_);
        hoodUi_.showTag(0, 0, 0);
        // Only the puck hides, as in the game. The top bar stays.
        hoodUi_.hidePuck(true);
        pf::hideCursor();
        return;
    }
    if (freeCam_) {
        auto toLot = [this](const app::Vec3& p) {
            float at[3] = {p[0], p[1], p[2]};
            lotPlace_.rigidInverse().apply(at, true);
            return app::Vec3{at[0], at[1], at[2]};
        };
        auto fromLot = [this](const app::Vec3& p) {
            float at[3] = {p[0], p[1], p[2]};
            lotPlace_.apply(at, true);
            return app::Vec3{at[0], at[1], at[2]};
        };
        freeCam_->leave(orbit_, toLot, fromLot);
        freeCam_.reset();
        freeMouse_.reset();
        lotUi_.hideForFreeCamera(false);
        pf::showCursor();
        return;
    }
    if (!freeRig_ || !orbit_.rig) {
        return;
    }
    pieMenu_.close();
    endCameraDrag();
    freeCam_.emplace(*freeRig_);
    freeCam_->enter(orbit_);
    hovered_ = 0;
    hoveredSim_ = false;
    spotTipObject_ = 0;
    spotTipShown_.reset();
    screen_.setSpotTip({});
    hideWorldTip();
    // Only the pause frame stays on screen, as in the game.
    lotUi_.hideForFreeCamera(true);
    pf::hideCursor();
}

// The neighborhood free camera's ground: the terrain, or the water's surface where that is higher,
// kept between -200 and 10000.
std::function<float(float, float, std::array<float, 4>&, unsigned&)> Game::hoodFreeGround() const {
    return [this](float x, float y, std::array<float, 4>&, unsigned&) {
        const float terrain = hoodEffectTerrain_.height ? hoodEffectTerrain_.height(x, y) : hoodEffectTerrain_.waterLevel;
        return std::clamp(std::max(terrain, hoodEffectTerrain_.waterLevel), -200.0f, 10000.0f);
    };
}

// It stays over the neighborhood's area.
std::function<void(app::Vec3&)> Game::hoodFreeBounds() const {
    const float width = static_cast<float>(hood_.stats.width) * 10, depth = static_cast<float>(hood_.stats.height) * 10;
    return [width, depth](app::Vec3& goal) {
        goal[0] = std::clamp(goal[0], 0.0f, width);
        goal[1] = std::clamp(goal[1], 0.0f, depth);
    };
}

// The mouse while the free camera is on: where the pointer went, for the next frame.
void Game::freeCameraMouse(const pf::Event& e) {
    if (e.type == pf::Event::Type::MouseMotion) {
        freeMouse_ = std::array<float, 2>{e.x, e.y};
    }
}

// As the game: once a frame the free camera looks round by how far the pointer went from the
// middle of the window, and the pointer goes back there (while the window has the mouse).
void Game::freeCameraLook() {
    pf::Window* window = pf::mouseFocus();
    if (!freeMouse_ || !window) {
        freeMouse_.reset();
        return;
    }
    int w = 0, h = 0;
    window->size(w, h);
    const float cx = static_cast<float>(w / 2), cy = static_cast<float>(h / 2);
    const float dx = (*freeMouse_)[0] - cx, dy = (*freeMouse_)[1] - cy;
    freeMouse_.reset();
    if (dx != 0 || dy != 0) {
        freeCam_->look(dx, dy);
        window->warpMouse(cx, cy);
    }
}

// The mouse over the lot: the open pie menu takes it first, then a click on an object or on the
// ground, then the panels and the camera.
void Game::lotMouse(const pf::Event& e, float x, float y) {
    const auto [ix, iy] = toUi(x, y);
    lotMouseUi_ = {ix, iy};
    if (e.type == pf::Event::Type::MouseMotion || e.type == pf::Event::Type::MouseDown) {
        mouseShift_ = e.shift;
    }
    if (babyNames_.isOpen() && !quitBox_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left) {
            babyNames_.mouseDown(screen_, ix, iy);
        } else if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left) {
            babyNames_.mouseUp();
        } else if (e.type == pf::Event::Type::MouseMotion) {
            babyNames_.mouseMoved(screen_, ix, iy);
        }
        if (const auto clicked = screen_.mouse(ix, iy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9);
            clicked && babyNames_.clickedOk(screen_, *clicked)) {
            answerBabyNames();
        }
        return;
    }
    if (quitBox_.isOpen() || errorBox_.isOpen() || colleges_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (const auto clicked = screen_.mouse(ix, iy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9)) {
            windowClicked(*clicked);
        }
        return;
    }
    if (familyTree_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (familyTree_.mouse(screen_, ix, iy, down_)) {
            return;
        }
        if (const auto clicked = screen_.mouse(ix, iy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9)) {
            familyTreeClicked(*clicked);
        }
        return;
    }
    if (lifetimeBenefits_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (secondaryAspiration_.isOpen()) {
            secondaryAspiration_.mouseAt(screen_, ix, iy);
        } else {
            lifetimeBenefits_.mouseAt(screen_, ix, iy);
        }
        if (const auto clicked = screen_.mouse(ix, iy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9)) {
            lifetimeBenefitsClicked(*clicked);
        }
        return;
    }
    if (phoneBook_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        std::optional<std::int16_t> picked;
        if (const auto clicked = screen_.mouse(ix, iy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9);
            clicked && phoneBook_.clicked(screen_, *clicked, picked)) {
            answerPhoneBook(picked);
        }
        return;
    }
    if (messageBox_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        if (const auto clicked = screen_.mouse(ix, iy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9)) {
            if (const auto button = messageBox_.clicked(screen_, *clicked)) {
                    answerMessage(static_cast<std::uint8_t>(*button - 2));
            }
        }
        return;
    }
    if (lotUi_.designDialog().isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        bool accepted = false;
        if (const auto clicked = screen_.mouse(ix, iy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9);
            clicked && lotUi_.designDialog().clicked(screen_, *clicked, accepted)) {
            answerDesign(accepted);
        } else if (lotUi_.designDialog().takePicked()) {
            previewDesign();
        }
        return;
    }
    if (destination_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        std::optional<std::int32_t> picked;
        if (const auto clicked = screen_.mouse(ix, iy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9);
            clicked && destination_.clicked(screen_, *clicked, picked)) {
            answerDestination(picked);
        }
        return;
    }
    if (typePicker_.isOpen()) {
        cursors_.show(app::Cursors::kArrow);
        std::optional<std::uint32_t> picked;
        if (const auto clicked = screen_.mouse(ix, iy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9);
            clicked && typePicker_.clicked(screen_, *clicked, picked)) {
            answerTypePicker(picked);
        }
        return;
    }
    if (changeAppearance_.isOpen()) {
        // As the game does, dragging the Sim view with the left button turns the Sim, with the
        // pointer hidden, and letting go puts the pointer back in the middle of the view.
        const bool left = e.type != pf::Event::Type::MouseMotion && e.button == pf::MouseButton::Left;
        if (changeAppearance_.turning()) {
            if (e.type == pf::Event::Type::MouseMotion) {
                changeAppearance_.turnTo(ix);
            } else if (left && e.type == pf::Event::Type::MouseUp) {
                const auto [cx, cy] = changeAppearance_.endTurn(screen_);
                pf::showCursor();
                if (pf::Window* window = pf::mouseFocus()) {
                    window->warpMouse(static_cast<float>(cx) * uiScale_, static_cast<float>(cy) * uiScale_);
                }
            }
            return;
        }
        const bool overView = changeAppearance_.overSimView(screen_, ix, iy);
        if (overView && left && e.type == pf::Event::Type::MouseDown) {
            changeAppearance_.startTurn(ix);
            pf::hideCursor();
            return;
        }
        cursors_.show(overView ? app::Cursors::kSimsRotate : app::Cursors::kArrow);
        if (const auto clicked = screen_.mouse(ix, iy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9)) {
            if (const auto ok = changeAppearance_.clicked(screen_, *clicked)) {
                answerChangeAppearance(*ok);
            }
        }
        return;
    }
    if (planOutfit_.isOpen()) {
        // The Sim view turns as the appearance editor's does.
        const bool left = e.type != pf::Event::Type::MouseMotion && e.button == pf::MouseButton::Left;
        if (planOutfit_.turning()) {
            if (e.type == pf::Event::Type::MouseMotion) {
                planOutfit_.turnTo(ix);
            } else if (left && e.type == pf::Event::Type::MouseUp) {
                const auto [cx, cy] = planOutfit_.endTurn(screen_);
                pf::showCursor();
                if (pf::Window* window = pf::mouseFocus()) {
                    window->warpMouse(static_cast<float>(cx) * uiScale_, static_cast<float>(cy) * uiScale_);
                }
            }
            return;
        }
        const bool overView = planOutfit_.overSimView(screen_, ix, iy);
        if (overView && left && e.type == pf::Event::Type::MouseDown) {
            planOutfit_.startTurn(ix);
            pf::hideCursor();
            return;
        }
        cursors_.show(overView ? app::Cursors::kSimsRotate : app::Cursors::kArrow);
        if (const auto clicked = screen_.mouse(ix, iy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9)) {
            if (const auto ok = planOutfit_.clicked(screen_, *clicked)) {
                answerPlanOutfit(*ok);
            }
        }
        return;
    }
    if (pieMenu_.isOpen()) {
        using Mouse = app::PieMenuUi::Mouse;
        const bool leftButton = e.type != pf::Event::Type::MouseMotion && e.button == pf::MouseButton::Left;
        const bool right = e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Right;
        const Mouse what = right ? Mouse::RightDown
                           : leftButton ? (e.type == pf::Event::Type::MouseDown ? Mouse::LeftDown : Mouse::LeftUp)
                                        : Mouse::Move;
        if (const auto picked = pieMenu_.mouse(ix, iy, what); picked && lotLife_) {
            lotLife_->choose(pieObject_, *picked);
        }
        if (!pieMenu_.isOpen()) {
            hoverAt_ = {x, y};  // the live cursor again, for what is under the mouse now
        }
        return;
    }
    const bool leftDown = e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left;
    // While the hand holds an object, the button going down starts a drag that turns it in place, and
    // the button coming up puts it down.
    if (buyDragFrom_ && lotLife_) {
        if (e.type == pf::Event::Type::MouseMotion) {
            dragTurnHand(x, y);
            return;
        }
        if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left) {
            const bool putDown = !buyDragLifted_;
            buyDragFrom_.reset();
            buyDragCursor_.reset();
            buyDragLifted_ = false;
            if (putDown) {
                paidHand(buyHand_.click(*lotLife_, 0));
            }
            cursors_.show(buyHand_.carrying() ? app::Cursors::kHandHolding : app::Cursors::kArrow);
            return;
        }
    }
    // Build mode's wall tool takes the left button on the lot, and follows the mouse while it is held.
    if (lotLife_ && buyTool_ == app::LotUi::Tool::Wall && lotUi_.mode() == app::LotUi::Mode::Build) {
        if (!screen_.over(ix, iy) || wallStart_) {
            wallMouse_ = std::array<float, 2>{x, y};
        } else {
            wallMouse_.reset();
        }
        if (leftDown && !screen_.over(ix, iy)) {
            wallButton(true);
            return;
        }
        if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left && wallStart_) {
            wallButton(false);
            return;
        }
    }
    // Build mode's wall paint tool takes the left button on the lot in the same way.
    if (lotLife_ && buyTool_ == app::LotUi::Tool::WallPaint && lotUi_.mode() == app::LotUi::Mode::Build) {
        if (!screen_.over(ix, iy) || paintHeld_) {
            paintMouse_ = std::array<float, 2>{x, y};
        } else {
            paintMouse_.reset();
        }
        if (leftDown && !screen_.over(ix, iy)) {
            paintButton(true);
            return;
        }
        if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left && paintHeld_) {
            paintButton(false);
            return;
        }
    }
    // Build mode's stairs tool takes the left button on the lot in the same way.
    if (lotLife_ && buyTool_ == app::LotUi::Tool::Stairs && lotUi_.mode() == app::LotUi::Mode::Build) {
        if (!screen_.over(ix, iy) || stairsHeld_) {
            stairsMouse_ = std::array<float, 2>{x, y};
            stairsMouseMoved_ = stairsMouseMoved_ || e.type == pf::Event::Type::MouseMotion;
        } else {
            stairsMouse_.reset();
        }
        if (leftDown && !screen_.over(ix, iy)) {
            stairsButton(true);
            return;
        }
        if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left && stairsHeld_) {
            stairsButton(false);
            return;
        }
    }
    // Build mode's platform tool takes the left button on the lot in the same way.
    if (lotLife_ && buyTool_ == app::LotUi::Tool::Platform && lotUi_.mode() == app::LotUi::Mode::Build) {
        if (!screen_.over(ix, iy) || platformStart_) {
            platformMouse_ = std::array<float, 2>{x, y};
        } else {
            platformMouse_.reset();
        }
        if (leftDown && !screen_.over(ix, iy)) {
            platformButton(true);
            return;
        }
        if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left && platformStart_) {
            platformButton(false);
            return;
        }
    }
    // Build mode's sculpt brush tool takes the left button on the lot in the same way.
    if (lotLife_ && buyTool_ == app::LotUi::Tool::Sculpt && lotUi_.mode() == app::LotUi::Mode::Build) {
        if (!screen_.over(ix, iy) || sculptHeld_) {
            sculptScreenMouse_ = std::array<float, 2>{x, y};
        } else {
            sculptScreenMouse_.reset();
        }
        if (leftDown && !screen_.over(ix, iy)) {
            sculptButton(true);
            return;
        }
        if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left && sculptHeld_) {
            sculptButton(false);
            return;
        }
    }
    // Build mode's level terrain tool takes the left button on the lot in the same way.
    if (lotLife_ && buyTool_ == app::LotUi::Tool::Level && lotUi_.mode() == app::LotUi::Mode::Build) {
        if (!screen_.over(ix, iy) || levelStart_) {
            levelScreenMouse_ = std::array<float, 2>{x, y};
        } else {
            levelScreenMouse_.reset();
        }
        if (leftDown && !screen_.over(ix, iy)) {
            levelButton(true);
            return;
        }
        if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left && levelStart_) {
            levelButton(false);
            return;
        }
    }
    // Build mode's floor tool takes the left button on the lot in the same way.
    if (lotLife_ && buyTool_ == app::LotUi::Tool::Floor && lotUi_.mode() == app::LotUi::Mode::Build) {
        if (!screen_.over(ix, iy) || floorStart_) {
            floorMouse_ = std::array<float, 2>{x, y};
        } else {
            floorMouse_.reset();
        }
        if (leftDown && !screen_.over(ix, iy)) {
            floorButton(true);
            return;
        }
        if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left && floorStart_) {
            floorButton(false);
            return;
        }
    }
    if (lotLife_ && leftDown && lotUi_.handMode() && !screen_.over(ix, iy) && buyHand_.carrying()) {
        buyDragFrom_ = std::array<float, 2>{x, y};
        return;
    }
    // The Design tool: a press notes the designable object under the mouse, when the household can
    // pay for the change, and letting go over that same object opens its dialog there.
    if (lotLife_ && buyTool_ == app::LotUi::Tool::Design && lotUi_.buyOrBuild() && !screen_.over(ix, iy) && e.button == pf::MouseButton::Left &&
        e.type != pf::Event::Type::MouseMotion) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
        const auto hit = lotPicker_.pick(lot_, lotVisible_, orbit_.camera().eye, ray, &lotPose_);
        const std::uint32_t object = hit && lotLife_->designable(hit->object) ? hit->object : 0;
        if (leftDown) {
            // An object that can't be recoloured, or one the household can't pay to recolour, says
            // so in a balloon pointing where the mouse's ray hit it. A press on nothing keeps the
            // last one.
            designPressed_ = object != 0 && lotLife_->canPay(kDesignCost) ? object : 0;
            if (hit && designPressed_ == 0) {
                constexpr std::uint32_t kUiText = 0x7FA7DC7C, kNotDesignable = 0x008D0010, kNoFunds = 0x008D000F;  // string ids, leakcheck: ok
                const auto& eye = orbit_.camera().eye;
                showWorldTip(screen_.data().text(kUiText, object != 0 ? kNoFunds : kNotDesignable),
                             {eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance, eye[2] + ray[2] * hit->distance});
            }
        } else if (object != 0 && object == designPressed_ && lotUi_.openDesign(*lotLife_, object, ix, iy, kDesignCost)) {
            designObject_ = object;
            lotLife_->designKeep(object);
            lotLife_->setDesignHovered(0);
            cursors_.show(app::Cursors::kArrow);
        }
        return;
    }
    // The eyedropper and the sledgehammer act as the left button is let go, on what is under the mouse then.
    if (lotLife_ && (buyTool_ == app::LotUi::Tool::Eyedropper || buyTool_ == app::LotUi::Tool::Sledgehammer) &&
        lotUi_.buyOrBuild() && !screen_.over(ix, iy) && e.button == pf::MouseButton::Left &&
        e.type != pf::Event::Type::MouseMotion) {
        if (!leftDown) {
            const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
            const auto& eye = orbit_.camera().eye;
            const auto hit = lotPicker_.pick(lot_, lotVisible_, eye, ray, &lotPose_);
            const std::array<float, 3> point = hit ? std::array<float, 3>{eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance,
                                                                          eye[2] + ray[2] * hit->distance}
                                                   : std::array<float, 3>{};
            const auto* covering = hit && buyTool_ == app::LotUi::Tool::Eyedropper ? eyedropCovering(*hit, point) : nullptr;
            const auto* hitObject = hit && hit->object != 0 && lotLife_ ? lotLife_->simulation().world().find(static_cast<std::int16_t>(hit->object)) : nullptr;
            const bool stairPiece = hitObject != nullptr && hitObject->staircase >= 0;
            if (hit && (hit->object == 0 || stairPiece) && buyTool_ == app::LotUi::Tool::Sledgehammer && lotUi_.mode() == app::LotUi::Mode::Build) {
                smashBuilt(*hit, point);
                smashLit_.reset();
            } else if (const auto fence = hit && buyTool_ == app::LotUi::Tool::Eyedropper ? fenceAt(*hit, point) : std::nullopt) {
                // The eyedropper's pick of a fence or arch opens Build mode's Fences on it, with the wall tool.
                showEyedropTip({}, point);
                smashLit_.reset();
                lotLife_->setDesignHovered(0);
                lotUi_.eyedropFence(fence->style);
            } else if (covering != nullptr) {
                // The eyedropper's pick of a floor tile or wall opens Build mode on that covering.
                showEyedropTip({}, point);
                smashLit_.reset();
                lotLife_->setDesignHovered(0);
                lotUi_.eyedropCovering(*covering);
            } else {
                useBuyTool(hit ? hit->object : 0);
            }
        }
        return;
    }
    // Ctrl with a catalog door or window in hand: a click deletes a door or window.
    if (lotLife_ && leftDown && lotUi_.buyOrBuild() && !screen_.over(ix, iy) && buyHand_.stashed()) {
        if (buyHovered_ != 0) {
            smashObject(buyHovered_);
        }
        return;
    }
    // In Buy and Build mode, and while live mode's inventory panel is open, a left click on the lot
    // is the hand's (see BuyHand).
    if (lotLife_ && leftDown && lotUi_.handMode() && !screen_.over(ix, iy)) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
        const auto& eye = orbit_.camera().eye;
        const auto hit = lotPicker_.pick(lot_, lotVisible_, eye, ray, &lotPose_);
        const bool lifting = !buyHand_.carrying();
        paidHand(buyHand_.click(*lotLife_, hit ? hit->object : 0));
        buyGrab_.reset();
        if (const auto base = lifting && hit && buyHand_.carrying() ? lotLife_->handScenePoint(buyHand_.carried(), lot_) : std::nullopt) {
            const std::array<float, 3> grabbed{eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance, eye[2] + ray[2] * hit->distance};
            buyGrab_ = std::array<float, 3>{grabbed[0] - (*base)[0], grabbed[1] - (*base)[1], grabbed[2] - (*base)[2]};
            const auto at = app::screenPoint(orbit_.camera(), width_, height_, *base);
            buyGrabScreen_ = {at[0] - x, at[1] - y};
            buyFloor_ = *base;
        }
        // The press that lifts an object turns it too when dragged, and then puts it down as it ends.
        if (lifting && buyHand_.carrying()) {
            buyDragFrom_ = std::array<float, 2>{x, y};
            buyDragLifted_ = true;
        }
        cursors_.show(buyHand_.carrying() ? app::Cursors::kHandHolding : app::Cursors::kArrow);
        return;
    }
    // A left click on the highlighted object opens its pie menu for the selected Sim.
    if (lotLife_ && hovered_ != 0 && leftDown && !screen_.over(ix, iy)) {
        const std::uint32_t part = lotLife_->partAt(hovered_, hoveredPoint_, lot_);
        if (auto choices = lotLife_->pieMenu(part, mouseShift_); !choices.empty()) {
            pieObject_ = part;
            pieMenu_.open(std::move(choices), ix, iy, uiWidth_, uiHeight_);
            showPieCursor();
            return;
        }
    }
    // A left click on empty floor or ground opens the menu of a destination made there.
    if (lotLife_ && hovered_ == 0 && leftDown && lotUi_.liveMode() && !screen_.over(ix, iy) && openGroundMenu(x, y)) {
        showPieCursor();
        return;
    }
    lotUi_.mouseMoved(ix, iy);
    if (e.type != pf::Event::Type::MouseMotion && e.button == pf::MouseButton::Left && lotLife_) {
        lotUi_.mouseButton(ix, iy, e.type == pf::Event::Type::MouseDown, *lotLife_);
    }
    if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Right && lotLife_) {
        if (const auto button = screen_.buttonAt(ix, iy)) {
            lotAction(lotUi_.rightClicked(*button, *lotLife_, e.ctrl));
        }
    }
    if (!screen_.over(ix, iy)) {
        app::orbitEvent(orbit_, e);
        // The sledgehammer's lit tile follows the mouse also while the button is held.
        const bool smashing = buyTool_ == app::LotUi::Tool::Sledgehammer && lotUi_.mode() == app::LotUi::Mode::Build;
        if (e.type == pf::Event::Type::MouseMotion && (!down_ || smashing) && !dragFrom_) {
            hoverAt_ = {x, y};
        }
    } else {
        cursors_.show(app::Cursors::kArrow);
    }
    if (const auto clicked = screen_.mouse(ix, iy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9)) {
        if (chooserOpen()) {
            menuClicked(*clicked, screen_.id(*clicked));
        } else {
            lotAction(lotUi_.clicked(*clicked));
        }
    }
}

// The neighborhood's Day/Night Toggle: the other lighting state's terrain light map, object light
// and imposter colour. The game saves the choice with the neighborhood. Saving isn't done yet.
void Game::toggleNight() {
    auto& times = hood_.times;
    if (!times.night) {
        return;
    }
    times.atNight = !times.atNight;
    ts2::diag::step(times.atNight ? "neighborhood: night" : "neighborhood: day");
    const auto& now = times.now();
    if (auto& terrain = hood_.scene.terrain; terrain && terrain->columns > 1 && terrain->rows > 1) {
        terrain->lightMap = ts2::scene::neighborhoodLightMap(terrain->columns, terrain->rows, terrain->heights, terrain->normals,
                                                             terrain->tileSize, now.terrain);
        renderer_.setTerrainLightMap(terrain->lightMap);
        if (terrain->poolStyleSea) {
            terrain->seaLight = app::seaLight(times);
            renderer_.setSeaLight(terrain->seaLight);
        }
    }
    renderer_.setObjectLighting(now.objects);
    renderer_.setImposterLight(now.imposters);
    if (!now.sky.empty()) {
        renderer_.setNeighborhoodSky(now.sky);
    }
    updateHoodEffectState();
}

// The lot or neighborhood puck's camera buttons turn and zoom while held. Sims 1 Style swaps the
// arrows, as it does comma and period.
void Game::puckCamera() {
    int turn = 0;
    if (inLot_) {
        using Button = app::LotUi::CameraButton;
        const Button held = lotUi_.heldCameraButton();
        turn = held == Button::RotateLeft ? -1 : held == Button::RotateRight ? 1 : 0;
        orbit_.puckZoom = held == Button::ZoomIn ? -1 : held == Button::ZoomOut ? 1 : 0;
        playPuckSounds(held == Button::ZoomIn, held == Button::ZoomOut, turn != 0);
    } else {
        using Button = app::NeighborhoodUi::CameraButton;
        const Button held = hoodUi_.heldCameraButton();
        turn = held == Button::RotateLeft ? -1 : held == Button::RotateRight ? 1 : 0;
        orbit_.puckZoom = held == Button::ZoomIn ? -1 : held == Button::ZoomOut ? 1 : 0;
        playPuckSounds(held == Button::ZoomIn, held == Button::ZoomOut, turn != 0);
    }
    orbit_.puckTurn = sims1Turn_ ? -turn : turn;
}

void Game::moveWorldTip(std::uint64_t now) {
    // A tip shown during this frame is newer than `now`.
    constexpr std::uint64_t kTimeoutNs = 3'000'000'000;
    if (worldTipShown_ && (freeCam_ || (now > *worldTipShown_ && now - *worldTipShown_ >= kTimeoutNs))) {
        hideWorldTip();
    }
    if (worldTipShown_) {
        if (const auto at = screenPixel(orbit_.camera(), width_, height_, worldTipPoint_)) {
            const auto [tipX, tipY] = toUi(static_cast<float>((*at)[0]), static_cast<float>((*at)[1]));
            screen_.moveWorldTip(tipX, tipY);
        } else {
            hideWorldTip();
        }
    }
}

// A frame of the lot: the camera, the object under the mouse, the Sims and what they changed.
void Game::updateLot(std::uint64_t now) {
    const float dt = std::min(0.1f, static_cast<float>(now - lastFrame_) / 1e9f);
    if (freeCam_) {
        freeCameraLook();
        // The game's free camera samples its corners half a tile out, at half their height.
        freeCam_->run(
            dt,
            [&](float x, float y, std::array<float, 4>& corners, unsigned& counter) {
                return cameraHeight_.groundBelow(lot_, lotVisible_, lotPlace_, x, y, corners, counter, 0.5f, 0.5f);
            },
            keepNearLot(freeCam_->constraintWidth()));
        lotView_.view.facing = freeCam_->facing();
    } else {
        puckCamera();
        orbit_.keysTaken = cheatConsole_.takesKeys();
        orbit_.cameraHeld = dialogOpen();
        orbit_.gamePixel = pf::firstWindowDisplayScale();
        app::orbitStep(orbit_, dt, width_, height_, [&] { cameraHeight_.apply(orbit_, lot_, lotVisible_, lotPlace_, lotView_.view.level); });
        lotView_.view.facing = orbit_.facing();
    }
    lotUi_.showTracked(orbit_.subject ? trackedSim_ : 0);
    {
        const auto eye = viewCamera().eye;
        float at[3] = {eye[0], eye[1], eye[2]};
        lotPlace_.rigidInverse().apply(at, true);
        lotView_.view.eyeHeight = at[2];
        lotView_.view.eye = std::array<float, 2>{eye[0], eye[1]};  // the placed lot's walls are in the neighborhood's frame
        fadeProps({at[0], at[1], at[2]});
    }
    lotView_.view.buildGrid = lotUi_.handMode();
    const auto shown = lotShown();
    lotVisible_ = shown;
    renderer_.show(shown);
    lotUi_.showWallMode(lotView_.wallMode());
    lotUi_.showStoreyLimits(lotView_.canGoUp(), lotView_.canGoDown());
    lotUi_.showCeilings(lotView_.view.ceilings);
    // The game reads testingCheatsEnabled each time it checks a line, so a change shows at once.
    if (lotLife_) {
        lotLife_->setTestingCheats(cheats_.testingCheats());
    }
    // Buy and Build mode's hand follows the mouse and notes an object it could lift under it (objects
    // don't light up as in live mode). Leaving the mode, or going from one to the other, puts down
    // what it holds where it stands, or back where it was lifted from when it can't stand there.
    // Undo and redo keep their history through Buy, Build and Options, and Live mode drops it.
    // Opening Options lets go of what the hand holds as Esc does.
    const bool handMode = lotUi_.handMode() && lotUi_.mode() == handMode_;
    handMode_ = lotUi_.mode();
    if (!buyHand_.carrying() || buyHand_.buying()) {
        buyGrab_.reset();
    }
    // The game reads the modifier keys only while no mouse button is held.
    if (handMode && lotLife_ && !buyDragFrom_) {
        buyHand_.stash(*lotLife_, ts2::platform::ctrlHeld());
    }
    // The lit tile stays between mouse moves while a tool that lights one is in use.
    const bool lighting = (buyTool_ == app::LotUi::Tool::Sledgehammer && lotUi_.mode() == app::LotUi::Mode::Build) ||
                          buyTool_ == app::LotUi::Tool::Eyedropper;
    if (!handMode || !lighting || buyHand_.carrying() || buyHand_.stashed() || freeCam_) {
        smashLit_.reset();
        railLit_.reset();
    }
    if (!handMode) {
        buyHovered_ = 0;
        buyTool_ = app::LotUi::Tool::Hand;
        buyDragFrom_.reset();
        buyDragCursor_.reset();
        buyDragLifted_ = false;
        settleHand(!lotUi_.liveMode(), lotUi_.mode() == app::LotUi::Mode::Options);
        if (lotLife_) {
            lotLife_->inventoryCommit();
        }
    } else if (hoverAt_ && lotLife_ && !freeCam_) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, (*hoverAt_)[0], (*hoverAt_)[1]);
        const auto& eye = orbit_.camera().eye;
        buyHovered_ = 0;
        if (buyHand_.stashed()) {
            const auto hit = lotPicker_.pick(lot_, shown, eye, ray, &lotPose_);
            const auto sale = hit ? lotLife_->handSale(hit->object) : std::nullopt;
            buyHovered_ = sale && lotLife_->isDoorOrWindow(sale->guid) ? hit->object : 0;
        } else if (buyHand_.carrying()) {
            // The floor point is under the held object's origin, as far from the mouse as it was when
            // lifted, and that distance follows the camera's view of the floor point.
            const auto under = buyGrab_ ? screenRay(orbit_.camera(), width_, height_, (*hoverAt_)[0] + buyGrabScreen_[0], (*hoverAt_)[1] + buyGrabScreen_[1])
                                        : ray;
            // A drag turn keeps the held object where it is.
            if (const auto at = buyDragFrom_ ? std::nullopt : app::BuyHand::floorPoint(lot_, shown, lotPicker_, eye, under, lot_.groundLevel)) {
                buyHand_.moved(*lotLife_, *at);
                buyFloor_ = at->point;
                if (buyGrab_) {
                    const auto& g = *buyGrab_;
                    const auto base = app::screenPoint(orbit_.camera(), width_, height_, at->point);
                    const auto grabbed = app::screenPoint(orbit_.camera(), width_, height_, {at->point[0] + g[0], at->point[1] + g[1], at->point[2] + g[2]});
                    buyGrabScreen_ = {base[0] - grabbed[0], base[1] - grabbed[1]};
                }
            }
        } else if (buyTool_ == app::LotUi::Tool::Wall || buyTool_ == app::LotUi::Tool::Floor || buyTool_ == app::LotUi::Tool::WallPaint ||
                   buyTool_ == app::LotUi::Tool::Stairs || buyTool_ == app::LotUi::Tool::Platform || buyTool_ == app::LotUi::Tool::Level ||
                   buyTool_ == app::LotUi::Tool::Sculpt) {
            lotLife_->setDesignHovered(0);
        } else if (buyTool_ != app::LotUi::Tool::Hand) {
            // The Design tool, the eyedropper and the sledgehammer light the object under the mouse
            // they would take.
            const auto hit = lotPicker_.pick(lot_, shown, eye, ray, &lotPose_);
            const std::uint32_t object = hit ? hit->object : 0;
            // A staircase piece (OBJD type 11 or 12) is left to the stairs tool by the plain test, but
            // the eyedropper and sledgehammer still light it, as they take its staircase.
            constexpr int kStairTypes[] = {11, 12};
            const auto* piece = object != 0 ? lotLife_->simulation().world().find(static_cast<std::int16_t>(object)) : nullptr;
            const bool stairPiece = piece != nullptr && buyTool_ != app::LotUi::Tool::Design &&
                                    std::find(std::begin(kStairTypes), std::end(kStairTypes), piece->definition.field(ts2::objd::field::kType)) != std::end(kStairTypes);
            const bool takes = object != 0 && (buyTool_ == app::LotUi::Tool::Design
                                                   ? lotLife_->designable(object)
                                                   : stairPiece || lotLife_->toolTakes(object, buyTool_ == app::LotUi::Tool::Sledgehammer));
            lotLife_->setDesignHovered(takes ? object : 0);
            smashLit_.reset();
            const std::array<float, 3> point = hit ? std::array<float, 3>{eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance,
                                                                          eye[2] + ray[2] * hit->distance}
                                                   : std::array<float, 3>{};
            if (hit && object == 0 && buyTool_ == app::LotUi::Tool::Sledgehammer && lotUi_.mode() == app::LotUi::Mode::Build) {
                smashLit_ = smashHighlight(*hit, point);
            }
            // Both tools light a fence's rail they would take as they light an object, an arch's pieces not.
            railLit_.reset();
            if (hit && object == 0 && lighting) {
                if (const auto fence = fenceAt(*hit, point); fence && !assets_.get()->buildScripts().fenceArches.contains(fence->style)) {
                    railLit_ = hit->instance;
                }
            }
            // The eyedropper lights a floor tile it would take, and names the floor or object in a tip.
            std::string tip;
            if (buyTool_ == app::LotUi::Tool::Eyedropper && hit) {
                if (stairPiece) {
                    tip = lotLife_->objectName(piece->definition.guid());
                } else if (takes) {
                    const auto guid = lotLife_->eyedropGuid(object);
                    tip = guid ? lotLife_->objectName(*guid) : std::string{};
                } else if (const auto fence = fenceAt(*hit, point)) {
                    tip = lotUi_.fenceName(fence->style);
                } else if (const auto* covering = eyedropCovering(*hit, point)) {
                    smashLit_ = smashHighlight(*hit, point);
                    tip = covering->name;
                }
            }
            showEyedropTip(tip, point);
        } else if (const auto hit = lotPicker_.pick(lot_, shown, eye, ray, &lotPose_); hit && lotLife_->handLiftable(hit->object)) {
            buyHovered_ = hit->object;
        }
    }
    if (buyTool_ != app::LotUi::Tool::Eyedropper || !lotUi_.buyOrBuild()) {
        showEyedropTip({}, {});
    }
    renderer_.setTileHighlight(smashLit_);
    lightRail(railLit_);
    // Build mode's wall tool: its corner and marker under the mouse, and the drag's price and size.
    std::optional<std::array<float, 3>> wallRay;
    if (wallMouse_ && buyTool_ == app::LotUi::Tool::Wall) {
        wallRay = screenRay(orbit_.camera(), width_, height_, (*wallMouse_)[0], (*wallMouse_)[1]);
    }
    updateWallTool(shown, wallRay);
    std::optional<std::array<float, 3>> floorRay;
    if (floorMouse_ && buyTool_ == app::LotUi::Tool::Floor) {
        floorRay = screenRay(orbit_.camera(), width_, height_, (*floorMouse_)[0], (*floorMouse_)[1]);
    }
    updateFloorTool(shown, floorRay);
    std::optional<std::array<float, 3>> paintRay;
    if (paintMouse_ && buyTool_ == app::LotUi::Tool::WallPaint) {
        paintRay = screenRay(orbit_.camera(), width_, height_, (*paintMouse_)[0], (*paintMouse_)[1]);
    }
    updatePaintTool(paintRay);
    std::optional<std::array<float, 3>> stairsRay;
    if (stairsMouse_ && buyTool_ == app::LotUi::Tool::Stairs) {
        stairsRay = screenRay(orbit_.camera(), width_, height_, (*stairsMouse_)[0], (*stairsMouse_)[1]);
    }
    updateStairsTool(stairsRay);
    std::optional<std::array<float, 3>> platformRay;
    if (platformMouse_ && buyTool_ == app::LotUi::Tool::Platform) {
        platformRay = screenRay(orbit_.camera(), width_, height_, (*platformMouse_)[0], (*platformMouse_)[1]);
    }
    updatePlatformTool(shown, platformRay);
    std::optional<std::array<float, 3>> levelRay;
    if (levelScreenMouse_ && buyTool_ == app::LotUi::Tool::Level) {
        levelRay = screenRay(orbit_.camera(), width_, height_, (*levelScreenMouse_)[0], (*levelScreenMouse_)[1]);
    }
    updateLevelTool(shown, levelRay);
    std::optional<std::array<float, 3>> sculptRay;
    if (sculptScreenMouse_ && buyTool_ == app::LotUi::Tool::Sculpt) {
        sculptRay = screenRay(orbit_.camera(), width_, height_, (*sculptScreenMouse_)[0], (*sculptScreenMouse_)[1]);
    }
    updateSculptTool(shown, sculptRay);
    // Outside live mode (options, Buy and Build) and in its inventory panel nothing on the lot is
    // hovered or clicked and the cursor is the arrow or the hand's. Only the camera moves.
    if (!lotUi_.liveMode() || lotUi_.inventoryHand()) {
        hovered_ = 0;
        hoveredSim_ = false;
        // Buy mode's hand: open over an object it could lift, closed while it holds one.
        liveCursor_ = buyDragCursor_          ? *buyDragCursor_
                      : buyTool_ != app::LotUi::Tool::Hand ? buyToolCursor()
                      : buyHand_.stashed()  ? (buyHovered_ != 0 ? app::Cursors::kDelete : app::Cursors::kArrow)
                      : buyHand_.carrying() ? app::Cursors::kHandHolding
                      : buyHovered_ != 0   ? app::Cursors::kHandOpen
                                           : app::Cursors::kArrow;
        if (hoverAt_) {
            cursors_.show(liveCursor_);
            hoverAt_.reset();
        }
        if (spotTipObject_ != 0) {
            spotTipObject_ = 0;
            screen_.setSpotTip({});
            spotTipShown_.reset();
        }
    }
    // The game looks for the object under the mouse as it moves with no button held.
    if (hoverAt_ && lotLife_ && !freeCam_) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, (*hoverAt_)[0], (*hoverAt_)[1]);
        const auto hit = lotPicker_.pick(lot_, shown, orbit_.camera().eye, ray, &lotPose_);
        const std::uint32_t object = hit ? hit->object : 0;
        hovered_ = lotLife_->hoverable(object, mouseShift_) ? object : 0;
        if (hit) {
            const auto& eye = orbit_.camera().eye;
            hoveredPoint_ = {eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance, eye[2] + ray[2] * hit->distance};
        }
        hoveredSim_ = hovered_ != 0 && lotLife_->isSim(hovered_);
        liveCursor_ = liveCursor(hit ? &lot_.instances[hit->instance] : nullptr, hovered_ != 0, hoveredSim_);
        cursors_.show(liveCursor_);
        // A Sim the mouse comes to shows its name at once, pointing at where the ray hit it. Moving
        // over the same Sim changes nothing, and the tip goes when the mouse leaves it.
        if (object != spotTipObject_) {
            spotTipObject_ = object;
            spotTipPoint_ = hoveredPoint_;
            const bool sim = object != 0 && lotLife_->isSim(object);
            screen_.setSpotTip(sim ? lotUi_.fullName(*lotLife_, static_cast<std::int16_t>(object)) : std::string());
            spotTipShown_ = sim ? std::optional(now) : std::nullopt;
        }
        hoverAt_.reset();
    }
    // It hides 3 s after it showed, and shows again only once the mouse has been on something else.
    constexpr std::uint64_t kSpotTipTimeoutNs = 3'000'000'000;
    if (spotTipShown_ && (freeCam_ || now - *spotTipShown_ >= kSpotTipTimeoutNs)) {
        screen_.setSpotTip({});
        spotTipShown_.reset();
    }
    moveWorldTip(now);
    // It points at the same spot of the scene however the camera moves.
    if (spotTipShown_) {
        const auto at = screenPixel(orbit_.camera(), width_, height_, spotTipPoint_);
        if (at) {
            const auto [tipX, tipY] = toUi(static_cast<float>((*at)[0]), static_cast<float>((*at)[1]));
            screen_.moveSpotTip(tipX, tipY);
        } else {
            screen_.setSpotTip({});
            spotTipShown_.reset();
        }
    }
    renderer_.setHighlight(hoveredSim_ ? 0 : hovered_, ts2::scene::hoverAmbient(static_cast<double>(now) / 1e9));
    const bool shooting = !options_.shot.empty();
    if (!lotLife_ && (!stepTaken_ || shooting)) {
        startLotLife();
    }
    // Drawn once the lot's textures are on the GPU, as reading a picture back waits for them.
    if (lotLife_ && !householdShown_ && ((!stepTaken_ && renderer_.uploaded()) || shooting)) {
        drawHousehold(now);
    }
    // A Sim born or made selectable during play gets its portrait.
    if (lotLife_ && householdShown_ && lotLife_->selectableSims() != householdDrawn_) {
        drawHousehold(now);
    }
    if (lotLife_ && householdShown_ && portraitRedraw_) {
        redrawPortrait(now);
    }
    if (lotLife_ && householdShown_ && !portraitRedraw_) {
        portraitRedraw_ = lotLife_->takeAgedSim();
    }
    if (lotLife_ && householdShown_ && !lotUi_.portraitsWanted().empty()) {
        drawNeighborPortrait(now);
    }
    if (lotLife_) {
        lotLife_->markOnScreen(simsInView(lot_, viewCamera(), width_, height_));
        lotLife_->setCamera(viewCamera().eye);
        lotLife_->simulation().setLiveTool(lotUi_.mode() == app::LotUi::Mode::Live);
        lotLife_->update(std::min(100.0, static_cast<double>(now - lastFrame_) / 1e6), lot_);
        // A door or window the hand holds over a wall cuts it already, and its cut goes once let go of.
        const bool carrying = buyHand_.carrying();
        const bool letGo = std::exchange(carriedLastFrame_, carrying) && !carrying;
        const bool objectsChanged = std::exchange(recutPending_, false);
        if (objectsChanged || carrying || letGo) {
            recutWalls();
        }
        if (objectsChanged) {
            checkColumns();
        }
        lotRan_ = lotRan_ || !lotLife_->paused();
        if (lotDaylight_) {
            lotDaylight_->update(static_cast<double>(now - lastFrame_) / 1e9, lotLife_->simulation().globals(), *assets_.get(), lot_, renderer_,
                                 *lotLife_);
        }
        if (lotUi_.takeColourPicked() && buyHand_.buying()) {
            buyHand_.recolour(*lotLife_, lotUi_.boughtColours());
        }
        // An inventory item or an aspiration reward picked in the inventory panel goes into the hand,
        // made out of the world, and what the hand held is let go of as the hand button does. A reward
        // let go of before it is put down is deleted.
        if (const auto picked = lotUi_.takeRewardPicked(); picked && lotUi_.inventoryHand() && picked->from == app::RewardsPanel::From::Career) {
            // A career reward goes to the hand as a catalog item, made as it is bought.
            buyHand_.buyCareer(*lotLife_, picked->guid, lotLife_->selected());
            cursors_.show(buyHand_.carrying() ? app::Cursors::kHandHolding : app::Cursors::kArrow);
        } else if (picked && lotUi_.inventoryHand()) {
            const bool fromInventory = picked->from == app::RewardsPanel::From::Inventory;
            const auto made = fromInventory ? lotLife_->inventoryTake(lotLife_->selected(), picked->guid) : lotLife_->handCreate(picked->guid);
            if (made) {
                buyHand_.takeOut(*lotLife_, *made, !fromInventory, lotLife_->selected());
                cursors_.show(app::Cursors::kHandHolding);
                // A single item or a reward opens its popup. A stack opens the count popup, which isn't
                // done yet.
                if (picked->count < 2) {
                    lotUi_.showInventoryItem(*lotLife_, *made, picked->slot);
                }
            }
        }
        // The inventory panel's hand button gives back the empty hand: what the hand holds is put back
        // or dropped as with Escape.
        if (lotUi_.takeInventoryHandClicked() && buyHand_.carrying() && lotUi_.inventoryHand()) {
            buyHand_.cancel(*lotLife_);
            cursors_.show(app::Cursors::kArrow);
        }
        if (lotUi_.takeLifetimeTreeClicked()) {
            openLifetimeBenefits();
        }
        if (lotUi_.takeFamilyTreeClicked()) {
            openFamilyTree();
        }
        lifetimeBenefits_.tick();
        secondaryAspiration_.tick(screen_);
        familyTree_.tick(screen_);
        // The inventory list's Delete button does what the Delete key does.
        if (lotUi_.takeInventoryDeleteClicked() && buyHand_.carrying() && lotUi_.inventoryHand()) {
            deleteInInventoryHand();
        }
        lotUi_.setInventoryHolding(buyHand_.takingOut() || buyHand_.givingCareer());
        // The panel's undo and redo arrows share Buy mode's history.
        if (const auto history = lotUi_.takeInventoryHistoryClicked()) {
            undoHand(*history);
        }
        lotUi_.setInventoryHistory(buyHand_.canUndo(), buyHand_.canRedo());
        // The inventory tab offers to take an object the hand lifted from the lot when the Sim may put it
        // away. A click on the offer, or I, puts it in.
        if (lotUi_.inventoryHand() && lotUi_.rewardsInventoryTab()) {
            const std::uint32_t held = buyHand_.carrying() && !buyHand_.takingOut() && !buyHand_.buying() ? buyHand_.carried() : 0;
            if (held != inventoryOffer_) {
                inventoryOffer_ = held;
                const auto sale = held != 0 ? lotLife_->handSale(held) : std::nullopt;
                if (sale && lotLife_->inventoryAccepts(lotLife_->selected(), held)) {
                    lotUi_.offerToInventory(*lotLife_, sale->guid);
                } else {
                    lotUi_.withdrawInventoryOffer();
                }
            }
            const bool clicked = lotUi_.takeInventoryOfferClicked();
            if (held != 0 && lotUi_.inventoryOffered() && (clicked || inventoryKey_)) {
                if (const std::uint32_t away = buyHand_.putAway(*lotLife_); away != 0 && lotLife_->inventoryPutIn(lotLife_->selected(), away)) {
                    recutPending_ = true;
                }
                lotUi_.withdrawInventoryOffer();
                inventoryOffer_ = 0;
                cursors_.show(app::Cursors::kArrow);
            }
        } else {
            inventoryOffer_ = 0;
        }
        inventoryKey_ = false;
        // An item the household can't afford stays in the catalog.
        if (const auto bought = lotUi_.takeBought(); bought && (lotUi_.mode() == app::LotUi::Mode::Buy || lotUi_.mode() == app::LotUi::Mode::Build) &&
                                                       lotLife_->handAffords(*bought)) {
            buyHand_.buy(*lotLife_, *bought, lotUi_.boughtColours());
            buyTool_ = app::LotUi::Tool::Hand;
            cursors_.show(buyHand_.carrying() ? app::Cursors::kHandHolding : app::Cursors::kArrow);
        }
        // A catalog item being bought keeps the catalog shown: the held object's panel is for lifted objects.
        lotUi_.setHeld(buyHand_.buying() ? 0 : buyHand_.carried());
        lotUi_.setBuying(buyHand_.buying());
        buyHand_.setInBuild(lotUi_.mode() == app::LotUi::Mode::Build);
        // Build mode's wall tool category, its Walls & Rooms button or a wall tool entry of its catalog
        // picks the wall tool, and leaving the category puts the hand back.
        const bool wallEntryClicked = lotUi_.takeWallToolClicked();
        if (lotUi_.takeWallPicked() || wallEntryClicked) {
            pickBuyTool(app::LotUi::Tool::Wall);
        } else if (buyTool_ == app::LotUi::Tool::Wall && !lotUi_.wallCategoryOpen()) {
            buyTool_ = app::LotUi::Tool::Hand;
        }
        // A floor clicked in the Flooring catalog picks the floor tool, and leaving the category puts the
        // hand back.
        if (lotUi_.takeFloorPicked()) {
            pickBuyTool(app::LotUi::Tool::Floor);
        } else if (buyTool_ == app::LotUi::Tool::Floor && !lotUi_.floorCategoryOpen()) {
            buyTool_ = app::LotUi::Tool::Hand;
        }
        // A covering clicked in the Wall Coverings catalog picks the wall paint tool in the same way.
        if (lotUi_.takeWallCoveringPicked()) {
            pickBuyTool(app::LotUi::Tool::WallPaint);
        } else if (buyTool_ == app::LotUi::Tool::WallPaint && !lotUi_.wallCoveringCategoryOpen()) {
            buyTool_ = app::LotUi::Tool::Hand;
        }
        // A staircase clicked in the Stairs category's list picks the stairs tool in the same way.
        if (lotUi_.takeStaircasePicked()) {
            pickBuyTool(app::LotUi::Tool::Stairs);
            stairsMouseMoved_ = true;
        } else if (buyTool_ == app::LotUi::Tool::Stairs && !lotUi_.staircaseListOpen()) {
            buyTool_ = app::LotUi::Tool::Hand;
        }
        // A kind picked in the Foundations & Decks category picks the platform tool in the same way.
        if (lotUi_.takePlatformPicked()) {
            pickBuyTool(app::LotUi::Tool::Platform);
        } else if (buyTool_ == app::LotUi::Tool::Platform && !lotUi_.platformCategoryOpen()) {
            buyTool_ = app::LotUi::Tool::Hand;
        }
        // A tool picked in Elevation picks the level terrain tool or the sculpt brush tool in the same way.
        if (lotUi_.takeElevationPicked()) {
            const auto choice = lotUi_.elevationChoice();
            pickBuyTool(choice && choice->brush ? app::LotUi::Tool::Sculpt : app::LotUi::Tool::Level);
            sculptPicked_ = true;
        } else if ((buyTool_ == app::LotUi::Tool::Level || buyTool_ == app::LotUi::Tool::Sculpt) && !lotUi_.elevationOpen()) {
            buyTool_ = app::LotUi::Tool::Hand;
        }
        lotUi_.setTool(buyTool_);
        // Leaving Buy or Build mode sets the time of day from the hour again, undoing the day/night button.
        const bool buyOrBuild = lotUi_.mode() == app::LotUi::Mode::Buy || lotUi_.mode() == app::LotUi::Mode::Build;
        if (wasBuyOrBuild_ && !buyOrBuild) {
            ts2::sim::updateTimeOfDay(lotLife_->simulation().globals());
        }
        wasBuyOrBuild_ = buyOrBuild;
        // Live mode shows the Live camera, and Buy and Build bring their view back. Options leaves it.
        const bool liveMode = lotUi_.mode() == app::LotUi::Mode::Live;
        if (liveMode && !wasLiveMode_) {
            setLotCamera(LotCamera::Live);
        } else if (buyOrBuild && lotCamera_ != buyCamera_) {
            setLotCamera(buyCamera_);
        }
        wasLiveMode_ = liveMode;
        lotUi_.setViews(lotCamera_ == LotCamera::TopDown, lotCamera_ == LotCamera::Ceiling);
        if (buyTool_ == app::LotUi::Tool::Hand) {
            lotLife_->setDesignHovered(0);
        }
        lotUi_.setHistory(buyHand_.canUndo(), buyHand_.canRedo());
        moneyText_.update(screen_, static_cast<double>(now - lastFrame_) / 1e9);
        lotUi_.showLife(*lotLife_);
        // One catalog picture the game would draw itself is drawn each frame.
        if (const auto asked = lotUi_.pictureToDraw()) {
            auto colours = asked->also;
            colours.insert(colours.begin(), {asked->material, asked->subset});
            lotUi_.setDrawnPicture(*asked, asked->guid != 0 ? drawObjectPicture(asked->guid, asked->named) : drawColourPicture(asked->model, colours));
        }
        lotUi_.showNotifications(*lotLife_, static_cast<double>(now - lastFrame_) / 1e9);
        updateBabyNames();
        updatePhoneBook();
        updateTypePicker();
        updateDestination();
        updateChangeAppearance();
        updatePlanOutfit();
        updateMessage();
        updateExitLot();
        updateTravel();
        updateObjectErrors();
        followSimStorey();
    }
    app::animateActors(lot_, lotLife_ ? lotLife_->seconds() : static_cast<double>(now - lotShown_) / 1e9, renderer_, lotPose_);
    updateLotEffects(dt);
    if (!lotLife_ || !lotLife_->paused()) {
        lotRealSeconds_ += std::min(0.1, static_cast<double>(now - lastFrame_) / 1e9);
    }
    renderer_.setTime(static_cast<float>(lotRealSeconds_));
    if (lotLife_) {
        sendLotChanges();
        updateTvStations();
    }
}

// The Sims come to life once their simulation is built.
void Game::startLotLife() {
    if (auto loaded = finished(lotSimBuilding_, "lot's simulation"); loaded && loaded->sim) {
        stepTaken_ = true;
        lotLife_ = std::make_unique<app::LotLife>(std::move(*loaded), *assets_.get(), lotRouteModels_);
        lotLife_->loadSimsInBackground(install_);
        // As the game's simulator starts, Free Will takes the lot's own saved choice.
        lotUi_.setFreeWill(lotLife_->simulation().globals()[ts2::sim::global::kFreeWill] != 0);
        lotLife_->simulation().world().setAsksNames(true);
        lotLife_->simulation().world().setAsksPhoneBook(true);
        lotLife_->simulation().world().setAsksTypePicker(true);
        lotLife_->simulation().world().setAsksDestination(true);
        lotLife_->simulation().world().setAsksChangeAppearance(true);
        lotLife_->simulation().world().setAsksPlanOutfit(true);
        lotLife_->simulation().world().setAsksMessages(true);
        lotLife_->simulation().setTextTables([this](std::uint32_t group, std::uint16_t instance) { return data_.texts(group, instance); });
        lotLife_->simulation().setPostTransTest([this](const std::string& model) { return modelHasPostTrans(model); });
        lotLife_->simulation().setFenceKinds([this](std::uint32_t style) -> std::optional<ts2::sim::LotSimulation::FenceKind> {
            const auto* fence = assets_.get()->fence(style);
            if (fence == nullptr) {
                return std::nullopt;
            }
            return ts2::sim::LotSimulation::FenceKind{fenceHeight(style, *fence), fence->greenhouse};
        });
        lotLife_->simulation().world().setDeclinesGameTips(options_.noGameTips);
        lotLife_->simulation().world().setGameWideInventory(gameWide_->inventory());
        lotLife_->simulation().world().setBabyFirstNames(data_.text(kLiveText, kBabyBoyText), data_.text(kLiveText, kBabyGirlText));
        std::map<std::uint16_t, std::vector<std::string>> nameTables;
        for (const std::uint16_t table : kNameTables) {
            nameTables[table] = data_.texts(kLiveText, table);
        }
        lotLife_->simulation().world().setNameTables(std::move(nameTables));
        std::map<std::uint16_t, ts2::sim::World::LanguageLists> languageTables;
        for (const std::uint16_t table : kNameTables) {
            languageTables[table] = data_.languageTexts(kLiveText, table);
        }
        lotLife_->simulation().world().setLanguageNameTables(std::move(languageTables));
        ensureAudio();
        lotLife_->simulation().world().setSoundEvents([this](const ts2::sim::SoundEvent& event) { onSoundEvent(event); });
        lotLife_->simulation().world().setCustomStationNames([this] {
            return audio_ ? audio_->customStationNames() : std::vector<std::string>{};
        });
        lotLife_->simulation().world().setSoundStopAll([this](std::int16_t object) {
            if (audio_) {
                audio_->stopObject(object);
            }
        });
        lotLife_->simulation().world().setAnimationSound([this](std::int16_t object, const std::string& name) { onAnimationSound(object, name); });
        startTvStations();
        lotLife_->traceIn(lot_, lotPose_, lotVisible_);
        startLotEffects();
        if (createSim_) {
            startCreateSim();
            return;
        }
        // As the game, a lot a household has just moved into, or one placed from the lots bin, is saved
        // with the neighborhood at once, before its first tick. The move-in or the placed lot's import
        // then holds even if the lot is left without a save.
        if (lotLife_->simulation().savesAfterLoad()) {
            if (const std::string why = saveLot(); !why.empty()) {
                ts2::diag::error("the lot could not be saved as it opened: " + why);
            }
        }
        // A lot opens paused, as in the game, after the game's 10 ticks of loading. Sims start
        // their main loop in them (Sims without turn-ons get theirs there). The ticks need the
        // scene traced in, for the scripts' ray tests and the Sims' sizes.
        // Live mode's tool turns on before them, as the lot's first tick runs after it in the game.
        lotLife_->simulation().setLiveTool(lotUi_.mode() == app::LotUi::Mode::Live);
        constexpr int kLoadTicks = 10;
        for (int i = 0; i < kLoadTicks; ++i) {
            lotLife_->simulation().tick();
        }
        // A lot a household has just moved into keeps running, as the game's move-in step unpauses
        // it. The lot's scripts then make the family's Sims and select one.
        const bool movedIn = lotLife_->simulation().movedIn();
        lotLife_->setPaused(!options_.unpaused && !movedIn);
        if (options_.speed) {
            lotLife_->setSpeed(*options_.speed);
        }
        // With no Sim selected, a lot for sale among them, the lot starts in Buy mode.
        if (lotLife_->selected() == 0 && lotUi_.liveMode() && !movedIn) {
            lotAction(lotUi_.modeKey(app::LotUi::Mode::Buy));
        }
        lotUi_.setFamily(lotLife_->hasFamily());
        lotRan_ = false;
        buyHand_.lotSaved();
        ts2::diag::step(std::format("the lot's simulation is ready after {:.1f} s", secondsSince(lotLoadStarted_)));
    }
}

// The household's thumbnails, of the lot's selectable Sims: they are drawn anew, as the game does.
// One that can't be drawn keeps its character file's portrait. The oldest come first, which the
// skewer puts at the top: by life stage (person data 0x3A), then by fewer days left in it (person
// data 0x5B), then by neighbor id.
void Game::drawHousehold(std::uint64_t now) {
    householdShown_ = true;
    householdDrawn_ = lotLife_->selectableSims();
    std::vector<app::Skewer::Member> members;
    std::mt19937 poseRandom(static_cast<unsigned>(now));
    for (const std::int16_t id : householdDrawn_) {
        auto portrait = drawSimPortrait(id, poseRandom);
        const auto data = lotLife_->personData(id);
        const auto person = [&](std::size_t index) { return index < data.size() ? data[index] : std::int16_t{0}; };
        constexpr std::size_t kSpecies = 0xBA, kSelectionFlags = 0x9E, kRoommateFlags = 0x54;
        const bool pet = person(kSpecies) != 0;
        const bool branch = pet || (person(kSelectionFlags) & 8) != 0 || (person(kRoommateFlags) & 0x800) != 0;
        members.push_back({id, portrait ? std::move(portrait) : lotLife_->portrait(id), branch, pet});
    }
    const auto age = [&](std::int16_t sim) {
        const auto data = lotLife_->personData(sim);
        const int stage = data.size() > kLifeStage ? data[kLifeStage] : 0;
        const int daysLeft = data.size() > kAgeDaysLeft ? data[kAgeDaysLeft] : 0;
        return std::tuple(-stage, daysLeft, lotLife_->neighborId(sim));
    };
    std::stable_sort(members.begin(), members.end(), [&](const auto& a, const auto& b) { return age(a.sim) < age(b.sim); });
    renderer_.show(lotShown());
    lotUi_.showHousehold(std::move(members));
    ts2::diag::step("household portraits drawn");
}

// A Sim's portrait is drawn again after its look changed, as the game draws it after Change
// Appearance, once its new outfit is worn and on the GPU.
void Game::redrawPortrait(std::uint64_t now) {
    const auto* sim = lotLife_->simulation().world().find(*portraitRedraw_);
    if (sim != nullptr && (sim->outfitChange || lotLife_->redressing(sim->id))) {
        return;
    }
    const std::int16_t id = *portraitRedraw_;
    const bool fromData = std::exchange(portraitFromData_, false);
    portraitRedraw_.reset();
    // Only a household Sim has a thumbnail to draw again.
    if (std::ranges::find(householdDrawn_, id) == householdDrawn_.end()) {
        return;
    }
    std::mt19937 poseRandom(static_cast<unsigned>(now));
    if (auto portrait = drawSimPortrait(id, poseRandom, fromData)) {
        lotUi_.setPortrait(id, *portrait);
    }
    renderer_.show(lotShown());
}

// A Sim's portrait, drawn in its everyday outfit whatever it wears now, as the game draws them. A
// Sim in another outfit is drawn as a copy dressed every day, built and taken out at once.
std::optional<ts2::tga::Pixels> Game::drawSimPortrait(std::int16_t sim, std::mt19937& random, bool fromData) {
    const auto actor = lotLife_->addEverydaySim(lot_, sim, fromData);
    if (!actor) {
        return app::drawPortrait(lot_, renderer_, lotLife_->animations(), static_cast<std::uint32_t>(sim), random);
    }
    return drawPictureSimPortrait(*actor, random);
}

std::optional<ts2::tga::Pixels> Game::drawPictureSimPortrait(const ts2::scene::Actor& actor, std::mt19937& random) {
    const auto send = [&] {
        for (const auto& s : actor.skinned) {
            renderer_.setInstance(lot_, s.instance);
        }
        for (const auto& h : actor.held) {
            renderer_.setInstance(lot_, h.instance);
        }
    };
    // The copy leaves the lot at once, also when drawing fails, so it is never drawn there.
    std::optional<ts2::tga::Pixels> portrait;
    try {
        renderer_.addMaterials(lot_);
        renderer_.addMeshes(lot_);
        send();
        portrait = app::drawPortrait(lot_, renderer_, lotLife_->animations(), actor, random);
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("a Sim's portrait can't be drawn: ") + ex.what());
    }
    lotLife_->removePictureSim(lot_, actor);
    send();
    return portrait;
}

// A neighbor outside the household whose character file holds no portrait for its life stage gets
// one drawn, one a frame: from its Sim on the lot, or else from its character file, as the
// apartment cards draw theirs. A Sim on the lot not drawn yet waits.
void Game::drawNeighborPortrait(std::uint64_t now) {
    auto& world = lotLife_->simulation().world();
    const std::vector<std::int16_t> wanted = lotUi_.portraitsWanted();
    for (const std::int16_t neighbor : wanted) {
        const auto* sim = world.nextAfter(0, [&](const ts2::sim::SimObject& o) { return o.isPerson() && world.neighborIdOf(o) == neighbor; });
        if (sim == nullptr) {
            const auto actor = lotLife_->addFamilyPictureSim(lot_, neighbor, ts2::scene::Transform{});
            std::mt19937 poseRandom(static_cast<unsigned>(now));
            lotUi_.setDrawnPortrait(neighbor, actor ? drawPictureSimPortrait(*actor, poseRandom) : std::nullopt);
            renderer_.show(lotShown());
            return;
        }
        const auto id = static_cast<std::uint32_t>(sim->id);
        if (std::none_of(lot_.actors.begin(), lot_.actors.end(), [&](const ts2::scene::Actor& a) { return a.object == id; })) {
            continue;
        }
        std::mt19937 poseRandom(static_cast<unsigned>(now));
        lotUi_.setDrawnPortrait(neighbor, drawSimPortrait(sim->id, poseRandom));
        renderer_.show(lotShown());
        return;
    }
}

// What the Sims changed on the lot this frame goes to the GPU and the picker.
void Game::sendLotChanges() {
    // What is shown was worked out before the update, so a Sim a script hid as it placed it (the
    // Therapist while another Sim is selected) would be drawn for a frame.
    if (lotLife_->shownChanged()) {
        lotVisible_ = lotShown();
        renderer_.show(lotVisible_);
    }
    if (!lotLife_->changedInstances().empty()) {
        renderer_.addMaterials(lot_);
        renderer_.addMeshes(lot_);
        if (!lotLife_->changedMeshes().empty()) {
            renderer_.replaceMeshes(lot_, lotLife_->changedMeshes());
        }
        for (const std::size_t instance : lotLife_->changedInstances()) {
            renderer_.setInstance(lot_, instance);
            // The scene keeps where a Sim or what it holds was loaded. It stays where this frame posed it.
            const auto posed = std::find_if(lotPose_.places.begin(), lotPose_.places.end(), [&](const auto& p) { return p.first == instance; });
            if (posed != lotPose_.places.end()) {
                renderer_.setPlace(instance, posed->second);
            }
            lotPicker_.update(lot_, instance);
        }
    }
    for (const auto& [instance, place] : lotLife_->movedObjects()) {
        renderer_.setPlace(instance, place);
        lotPicker_.update(lot_, instance);
    }
    for (const std::size_t instance : lotLife_->relitInstances()) {
        renderer_.setLights(lot_, instance);
    }
    for (const std::size_t instance : lotLife_->shapeColored()) {
        renderer_.setShapeColor(instance, lot_.instances[instance].shapeColor);
        renderer_.setRefusedLook(instance, lot_.instances[instance].refusedLook);
    }
    if (!lotLife_->changedMaterials().empty()) {
        renderer_.addMaterials(lot_);
        for (const auto& [instance, materials] : lotLife_->changedMaterials()) {
            renderer_.setMaterials(instance, materials);
        }
    }
}

// What the options ask for at start: a neighborhood opened or previewed, the mouse resting
// somewhere, and a picture of the menu.
void Game::startFromOptions() {
    if (options_.play >= 0 && static_cast<std::size_t>(options_.play) < hoods_.size()) {
        chosen_ = static_cast<std::size_t>(options_.play);
        std::optional<CollegePick> college;
        if (!options_.college.empty()) {
            const auto package = hoods_[chosen_].folder / options_.college;
            for (const auto& c : app::neighborhoodColleges(hoods_[chosen_].folder)) {
                if (std::filesystem::path(c.picture).replace_extension(".package") == package) {
                    college = CollegePick{package, c.name};
                }
            }
            if (!college) {
                ts2::diag::warning("--college: the neighborhood has no college " + options_.college);
            }
        }
        openNeighborhood(std::move(college));
    }
    if (options_.preview >= 0 && static_cast<std::size_t>(options_.preview) < hoods_.size()) {
        chosen_ = static_cast<std::size_t>(options_.preview);
        showPreview();
        // A preview opened without playing takes the --ui-click clicks, before its picture.
        if (options_.play < 0) {
            for (const auto& [wx, wy, kind] : options_.uiClicks) {
                const auto [cx, cy] = toUi(static_cast<float>(wx), static_cast<float>(wy));
                screen_.mouse(cx, cy, true, 0);
                if (const auto clicked = screen_.mouse(cx, cy, false, 0)) {
                    menuClicked(*clicked, screen_.id(*clicked));
                }
            }
        }
    }
    if (options_.hoverX >= 0) {
        const auto [ux, uy] = toUi(static_cast<float>(options_.hoverX), static_cast<float>(options_.hoverY));
        screen_.mouse(ux, uy, false, 0);
    }
    if (!options_.shot.empty() && !building_.valid()) {
        showSprites(options_.hoverX >= 0 ? 10.0 : 0.0, false);
        if (!renderer_.drawToFile({}, static_cast<unsigned>(width_), static_cast<unsigned>(height_), options_.shot)) {
            throw std::runtime_error("couldn't save the picture");
        }
        ts2::diag::info("wrote " + ts2::diag::utf8(options_.shot));
    }
}

// How long a minimized game waits for the system before it looks again.
constexpr int kMinimizedWaitMs = 100;

void Game::run() {
    startFromOptions();
    running_ = options_.shot.empty() || building_.valid();
    lastFrame_ = ts2::platform::ticksNs();
    lastTimings_ = lastFrame_;
    while (running_) {
        ts2::diag::Timer frameTimer("frame");
        stepTaken_ = false;
        pf::Event e;
        while (pf::pollEvent(e)) {
            handleEvent(e);
        }
        runShownSave();
        runShownBulldoze();
        finishCollege();
        // While the window is minimized the game stops, its simulation and drawing alike, and only
        // waits for the system, unless the player turned Sim While Minimized on.
        if (running_ && pf::firstWindowMinimized() && !lotUi_.gameOptions().flag("simInBackground", false)) {
            pf::waitForEvent(kMinimizedWaitMs);
            continue;
        }
        if (options_.takeInstallWarning && options_.shot.empty()) {
            if (const std::string warning = options_.takeInstallWarning(); !warning.empty()) {
                app::showMessage(app::MessageKind::Warning, warning, pf::mouseFocus());
            }
        }
        if (hoodShownNext_) {
            // The neighborhood shows once the loading video's last frame has been drawn.
            if (loadingScreen_.ended()) {
                loadingScreen_.close(screen_);
                showNeighborhood(std::move(*hoodShownNext_));
                hoodShownNext_.reset();
            } else {
                loadingScreen_.tick(screen_, ts2::platform::ticksNs());
            }
        }
        if (auto opened = finished(building_, "neighborhood")) {
            loadingScreen_.finish(screen_);
            hoodShownNext_ = std::move(opened);
        } else if (building_.valid()) {
            loadingScreen_.tick(screen_, ts2::platform::ticksNs());
        } else if (loadingScreen_.isOpen() && !hoodShownNext_ && !createSim_ && !collegeMaking_.valid() && collegesAfterLot_.empty()) {  // the build failed
            loadingScreen_.close(screen_);
        }
        // One that finishes while a lot opens or plays waits until the lot is left and freed, as the
        // lot's ground and neighbors are built from the neighborhood's scene.
        if (!inLot_ && !loadingScene() && !loading(lotFreeing_)) {
            if (auto refreshed = finished(hoodRefreshing_, "neighborhood")) {
                showRefreshedNeighborhood(std::move(*refreshed));
            }
        }
        // A save on the lot changed the households the neighborhood shows. They are read again at
        // once, so the family bin and the lot cards are ready when the lot is left.
        if (hoodSavedInLot_ && !householdsReading_.valid()) {
            hoodSavedInLot_ = false;
            householdsPackage_ = openPackage_;
            householdsReading_ = std::async(std::launch::async, [package = openPackage_, user = options_.user, install = install_] {
                return app::NeighborhoodUi::read(package, user, install);
            });
        }
        if (!inLot_ && inNeighborhood_) {
            if (auto households = finished(householdsReading_, "neighborhood households"); households && householdsPackage_ == openPackage_) {
                hoodUi_.takeHouseholds(std::move(*households));
                app::showPlumbobs(openFolder_, hood_.stats, hood_.plumbobs);
                ts2::diag::info("neighborhood: households read again after the lot's save");
            }
        }
        lotLeft_.releaseSome(32);
        hoodLeft_.releaseSome(32);
        if (leavingFor_ && !loading(hoodPreparing_)) {
            // When the upload fails the lot is left all the same, to an empty neighborhood view.
            if (auto prepared = finished(hoodPreparing_, "neighborhood")) {
                hood_.gpu = std::move(*prepared);
            }
            leaveLotFor(*std::exchange(leavingFor_, std::nullopt));
        }
        if (travelTo_ && !inLot_ && !leavingFor_ && !loading(lotBuilding_)) {
            enterLot(*std::exchange(travelTo_, std::nullopt));
        }
        // The lot's panels load while the lot does, in a frame of their own.
        if (loading(lotBuilding_) && !createSim_) {
            lotUi_.setTestingCheats(cheats_.testingCheats());
            lotUi_.load();
        }
        if (auto done = finished(lotBuilding_, "lot")) {
            showLot(*done);
        }
        updateCreateSimLoading(ts2::platform::ticksNs());
        if (auto around = finished(surroundingsBuilding_, "lot surroundings")) {
            addSurroundings(std::move(*around));
        }
        for (HouseWorker& worker : houseWorkers_) {
            if (auto house = finished(worker.building, "neighbor's house")) {
                addNeighborHouse(std::move(*house));
            }
        }
        buildNextNeighborHouse();
        const std::uint64_t now = frameTime(ts2::platform::ticksNs());
        reportFrame(now);
        if (!inLot_ && !inNeighborhood_) {
            cursors_.show(app::Cursors::kArrow);
        }
        cursors_.setBusy(loadingScene());
        cursors_.animate(static_cast<double>(now) / 1e9);
        cheatConsole_.tick(screen_, now / 1'000'000);
        tickGraphicsOptions(now / 1'000'000);
        if (inNeighborhood_ && !inLot_) {
            hoodUi_.tick();
        }
        if (phoneBook_.isOpen()) {
            phoneBook_.list().tick(now / 1'000'000);
        }
        if (typePicker_.isOpen()) {
            typePicker_.list().tick(now / 1'000'000);
        }
        if (destination_.isOpen()) {
            destination_.list().tick(now / 1'000'000);
        }
        if (auto* list = colleges_.list()) {
            list->tick(now / 1'000'000);
        }
        if (auto* list = subHoods_.list()) {
            list->tick(now / 1'000'000);
        }
        if (clickedTile_ && now - tileClickedAt_ > kDoubleClickNs) {
            chosen_ = *clickedTile_;
            clickedTile_.reset();
            showPreview();
        }
        updateAudio();
        if (inLot_) {
            if (createSim_) {
                updateCreateSim(now);
            } else {
                updateLot(now);
            }
            // Pictures the lot gains after it loads (Sims, bought objects, walls) keep no decoded
            // pixels once uploaded either.
            const std::size_t uploaded = std::min(renderer_.imagesUploaded(), lot_.images.size());
            if (uploaded > pixelsKeptFrom_) {
                ts2::scene::dropPixelsDrawnFromBlocks(lot_, pixelsKeptFrom_, uploaded);
                pixelsKeptFrom_ = uploaded;
            }
        } else if (inNeighborhood_ && freeCam_) {
            freeCameraLook();
            freeCam_->run(std::min(0.1f, static_cast<float>(now - lastFrame_) / 1e9f), hoodFreeGround(), hoodFreeBounds());
        } else if (inNeighborhood_) {
            // A picture is taken without the drift, so the same view gives the same picture.
            puckCamera();
            orbit_.keysTaken = cheatConsole_.takesKeys();
        orbit_.cameraHeld = dialogOpen();
            orbit_.gamePixel = pf::firstWindowDisplayScale();
            app::orbitStep(orbit_, std::min(0.1f, static_cast<float>(now - lastFrame_) / 1e9f), width_, height_, [this] {
                if (hoodDrift_ && options_.shot.empty()) {
                    app::applyDrift(orbit_, hoodDrift_->step(orbit_.target, 1.0f / 120));
                }
            });
        }
        if (inNeighborhood_) {
            finishNewLot();
            if (const auto choice = hoodUi_.takePlaceChoice()) {
                startPlacingLot(*choice);
            }
            if (const auto choice = hoodUi_.takeDecorationChoice()) {
                using Kind = app::DecorationBin::Choice::Kind;
                if (choice->kind == Kind::Undo || choice->kind == Kind::Redo) {
                    stepDecorationHistory(choice->kind == Kind::Undo);
                } else if (choice->kind == Kind::Eyedropper) {
                    startEyedropper();
                } else {
                    startDecorating(choice->kind == Kind::Place ? choice->guid : 0);
                }
            }
            hoodUi_.setDecorationHistory(!decorating_.done.empty(), !decorating_.undone.empty());
            // One decorations bin picture the game would draw itself is drawn each frame.
            if (renderer_.uploaded()) {
                if (const auto asked = hoodUi_.decorationPictureToDraw()) {
                    hoodUi_.setDrawnDecorationPicture(asked->first, drawDecorationPicture(asked->first, asked->second));
                }
            }
            if (!freeCam_) {
                showLotTag();
                showFriendArcs();
            }
            if (clickedLot_ != 0 && now - clickedAt_ > kDoubleClickNs) {
                showLotCard(clickedLot_);
                clickedLot_ = 0;
            }
            renderer_.setTime(static_cast<float>(static_cast<double>(now) / 1e9));
            placePlumbobs(now);
            updateHoodEffects(std::min(0.1f, static_cast<float>(now - lastFrame_) / 1e9f));
            stepImposterBaker();
            drawPreparedFamilyPicture();
            drawTenantPortrait();
            moveWorldTip(now);
        }
        // The chooser's tiles play their videos over the neighborhood and over a lot too.
        if (chooserOpen() || (!inLot_ && !inNeighborhood_)) {
            playVideos();
        }
        if (screen_.visible(preview_)) {
            description_.tick(screen_, ts2::platform::ticksNs() / 1'000'000);
        }
        if (auto* bio = hoodUi_.textBox()) {
            bio->tick(screen_, ts2::platform::ticksNs() / 1'000'000);
        }
        // The glow behind the lot card reaches to the lot wherever the camera moves.
        if (inNeighborhood_ && hoodUi_.cardLot() != 0) {
            if (const auto ui = lotCentreOnUi(hoodUi_.cardLot())) {
                hoodUi_.setCardPoint((*ui)[0], (*ui)[1]);
            }
        }
        showPlumbob();
        colleges_.tick(screen_);
        lastFrame_ = now;
        if (restInBackground()) {
            continue;
        }
        showSprites(static_cast<double>(ts2::platform::ticksNs()) / 1e9, inNeighborhood_ || inLot_);
        // Clicks on the lot's panels wait for the household to be in them.
        const bool panelsReady = options_.uiClicks.empty() || householdShown_;
        const bool runOver = runStarted_ && secondsSince(*runStarted_) >= options_.runSeconds;
        if (!options_.shot.empty() && (createSim_                                  ? createSim_->window.isOpen() || runOver
                                       : options_.createSim                       ? inNeighborhood_ && runStarted_.has_value()
                                       : options_.lot > 0 || options_.clickX >= 0 ? inLot_ && panelsReady
                                                                                  : inNeighborhood_)) {
            if (takePicture()) {
                running_ = false;
            }
        } else {
            const ts2::render::Camera camera = inLot_ || inNeighborhood_ ? viewCamera() : ts2::render::Camera{};
            // Under a frame rate that is a share of the screen's, the frame is shown when its refresh comes (see paceFrame).
            const bool drawn = heldFrames_ ? renderer_.drawKept(camera) : renderer_.draw(camera);
            if (!windowShown_) {
                ts2::platform::showFirstWindow();
                windowShown_ = true;
            }
            if (renderer_.deviceLost()) {
                app::showMessage(app::MessageKind::Error,
                                 "The graphics card stopped responding, so NeoTS2 has to close. Updating your graphics "
                                 "driver may help. See the log file for details.",
                                 pf::mouseFocus());
                running_ = false;
            } else if (!drawn) {
                ts2::platform::delayMs(16);
            }
        }
        paceFrame();
    }
    restoreUnsavedNewLot();
    gameWide_->save(options_.lock);
}

// Lays the game out for the window's size when it has changed.
void Game::takeWindowSize(bool force) {
    int width = 0, height = 0;
    ts2::platform::firstWindowSize(width, height);
    if (width <= 0 || height <= 0 || (!force && width == width_ && height == height_)) {
        return;
    }
    width_ = width;
    height_ = height;
    uiScale_ = uiScaleFor(uiPercent_, width_, height_);
    uiWidth_ = static_cast<int>(static_cast<float>(width_) / uiScale_);
    uiHeight_ = static_cast<int>(static_cast<float>(height_) / uiScale_);
    screen_.setSize(uiWidth_, uiHeight_);
    screen_.setTextSharpness(uiScale_);
    lotUi_.setSize(uiWidth_, uiHeight_);
    hoodUi_.setSize(uiWidth_, uiHeight_);
    menuX_ = (uiWidth_ - screen_.width(menu_)) / 2;
    menuY_ = (uiHeight_ - screen_.height(menu_)) / 2;
    screen_.move(menu_, menuX_, menuY_);
    screen_.move(preview_, menuX_, menuY_);
    fitBackdrop();
    for (auto* panel : {&lotUi_.graphicsOptions(), &hoodUi_.graphicsOptions()}) {
        panel->setWindowSize(width_, height_);
        panel->centreBox();
    }
}

// Whether a click is dropped because a scene is loading (see app::ClickGate).
bool Game::blockedWhileLoading(const pf::Event& e) {
    if (e.type != pf::Event::Type::MouseDown && e.type != pf::Event::Type::MouseUp) {
        return false;
    }
    return loadingGate_.drops(e.type == pf::Event::Type::MouseDown, static_cast<unsigned>(e.button), loadingScene());
}

void Game::handleEvent(const pf::Event& e) {
    // The left, middle and right buttons held, which a key press carries in the game.
    if ((e.type == pf::Event::Type::MouseDown || e.type == pf::Event::Type::MouseUp) && e.button != pf::MouseButton::Other) {
        const auto bit = static_cast<std::uint8_t>(1u << static_cast<unsigned>(e.button));
        mouseHeld_ = e.type == pf::Event::Type::MouseDown ? mouseHeld_ | bit : mouseHeld_ & ~bit;
    }
    if (blockedWhileLoading(e)) {
        return;
    }
    if (createSim_) {
        createSimEvent(e);
        return;
    }
    // Mouse movement, clicks, the wheel and keys all end the neighborhood camera's drift.
    const bool input = e.type == pf::Event::Type::MouseMotion || e.type == pf::Event::Type::MouseDown || e.type == pf::Event::Type::MouseUp ||
                       e.type == pf::Event::Type::MouseWheel || e.type == pf::Event::Type::KeyDown || e.type == pf::Event::Type::KeyUp;
    if (inNeighborhood_ && hoodDrift_ && input) {
        hoodDrift_->interrupt();
    }
    // What the key does by the game's key tables, where the player is.
    const auto binding = e.type == pf::Event::Type::KeyDown || e.type == pf::Event::Type::KeyUp ? keyBinding(e) : std::nullopt;
    const std::uint32_t command = binding ? binding->command : 0;
    // The turn keys stop turning when let go, wherever the key went meanwhile.
    if (command == app::command::kStopRotateLeft || command == app::command::kStopRotateRight || command == app::command::kRotateObjectStop) {
        orbit_.turnKey = 0;
    }
    // The cheat window opens and closes in the lot and the neighborhood (Ctrl+Shift+C in the game's
    // keys for most modes). The window takes the keyboard while its text field has it.
    if (e.type == pf::Event::Type::KeyDown && !e.repeat && command == app::command::kToggleCheatWindow && (inLot_ || inNeighborhood_)) {
        cheatConsole_.toggle(screen_, uiWidth_);
        keepBabyNameTyping();
        return;
    }
    // The open phone book's or type picker's list takes the wheel over it, a press on its scroll bar,
    // and the mouse while the bar is held.
    if (app::ListBoxRows* list = phoneBook_.isOpen()    ? &phoneBook_.list()
                                 : typePicker_.isOpen() ? &typePicker_.list()
                                 : destination_.isOpen() ? &destination_.list()
                                 : subHoods_.isOpen()   ? subHoods_.list()
                                                        : colleges_.list()) {
        float mx = 0, my = 0;
        pf::mousePosition(mx, my);
        const auto [ux, uy] = toUi(mx, my);
        if (e.type == pf::Event::Type::MouseMotion) {
            const bool held = list->holdsMouse();
            list->mouseMove(ux, uy);
            if (held) {
                return;
            }
        }
        if (list->holdsMouse() && e.type == pf::Event::Type::MouseUp) {
            list->mouseUp(ux, uy);
            return;
        }
        if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left &&
            list->mouseDown(ux, uy, ts2::platform::ticksNs() / 1'000'000)) {
            return;
        }
        if (e.type == pf::Event::Type::MouseWheel && e.wheel != 0 && list->wheel(ux, uy, e.wheel < 0 ? -1 : 1)) {
            return;
        }
    }
    // The bins' scroll bars in the neighborhood view take the mouse while held.
    if (inNeighborhood_ && !inLot_) {
        float mx = 0, my = 0;
        pf::mousePosition(mx, my);
        if (scriptedMouse_) {
            mx = e.x;
            my = e.y;
        }
        const auto [ux, uy] = toUi(mx, my);
        if (e.type == pf::Event::Type::MouseMotion && hoodUi_.mouseMove(ux, uy)) {
            return;
        }
        if (((e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left) || e.type == pf::Event::Type::MouseUp) &&
            hoodUi_.mouseButton(ux, uy, e.type == pf::Event::Type::MouseDown)) {
            return;
        }
    }
    // The scroll bars of the Graphics options' lists take the mouse while held.
    if (inLot_ || inNeighborhood_) {
        float mx = 0, my = 0;
        pf::mousePosition(mx, my);
        const auto [ux, uy] = toUi(mx, my);
        auto& graphics = openGraphicsOptions();
        auto& audio = openAudioOptions();
        // Apply a drag at once and keep the other panel in step.
        const auto audioChanged = [&] {
            if (audio.takeChanged()) {
                (inLot_ ? hoodUi_.audioOptions() : lotUi_.audioOptions()).takeSettings(audio);
                applyAudioOptions();
            }
        };
        // Every move lights the thumbs up under the mouse.
        if (e.type == pf::Event::Type::MouseMotion) {
            const bool audioHeld = audio.holdsMouse();
            const bool held = graphics.holdsMouse();
            graphics.mouseMove(ux, uy);
            audio.mouseMove(ux, uy);
            audioChanged();
            if (held || audioHeld) {
                return;
            }
        }
        if (audio.holdsMouse() && e.type == pf::Event::Type::MouseUp) {
            audio.mouseUp(ux, uy);
            return;
        }
        if (graphics.holdsMouse() && e.type == pf::Event::Type::MouseUp) {
            graphics.mouseUp(ux, uy);
            return;
        }
        if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left && audio.mouseDown(ux, uy)) {
            audioChanged();
            return;
        }
        if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left && graphics.mouseDown(ux, uy)) {
            return;
        }
        if (e.type == pf::Event::Type::MouseWheel && e.wheel != 0 && (graphics.wheel(ux, uy, e.wheel < 0 ? -1 : 1) || audio.wheel(ux, uy, e.wheel < 0 ? -1 : 1))) {
            return;
        }
    }
    // A mouse press anywhere takes the keyboard from the cheat window unless it is in its text field,
    // and a press on its bar goes no further. While its scroll bar is held it takes the mouse.
    if ((e.type == pf::Event::Type::MouseMotion || e.type == pf::Event::Type::MouseUp) && cheatConsole_.holdsMouse()) {
        float mx = 0, my = 0;
        pf::mousePosition(mx, my);
        const auto [ux, uy] = toUi(mx, my);
        if (e.type == pf::Event::Type::MouseMotion) {
            cheatConsole_.mouseMove(screen_, ux, uy);
        } else {
            cheatConsole_.mouseUp(screen_, ux, uy);
        }
        return;
    }
    if (e.type == pf::Event::Type::MouseDown && cheatConsole_.isOpen()) {
        float mx = 0, my = 0;
        pf::mousePosition(mx, my);
        const auto [ux, uy] = toUi(mx, my);
        const bool onBar = cheatConsole_.mouseDown(screen_, ux, uy, e.button == pf::MouseButton::Left, ts2::platform::ticksNs() / 1'000'000);
        keepBabyNameTyping();
        if (onBar) {
            return;
        }
    }
    if (e.type == pf::Event::Type::MouseWheel && cheatConsole_.isOpen()) {
        float mx = 0, my = 0;
        pf::mousePosition(mx, my);
        const auto [ux, uy] = toUi(mx, my);
        // Three lines a notch, the wheel's usual step.
        if (cheatConsole_.scroll(screen_, ux, uy, static_cast<int>(std::lround(e.wheel * 3)))) {
            return;
        }
    }
    if (cheatConsole_.takesKeys() && (e.type == pf::Event::Type::Text || e.type == pf::Event::Type::KeyDown || e.type == pf::Event::Type::KeyUp)) {
        if (e.type == pf::Event::Type::Text) {
            cheatConsole_.text(screen_, e.text);
        } else if (e.type == pf::Event::Type::KeyDown) {
            std::optional<ts2::sim::CheatLot> lot;
            if (lotLife_) {
                lot.emplace(lotLife_->simulation().world(), lotLife_->simulation().globals());
            }
            cheatConsole_.key(screen_, e.key, lot ? &*lot : nullptr);
            keepBabyNameTyping();
        } else if (freeCam_) {
            freeCam_->key(e.scancode, false);
        }
        return;
    }
    // The Family Tree closes with Escape, as with OK.
    if (familyTree_.isOpen() && e.type == pf::Event::Type::KeyDown && !e.repeat && e.key == pf::Key::Escape) {
        closeFamilyTree();
        return;
    }
    // The preview's college chooser: as in the game, Enter plays and Escape closes.
    if (subHoods_.isOpen() && !quitBox_.isOpen()) {
        if (e.type == pf::Event::Type::KeyDown && !e.repeat && (e.key == pf::Key::Return || e.key == pf::Key::Escape)) {
            subHoodAnswer(subHoods_.key(screen_, e.key == pf::Key::Return));
            return;
        }
    }
    // The neighborhood preview: its description box takes the mouse on it and the keyboard once
    // clicked, and, as in the game, Enter plays and Escape closes.
    if (screen_.visible(preview_) && !subHoods_.isOpen() && !quitBox_.isOpen()) {
        float mx = 0, my = 0;
        pf::mousePosition(mx, my);
        const auto [ux, uy] = toUi(mx, my);
        const bool left = e.button == pf::MouseButton::Left;
        if (e.type == pf::Event::Type::MouseDown && left && description_.mouseDown(screen_, ux, uy, ts2::platform::ticksNs() / 1'000'000, e.shift)) {
            return;
        }
        if (e.type == pf::Event::Type::MouseMotion) {
            const bool held = description_.holdsMouse();
            description_.mouseMove(screen_, ux, uy);
            if (held) {
                return;
            }
        }
        if (e.type == pf::Event::Type::MouseUp && left) {
            description_.mouseUp(screen_, ux, uy);
        }
        if (e.type == pf::Event::Type::MouseWheel && description_.wheel(screen_, ux, uy, static_cast<int>(std::lround(e.wheel * 120)))) {
            return;
        }
        if (e.type == pf::Event::Type::KeyDown && !e.repeat && (e.key == pf::Key::Return || e.key == pf::Key::Escape)) {
            const std::uint32_t id = e.key == pf::Key::Return ? kPreviewPlay : kPreviewClose;
            menuClicked(screen_.findShown(preview_, id), id);
            return;
        }
        if (description_.focused() && (e.type == pf::Event::Type::Text || e.type == pf::Event::Type::KeyDown)) {
            if (e.type == pf::Event::Type::Text) {
                description_.type(screen_, e.text);
            } else {
                description_.key(screen_, e.key, e.shift, e.ctrl);
            }
            return;
        }
    }
    // A college preview's description scrolls by its bar and the wheel. Enter plays and Escape closes,
    // as in the neighborhood preview.
    if (auto* box = colleges_.previewDescription()) {
        float mx = 0, my = 0;
        pf::mousePosition(mx, my);
        const auto [ux, uy] = toUi(mx, my);
        const bool left = e.button == pf::MouseButton::Left;
        if (e.type == pf::Event::Type::MouseDown && left && box->mouseDown(screen_, ux, uy, ts2::platform::ticksNs() / 1'000'000, e.shift)) {
            return;
        }
        if (e.type == pf::Event::Type::MouseMotion) {
            const bool held = box->holdsMouse();
            box->mouseMove(screen_, ux, uy);
            if (held) {
                return;
            }
        }
        if (e.type == pf::Event::Type::MouseUp && left) {
            box->mouseUp(screen_, ux, uy);
        }
        if (e.type == pf::Event::Type::MouseWheel && box->wheel(screen_, ux, uy, static_cast<int>(std::lround(e.wheel * 120)))) {
            return;
        }
        if (e.type == pf::Event::Type::KeyDown && !e.repeat && (e.key == pf::Key::Return || e.key == pf::Key::Escape)) {
            collegeAnswer(colleges_.previewKey(screen_, e.key == pf::Key::Return));
            return;
        }
    }
    // A placed lot's naming dialog takes the keyboard, and its name box the mouse on it. A message over
    // it takes them first.
    if (inNeighborhood_ && placeLotDialog_.isOpen() && !hoodMessage_.isOpen() && !quitBox_.isOpen()) {
        float mx = 0, my = 0;
        pf::mousePosition(mx, my);
        const auto [ux, uy] = toUi(mx, my);
        const bool left = e.button == pf::MouseButton::Left;
        if (e.type == pf::Event::Type::MouseDown && left && placeLotDialog_.mouseDown(screen_, ux, uy, ts2::platform::ticksNs() / 1'000'000, e.shift)) {
            return;
        }
        if (e.type == pf::Event::Type::MouseMotion) {
            placeLotDialog_.mouseMove(screen_, ux, uy);
        }
        if (e.type == pf::Event::Type::MouseUp && left) {
            placeLotDialog_.mouseUp(screen_, ux, uy);
        }
        if (e.type == pf::Event::Type::Text) {
            answerPlaceLotDialog(placeLotDialog_.type(screen_, e.text));
            return;
        }
        if (e.type == pf::Event::Type::KeyDown) {
            answerPlaceLotDialog(placeLotDialog_.key(screen_, e));
            return;
        }
    }
    // The lot card's household bio and the lot description popup's text are text boxes too, with
    // their scroll bars. What is typed isn't kept yet, as saving it is not ported.
    if (auto* bio = inNeighborhood_ && !quitBox_.isOpen() ? hoodUi_.textBox() : nullptr) {
        float mx = 0, my = 0;
        pf::mousePosition(mx, my);
        const auto [ux, uy] = toUi(mx, my);
        const bool left = e.button == pf::MouseButton::Left;
        if (e.type == pf::Event::Type::MouseDown && left) {
            if (bio->mouseDown(screen_, ux, uy, ts2::platform::ticksNs() / 1'000'000, e.shift)) {
                return;
            }
            bio->unfocus(screen_);
        }
        if (e.type == pf::Event::Type::MouseMotion) {
            const bool held = bio->holdsMouse();
            bio->mouseMove(screen_, ux, uy);
            if (held) {
                return;
            }
        }
        if (e.type == pf::Event::Type::MouseUp && left) {
            bio->mouseUp(screen_, ux, uy);
        }
        if (e.type == pf::Event::Type::MouseWheel && bio->wheel(screen_, ux, uy, static_cast<int>(std::lround(e.wheel * 120)))) {
            return;
        }
        if (bio->focused() && (e.type == pf::Event::Type::Text || e.type == pf::Event::Type::KeyDown)) {
            if (e.type == pf::Event::Type::Text) {
                bio->type(screen_, e.text);
            } else {
                bio->key(screen_, e.key, e.shift, e.ctrl);
            }
            return;
        }
    }
    // Simology's bio popup holds a text box with its scroll bar too, which keeps what is typed.
    if (auto* bio = inLot_ && !quitBox_.isOpen() ? lotUi_.textBox() : nullptr) {
        float mx = 0, my = 0;
        pf::mousePosition(mx, my);
        if (scriptedMouse_) {
            mx = e.x;
            my = e.y;
        }
        const auto [ux, uy] = toUi(mx, my);
        const bool left = e.button == pf::MouseButton::Left;
        if (e.type == pf::Event::Type::MouseDown && left) {
            if (bio->mouseDown(screen_, ux, uy, ts2::platform::ticksNs() / 1'000'000, e.shift)) {
                return;
            }
            bio->unfocus(screen_);
        }
        if (e.type == pf::Event::Type::MouseMotion) {
            const bool held = bio->holdsMouse();
            bio->mouseMove(screen_, ux, uy);
            if (held) {
                return;
            }
        }
        if (e.type == pf::Event::Type::MouseUp && left) {
            bio->mouseUp(screen_, ux, uy);
        }
        if (e.type == pf::Event::Type::MouseWheel && bio->wheel(screen_, ux, uy, static_cast<int>(std::lround(e.wheel * 120)))) {
            return;
        }
        if (bio->focused() && (e.type == pf::Event::Type::Text || e.type == pf::Event::Type::KeyDown)) {
            if (e.type == pf::Event::Type::Text) {
                bio->type(screen_, e.text);
            } else {
                bio->key(screen_, e.key, e.shift, e.ctrl);
            }
            return;
        }
    }
    // The chooser's neighborhood names are text boxes too: one takes the mouse on it and the
    // keyboard once clicked. A changed name isn't kept, as what the game does with it is not known yet.
    if (menu_ >= 0 && screen_.visible(menu_) && !screen_.visible(preview_) && !quitBox_.isOpen()) {
        float mx = 0, my = 0;
        pf::mousePosition(mx, my);
        const auto [ux, uy] = toUi(mx, my);
        const bool left = e.button == pf::MouseButton::Left;
        if (e.type == pf::Event::Type::MouseDown && left) {
            for (auto& name : tileNames_) {
                if (name.mouseDown(screen_, ux, uy, ts2::platform::ticksNs() / 1'000'000, e.shift)) {
                    for (auto& other : tileNames_) {
                        if (&other != &name) {
                            other.unfocus(screen_);
                        }
                    }
                    // Unfocusing the box typed in before stops the keyboard for every box.
                    if (name.focused()) {
                        ts2::platform::startTextInput();
                    }
                    return;
                }
            }
        }
        for (auto& name : tileNames_) {
            if (e.type == pf::Event::Type::MouseMotion && name.holdsMouse()) {
                name.mouseMove(screen_, ux, uy);
                return;
            }
            if (e.type == pf::Event::Type::MouseUp && left && name.holdsMouse()) {
                name.mouseUp(screen_, ux, uy);
                return;
            }
            if (name.focused() && e.type == pf::Event::Type::Text) {
                name.type(screen_, e.text);
                return;
            }
            if (name.focused() && e.type == pf::Event::Type::KeyDown && e.key != pf::Key::Escape && e.key != pf::Key::Return) {
                name.key(screen_, e.key, e.shift, e.ctrl);
                return;
            }
        }
    }
    // The naming dialog takes the keyboard while it is open. Keys let go still stop the camera's
    // turn above and the free camera's moves, so none goes on after the dialog.
    if (babyNames_.isOpen() && e.type != pf::Event::Type::Quit && e.type != pf::Event::Type::MouseMotion &&
        e.type != pf::Event::Type::MouseDown && e.type != pf::Event::Type::MouseUp && e.type != pf::Event::Type::MouseWheel) {
        if (e.type == pf::Event::Type::Text) {
            babyNames_.text(screen_, e.text);
        } else if (e.type == pf::Event::Type::KeyDown) {
            babyNames_.key(screen_, e.key);
        } else if (e.type == pf::Event::Type::KeyUp && freeCam_) {
            freeCam_->key(e.scancode, false);
        }
        return;
    }
    // "Cycle Camera Controller" (Tab, and Y in the lot) turns the free camera on and off, and Cancel
    // (Escape) turns it off.
    const bool cameraKey = command == app::command::kCycleCameraController || (freeCam_ && command == app::command::kCancel);
    const bool freeToggle = e.type == pf::Event::Type::KeyDown && !e.repeat && !quitBox_.isOpen() && cameraKey &&
                            (inLot_ || (inNeighborhood_ && !neighborhoodCovered()));
    if (freeToggle) {
        toggleFreeCamera();
    } else if (freeCam_ && (e.type == pf::Event::Type::KeyDown || e.type == pf::Event::Type::KeyUp) &&
               (e.repeat || freeCam_->key(e.scancode, e.type == pf::Event::Type::KeyDown))) {
        // The free camera's own keys.
    } else if (e.type == pf::Event::Type::KeyDown && quitBox_.isOpen()) {
        // Escape answers No, or Cancel on the save question. As in the game's message box, only a
        // press on its own counts: not a held key's repeat, not with Shift, Ctrl or Alt, and not
        // while a mouse button is held.
        if (e.key == pf::Key::Escape && !e.repeat && !e.shift && !e.ctrl && !e.alt && mouseHeld_ == 0) {
            closeQuitBox();
        }
    } else if (e.type == pf::Event::Type::KeyDown && inNeighborhood_ && bulldozeAsk_.isOpen()) {
        // Enter answers Yes and Escape No, the first and last buttons, as in the game's message box.
        if ((e.key == pf::Key::Return || e.key == pf::Key::Escape) && !e.repeat && !e.shift && !e.ctrl && !e.alt && mouseHeld_ == 0) {
            answerBulldoze(e.key == pf::Key::Return);
        }
    } else if (e.type == pf::Event::Type::KeyDown && inNeighborhood_ && moveInAsk_.isOpen()) {
        if ((e.key == pf::Key::Return || e.key == pf::Key::Escape) && !e.repeat && !e.shift && !e.ctrl && !e.alt && mouseHeld_ == 0) {
            answerMoveIn(e.key == pf::Key::Return);
        }
    } else if (e.type == pf::Event::Type::KeyDown && inNeighborhood_ && hoodMessage_.isOpen()) {
        if ((e.key == pf::Key::Return || e.key == pf::Key::Escape) && !e.repeat && !e.shift && !e.ctrl && !e.alt && mouseHeld_ == 0) {
            hoodMessage_.close(screen_);
        }
    } else if (e.type == pf::Event::Type::KeyDown && inNeighborhood_ && !e.repeat && command == app::command::kCancel &&
               (hoodUi_.tool() != app::NeighborhoodUi::Tool::None || hoodUi_.movingFamily() != nullptr) && !bulldozingPopup_.isOpen()) {
        // The game's Cancel (Escape in its key tables) puts the mouse back to no tool and lets go of
        // the household chosen in the family bin.
        hoodUi_.setTool(app::NeighborhoodUi::Tool::None);
    } else if (e.type == pf::Event::Type::KeyDown && inLot_ && messageBox_.isOpen() && lotLife_ &&
               (e.key == pf::Key::Return || e.key == pf::Key::Escape) && !e.repeat) {
        // Enter presses the first button and Escape the last, as in the game's message box.
        const auto* asked = lotLife_->simulation().world().messageAsked();
        answerMessage(e.key == pf::Key::Return || asked == nullptr ? 0 : static_cast<std::uint8_t>(asked->buttons.size() - 1));
    } else if (e.type == pf::Event::Type::Quit) {
        ts2::diag::step("window closed");
        running_ = false;
    } else if (e.type == pf::Event::Type::KeyDown && inLot_ && pieMenu_.isOpen()) {
        // As in the game, Tab shows the next page as "More..." does, Shift does nothing, and any other
        // key, Escape too, closes an open pie menu. Escape does nothing else there.
        if (e.key == pf::Key::Tab) {
            pieMenu_.tab();
        } else if (e.key != pf::Key::Shift) {
            pieMenu_.close();
        }
    } else if (e.type == pf::Event::Type::KeyDown && !e.repeat && inNeighborhood_ && !neighborhoodCovered() &&
               hoodUi_.tool() == app::NeighborhoodUi::Tool::Decorate && decorating_.holding() && !dialogOpen() &&
               objectKeys_.find(virtualKey(e), e.shift, e.ctrl, e.alt).value_or(ts2::ui::Accelerators::Binding{}).command ==
                   app::command::kDeleteObject) {
        // Delete takes away the decoration the decorations bin's tool holds, as the bin's help says.
        // The neighborhood's tables don't bind it, the object tools' table does. Whether the game asks
        // that table here is not known yet.
        deleteHeldDecoration();
    } else if (e.type == pf::Event::Type::KeyDown && inNeighborhood_ && command == app::command::kRotateObject) {
        // Whether the game turns the lot again while the key is held is not known yet. It turns once a
        // press, as a held object in a lot does.
        if (!e.repeat) {
            turnCarriedLot(binding->param);
        }
    } else if (e.type == pf::Event::Type::KeyDown && !e.repeat && inNeighborhood_ && !neighborhoodCovered() &&
               (command == app::command::kEyedropperTool || command == app::command::kHandTool) && !dialogOpen()) {
        // The decorations bin's Eyedropper and Hand Tool, while the bin is open.
        hoodUi_.decorationToolKey(command == app::command::kEyedropperTool);
    } else if (e.type == pf::Event::Type::KeyDown && !e.repeat && inNeighborhood_ && !neighborhoodCovered() && command == app::command::kQuit) {
        openQuitBox();
    } else if (e.type == pf::Event::Type::KeyDown && !e.repeat && inNeighborhood_ && !neighborhoodCovered() && command == app::command::kHoodDayNight) {
        toggleNight();
    } else if (e.type == pf::Event::Type::KeyDown && inNeighborhood_ && !neighborhoodCovered() && binding && app::LotView::isTurnOrZoom(command) &&
               !dialogOpen()) {
        // The neighborhood camera's turn and zoom keys work as the lot camera's.
        if (!e.repeat || !app::LotView::isTurn(command)) {
            lotView_.command(*binding, orbit_, sims1Turn_);
        }
    } else if (e.type == pf::Event::Type::KeyDown && inLot_ && binding) {
        using Action = app::LotUi::Action;
        namespace cmd = app::command;
        const bool tools = lotLife_ && !dialogOpen();
        if (const auto action = lotKey(*binding); action != Action::None) {
            // The game ignores the pause and speed keys while the Personal Phonebook is open. The
            // message box keeps the game paused the same way.
            const bool speedKey = action == Action::Pause || action == Action::Normal || action == Action::High || action == Action::Ultra;
            if (!(speedKey && (phoneBook_.isOpen() || messageBox_.isOpen()))) {
                const bool wasPaused = lotLife_ && lotLife_->paused();
                lotAction(action);
                playKeySound(action, wasPaused);
            }
        } else if (command == cmd::kCancel && tools && buyHand_.carrying() && lotUi_.handMode()) {
            // Cancel puts a lifted object back and drops a catalog item.
            buyHand_.cancel(*lotLife_);
            cursors_.show(app::Cursors::kArrow);
        } else if (command == cmd::kDeleteObject && !e.repeat && tools && buyHand_.carrying() && lotUi_.buyOrBuild()) {
            sellHeld();
        } else if (command == cmd::kInsertInInventory && !e.repeat && tools && lotUi_.inventoryHand()) {
            inventoryKey_ = true;
        } else if (command == cmd::kDeleteObject && !e.repeat && tools && buyHand_.carrying() && lotUi_.inventoryHand()) {
            deleteInInventoryHand();
        } else if (!e.repeat && tools && wallKey(command)) {
            // The wall tool's own keys.
        } else if (command == cmd::kHandTool && !e.repeat && tools && lotUi_.buyOrBuild()) {
            lotAction(app::LotUi::Action::HandTool);
        } else if (command == cmd::kLotDayNight && !e.repeat && tools) {
            toggleDayNight();
        } else if ((command == cmd::kTopDownView || command == cmd::kCeilingView) && !e.repeat && tools &&
                   (lotUi_.mode() == app::LotUi::Mode::Buy || lotUi_.mode() == app::LotUi::Mode::Build)) {
            // Whether the top-down and ceiling views work in live mode too is not known yet.
            toggleLotCamera(command == cmd::kTopDownView ? LotCamera::TopDown : LotCamera::Ceiling);
        } else if ((command == cmd::kDesignTool || command == cmd::kEyedropperTool || command == cmd::kSledgehammer) && !e.repeat && tools &&
                   lotUi_.buyOrBuild()) {
            pickBuyTool(command == cmd::kDesignTool       ? app::LotUi::Tool::Design
                        : command == cmd::kEyedropperTool ? app::LotUi::Tool::Eyedropper
                                                          : app::LotUi::Tool::Sledgehammer);
        } else if ((command == cmd::kUndo || command == cmd::kRedo) && tools && (lotUi_.buyOrBuild() || lotUi_.inventoryHand())) {
            undoHand(command == cmd::kRedo);
        } else if (command == cmd::kQuarterTileToggle && !e.repeat && tools && lotUi_.buyOrBuild()) {
            quarterTiles_ = !quarterTiles_;
        } else if (command == cmd::kRotateObject && tools && buyHand_.carrying() && lotUi_.handMode()) {
            // While the hand holds an object, "," and "." turn it a quarter (once a press) instead of
            // the camera. Sims 1 Style turns the other way, as it turns the camera.
            if (!e.repeat) {
                buyHand_.turn(*lotLife_, (binding->param < 0 ? -1 : 1) * (sims1Turn_ ? -1 : 1));
            }
        } else if (dialogOpen() && app::LotView::isTurnOrZoom(command)) {
            // The camera stays put while a dialog is open.
        } else if (!e.repeat || !app::LotView::isTurn(command)) {
            lotView_.command(*binding, orbit_, sims1Turn_);
        }
    } else if (e.type == pf::Event::Type::MouseWheel && (inNeighborhood_ || inLot_) && !neighborhoodCovered() && !(inNeighborhood_ && freeCam_) &&
               !dialogOpen()) {
        app::orbitEvent(orbit_, e);
    } else if (e.type == pf::Event::Type::MouseMotion || e.type == pf::Event::Type::MouseDown || e.type == pf::Event::Type::MouseUp) {
        mouseEvent(e);
    }
}

void Game::mouseEvent(const pf::Event& e) {
    // The neighborhood's free camera takes the mouse: nothing is clicked or dragged meanwhile.
    if (inNeighborhood_ && freeCam_) {
        freeCameraMouse(e);
        return;
    }
    float x = 0, y = 0;
    pf::mousePosition(x, y);
    // A scripted event (MenuOptions::timedMouse) is where it says.
    if (scriptedMouse_) {
        x = e.x;
        y = e.y;
    }
    if (inNeighborhood_ && hoodUi_.tool() == app::NeighborhoodUi::Tool::MoveLot) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
        moveLotMouse(e, x, y, {ray[0], ray[1], ray[2]}, lotAt(orbit_.camera(), width_, height_, x, y, hood_.stats.lotFootprints));
    }
    if (inNeighborhood_ && hoodUi_.tool() == app::NeighborhoodUi::Tool::PlaceLot) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
        const auto [ux, uy] = toUi(x, y);
        placeLotMouse(e, x, y, {ray[0], ray[1], ray[2]}, screen_.over(ux, uy));
    }
    if (inNeighborhood_ && hoodUi_.tool() == app::NeighborhoodUi::Tool::Decorate) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, x, y);
        const auto [ux, uy] = toUi(x, y);
        decorationMouse(e, {ray[0], ray[1], ray[2]}, screen_.over(ux, uy));
    }
    if (e.type == pf::Event::Type::MouseDown && e.button == pf::MouseButton::Left) {
        down_ = true;
        downX_ = x;
        downY_ = y;
    } else if (e.type == pf::Event::Type::MouseUp && e.button == pf::MouseButton::Left) {
        down_ = false;
        // A click (not a drag) on the neighborhood enters the lot under it.
        // Not while a lot (or the last one's Sims) is still loading.
        const auto [ux, uy] = toUi(x, y);
        if (inNeighborhood_ && !neighborhoodCovered() && !hoodMessage_.isOpen() && !welcome_.isOpen() && !storyAlbum_.isOpen() && !bulldozeAsk_.isOpen() &&
            !moveInAsk_.isOpen() && !bulldozingPopup_.isOpen() && !colleges_.isOpen() && !collegeMaking_.valid() &&
            !lotBuilding_.valid() && !loading(lotSimBuilding_) && !hoodRefreshing_.valid() && std::abs(x - downX_) < 4 && std::abs(y - downY_) < 4 &&
            !screen_.over(ux, uy)) {
            if (hoodUi_.tool() == app::NeighborhoodUi::Tool::Bulldoze) {
                bulldozeClicked(lotAt(orbit_.camera(), width_, height_, x, y, hood_.stats.lotFootprints));
            } else if (hoodUi_.tool() != app::NeighborhoodUi::Tool::MoveLot && hoodUi_.tool() != app::NeighborhoodUi::Tool::PlaceLot &&
                       (hoodUi_.tool() != app::NeighborhoodUi::Tool::Decorate || (!decorating_.holding() && decorating_.hovered < 0))) {
                lotClicked(x, y);
            }
        }
    }
    if (inLot_ && freeCam_) {
        freeCameraMouse(e);
        return;
    }
    if (inLot_) {
        if (!dialogOpen()) {
            cameraDrag(e, x, y);
        }
        lotMouse(e, x, y);
        return;
    }
    if (inNeighborhood_ && !neighborhoodCovered() && !dialogOpen()) {
        cameraDrag(e, x, y);
    }
    if (const auto [ux, uy] = toUi(x, y); const auto clicked = screen_.mouse(ux, uy, down_, static_cast<double>(ts2::platform::ticksNs()) / 1e9)) {
        windowClicked(*clicked);
    }
}

void Game::windowClicked(int window) {
    if (createSim_) {
        createSimClicked(window);
        return;
    }
    if (colleges_.isOpen()) {
        collegeClicked(window);
        return;
    }
    if (welcome_.clicked(screen_, window)) {
        welcome_.close(screen_);
        return;
    }
    if (storyAlbum_.isOpen()) {
        storyAlbum_.clicked(screen_, window);
        return;
    }
    if (hoodMessage_.clicked(screen_, window)) {
        hoodMessage_.close(screen_);
        return;
    }
    if (placeLotDialog_.isOpen()) {
        answerPlaceLotDialog(placeLotDialog_.clicked(screen_, window));
        return;
    }
    if (const auto button = bulldozeAsk_.clicked(screen_, window)) {
        answerBulldoze(*button == kYesButton);
        return;
    }
    if (const auto button = moveInAsk_.clicked(screen_, window)) {
        answerMoveIn(*button == kYesButton);
        return;
    }
    if (const auto button = errorBox_.clicked(screen_, window)) {
        answerObjectError(*button);
        return;
    }
    if (const auto answer = quitBox_.clicked(screen_, window)) {
        // On the save question No quits too, and Yes saves first, as in the game.
        const bool quit = *answer == app::QuitBox::Answer::Yes || (*answer == app::QuitBox::Answer::No && quitBox_.asksSave());
        const bool leaving = quitBox_.leaving();
        const bool saving = *answer == app::QuitBox::Answer::Yes && quitBox_.asksSave();
        closeQuitBox();
        const auto finish = [this, quit, leaving] {
            if (leaving) {
                // The same for leaving the lot: Yes and No leave, Cancel stays.
                if (quit && inLot_) {
                    leaveFor(leaveTo_);
                } else {
                    leaveToCollege_.reset();
                    collegesAfterLot_.clear();
                }
                leaveTo_.reset();
                return;
            }
            if (quit) {
                ts2::diag::step("quitting (quit box)");
                running_ = false;
            }
        };
        // A save that fails leaves the player in the lot, so a session is never lost without a word.
        if (saving && inLot_) {
            saveLotShown([this, finish](const std::string& problem) {
                if (!problem.empty()) {
                    ts2::diag::error("the lot could not be saved: " + problem);
                    leaveTo_.reset();
                    leaveToCollege_.reset();
                    collegesAfterLot_.clear();
                    return;
                }
                finish();
            });
            return;
        }
        finish();
        return;
    }
    const std::uint32_t id = screen_.id(window);
    ts2::diag::info(std::format("clicked 0x{:08x}", id));
    if (inNeighborhood_ && !screen_.visible(menu_)) {
        // The chooser, but not while a lot is loading: it reads this neighborhood.
        const auto action = hoodUi_.clicked(window);
        drawMissingBinPictures();
        if (action == app::NeighborhoodUi::Action::Quit) {
            openQuitBox();
        } else if (action == app::NeighborhoodUi::Action::DayNight) {
            toggleNight();
        } else if (action == app::NeighborhoodUi::Action::GraphicsOptionChanged) {
            lotUi_.graphicsOptions().takeSettings(hoodUi_.graphicsOptions());
            applyGraphicsOptions();
            applyDisplayOptions();
        } else if (action == app::NeighborhoodUi::Action::AudioOptionChanged) {
            lotUi_.audioOptions().takeSettings(hoodUi_.audioOptions());
            applyAudioOptions();
        } else if (action == app::NeighborhoodUi::Action::GameOptionChanged) {
            // A lot reads the Lot View Options when it opens. Camera Rotation turns the camera the new way at once.
            lotUi_.gameOptions().takeSettings(hoodUi_.gameOptions());
            sims1Turn_ = lotUi_.gameOptions().flag("rotateCameraSims1Mode", sims1Turn_);
            if (hoodHighImposters() != highImposters_) {
                startImposterBaker(!highImposters_);
            }
        } else if (action == app::NeighborhoodUi::Action::MainMenu && !lotBuilding_.valid()) {
            // The game keeps placed decorations through Main Menu. When it writes them is not known
            // yet, so they are written here.
            saveDecorations();
            showChooser();
        } else if (action == app::NeighborhoodUi::Action::ReturnToMain && !collegeMaking_.valid() && !hoodRefreshing_.valid() &&
                   openHood_ < hoods_.size()) {
            // Return runs the game's neighborhood save, as leaving a lot does. It writes the Sims'
            // files, the main neighborhood and the sub-neighborhood again, but only the decorations
            // placed here change, as every other neighborhood change is saved when it is made.
            saveDecorations();
            chosen_ = openHood_;
            openNeighborhood();
        } else if (action == app::NeighborhoodUi::Action::CollegeChooser && !collegeMaking_.valid()) {
            openCollegeChooser();
        } else if (action == app::NeighborhoodUi::Action::CreateFamily && !lotBuilding_.valid() && !loading(lotSimBuilding_) && !hoodRefreshing_.valid() &&
                   !collegeMaking_.valid()) {
            enterCreateSim();
        } else if (action == app::NeighborhoodUi::Action::EnterLot && !lotBuilding_.valid() && !loading(lotSimBuilding_) && !hoodRefreshing_.valid() &&
                   !collegeMaking_.valid()) {
            const std::uint32_t lot = hoodUi_.lotToEnter();
            hoodUi_.hideCard();
            enterLot(lot);
        }
    } else {
        menuClicked(window, id);
    }
}

void Game::showSprites(double seconds, bool scene) {
    for (const int t : screen_.takeChangedTextures()) {
        unsent_.insert(t);
    }
    thread_local std::vector<ts2::render::Sprite> shown;
    sprites(screen_, seconds, uiScale_, shown);
    std::vector<int> send;
    for (const auto& sprite : shown) {
        if (unsent_.erase(sprite.texture)) {
            send.push_back(sprite.texture);
        }
    }
    constexpr std::size_t kSpare = 16;
    for (std::size_t i = 0; i < kSpare && !unsent_.empty(); ++i) {
        send.push_back(*unsent_.begin());
        unsent_.erase(unsent_.begin());
    }
    std::erase_if(send, [&](int t) { return screen_.textures()[static_cast<std::size_t>(t)].width == 0; });
    staged_.clear();
    staged_.reserve(send.size());
    std::vector<std::pair<int, const ts2::scene::Image*>> upload;
    // The screen keeps only what its mouse tests read, as nothing uploads a picture twice.
    for (const int t : send) {
        auto px = screen_.takePixels(t);
        staged_.push_back({px.width, px.height, std::move(px.rgba)});
        upload.emplace_back(t, &staged_.back());
    }
    renderer_.setSprites(upload);
    renderer_.setSpriteScale(uiScale_);
    renderer_.showSprites(shown, scene);
}

// A frame that took long is what a tester sees as a stutter: where it happened, at most one line
// every 10 seconds. The timing report goes to the log as often.
void Game::reportFrame(std::uint64_t now) {
    constexpr double kSlowFrameMs = 100;
    constexpr std::uint64_t kLogGapNs = 10'000'000'000;
    if (const double ms = static_cast<double>(now - lastFrame_) / 1e6; ms > kSlowFrameMs && (lastSlowFrame_ == 0 || now - lastSlowFrame_ > kLogGapNs)) {
        lastSlowFrame_ = now;
        const std::string where = inLot_ ? std::format("in lot {}", enteredLot_) : inNeighborhood_ ? "in the neighborhood" : "in the menu";
        ts2::diag::warning(std::format("slow frame: {:.0f} ms {}", ms, where));
    }
    if (ts2::diag::timingsOn() && now - lastTimings_ > kLogGapNs) {
        lastTimings_ = now;
        ts2::diag::info("timings:\n" + ts2::diag::takeTimings());
    }
}

// A background job's result once it's done. One that failed (a broken lot or neighborhood file)
// is reported and leaves everything as it was. When taking a picture, it ends the program instead.
template <typename T>
std::optional<T> Game::finished(std::future<T>& job, const char* what) {
    if (!job.valid() || loading(job)) {
        return std::nullopt;
    }
    try {
        return job.get();
    } catch (const std::exception& ex) {
        ts2::diag::error(std::format("couldn't load the {}: {}", what, ex.what()));
        if (!options_.shot.empty()) {
            throw;
        }
        return std::nullopt;
    }
}

// The picture the options ask for, of the neighborhood or lot just opened, after the clicks
// asked for. False while it waits for the Sims or for the lot to play on.
bool Game::takePicture() {
    // In the neighborhood the clicks go to its panels, as a player's would.
    if (inNeighborhood_ && !inLot_ && !options_.uiClicks.empty() && !uiClicked_) {
        uiClicked_ = true;
        for (const auto& [wx, wy, kind] : options_.uiClicks) {
            const auto [cx, cy] = toUi(static_cast<float>(wx), static_cast<float>(wy));
            screen_.mouse(cx, cy, true, 0);
            if (const auto clicked = screen_.mouse(cx, cy, false, 0)) {
                windowClicked(*clicked);
            }
        }
        showSprites(static_cast<double>(ts2::platform::ticksNs()) / 1e9, true);
        // The next frame shows what the clicks changed in the neighborhood (a tool's highlight).
        return false;
    }
    // A neighborhood being built again (a new Water) is waited for.
    if (hoodRefreshing_.valid()) {
        return false;
    }
    if (inLot_ && !options_.uiClicks.empty() && !uiClicked_) {
        uiClicked_ = true;
        clickPanels();
        showSprites(static_cast<double>(ts2::platform::ticksNs()) / 1e9, true);
    }
    // The mouse resting on the lot (--hover) is picked up by the next frame, once the Sims are there.
    if (inLot_ && options_.hoverX >= 0 && !lotHovered_) {
        if (lotLife_ && householdShown_) {
            lotHovered_ = true;
            hoverAt_ = {static_cast<float>(options_.hoverX), static_cast<float>(options_.hoverY)};
        }
        return false;
    }
    // The ground click waits for the Sims to come to life.
    if (inLot_ && options_.groundClick && !groundClicked_ && !lotLife_) {
        return false;
    }
    if (inLot_ && options_.groundClick && !groundClicked_) {
        groundClicked_ = true;
        const auto [gx, gy, choice] = *options_.groundClick;
        if (openGroundMenu(static_cast<float>(gx), static_cast<float>(gy)) && choice >= 0) {
            if (static_cast<std::size_t>(choice) < pieMenu_.choices().size()) {
                lotLife_->choose(pieObject_, pieMenu_.choices()[static_cast<std::size_t>(choice)]);
            }
            pieMenu_.close();
        }
        showSprites(static_cast<double>(ts2::platform::ticksNs()) / 1e9, true);
    }
    // The object menu choice waits for the Sims to come to life too.
    if (inLot_ && options_.choose && !menuChoiceMade_) {
        if (!lotLife_) {
            return false;
        }
        menuChoiceMade_ = true;
        const auto object = static_cast<std::uint32_t>((*options_.choose)[0]);
        const auto choices = lotLife_->pieMenu(object);
        if (const auto at = static_cast<std::size_t>((*options_.choose)[1]); (*options_.choose)[1] >= 0 && at < choices.size()) {
            lotLife_->choose(object, choices[at]);
        }
    }
    // The asked view holds while the scene runs, so effects turned to the camera face it in the picture.
    if (options_.view) {
        orbit_.yaw = orbit_.yawGoal = (*options_.view)[0];
        orbit_.pitch = (*options_.view)[1];
        orbit_.distance = (*options_.view)[2];
        orbit_.previous.reset();  // drawn exactly there, not blended from the last step
    }
    if ((inLot_ || inNeighborhood_) && options_.runSeconds > 0) {
        if (!runStarted_) {
            runStarted_ = ts2::platform::ticksNs();
        }
        const double ran = secondsSince(*runStarted_);
        while ((inLot_ || inNeighborhood_) && timedClicksDone_ < options_.timedClicks.size() && options_.timedClicks[timedClicksDone_][0] <= ran) {
            const auto& click = options_.timedClicks[timedClicksDone_++];
            const auto [cx, cy] = toUi(static_cast<float>(click[1]), static_cast<float>(click[2]));
            leftClickPanel(cx, cy);
        }
        while ((inLot_ || inNeighborhood_) && timedMouseDone_ < options_.timedMouse.size() && options_.timedMouse[timedMouseDone_][0] <= ran) {
            const auto& m = options_.timedMouse[timedMouseDone_++];
            pf::Event e;
            const int kind = static_cast<int>(m[1]);
            e.type = kind == 0 ? pf::Event::Type::MouseDown : kind == 2 ? pf::Event::Type::MouseUp : pf::Event::Type::MouseMotion;
            e.button = pf::MouseButton::Left;
            e.x = static_cast<float>(m[2]);
            e.y = static_cast<float>(m[3]);
            if (kind == 1 && (mouseHeld_ & (1u << static_cast<unsigned>(pf::MouseButton::Left))) != 0) {
                e.buttons = static_cast<std::uint8_t>(1u << static_cast<unsigned>(pf::MouseButton::Left));
            }
            if (kind == 3) {
                e.type = pf::Event::Type::Text;
                e.text = std::string(1, static_cast<char>(std::clamp(m[2], 32.0, 126.0)));
            }
            scriptedMouse_ = true;
            handleEvent(e);
            scriptedMouse_ = false;
        }
        if (ran < options_.runSeconds) {
            return false;
        }
    }
    if (inLot_ && options_.saveLot && !lotSaved_) {
        lotSaved_ = true;
        if (const std::string problem = saveLot(); !problem.empty()) {
            ts2::diag::error("the lot could not be saved: " + problem);
        }
    }
    if (inLot_ && options_.runSeconds > 0) {
        // The mouse rests where it was asked to again, as if for a second, so tips of what the
        // lot shows by now are in the picture.
        const double nowSeconds = static_cast<double>(ts2::platform::ticksNs()) / 1e9;
        for (const auto& [wx, wy, kind] : options_.uiClicks) {
            const auto [cx, cy] = toUi(static_cast<float>(wx), static_cast<float>(wy));
            // An appearance editor a script opened during the run takes the clicks asked for.
            if (kind == 0 && changeAppearance_.isOpen()) {
                screen_.mouse(cx, cy, true, nowSeconds);
                if (const auto clicked = screen_.mouse(cx, cy, false, nowSeconds)) {
                    if (const auto ok = changeAppearance_.clicked(screen_, *clicked)) {
                        answerChangeAppearance(*ok);
                    }
                }
                continue;
            }
            if (kind == 0 && planOutfit_.isOpen()) {
                screen_.mouse(cx, cy, true, nowSeconds);
                if (const auto clicked = screen_.mouse(cx, cy, false, nowSeconds)) {
                    if (const auto ok = planOutfit_.clicked(screen_, *clicked)) {
                        answerPlanOutfit(*ok);
                    }
                }
                continue;
            }
            if (kind == 2) {
                screen_.mouse(cx, cy, false, nowSeconds - 1);
                lotUi_.mouseMoved(cx, cy);
            }
        }
        showSprites(nowSeconds, true);
    }
    // The water's ripples and the plumbobs move with time: a picture shows them at time 0, so it repeats.
    renderer_.setTime(0);
    if (inNeighborhood_) {
        placePlumbobs(hoodShownAt_);
    }
    if (!renderer_.drawToFile(viewCamera(), static_cast<unsigned>(width_), static_cast<unsigned>(height_), options_.shot)) {
        throw std::runtime_error("couldn't save the picture");
    }
    ts2::diag::info("wrote " + ts2::diag::utf8(options_.shot));
    return true;
}

// The clicks on the lot's panels the options ask for before the picture.
void Game::clickPanels() {
    for (const auto& [wx, wy, right] : options_.uiClicks) {
        const auto [cx, cy] = toUi(static_cast<float>(wx), static_cast<float>(wy));
        if (right == 2) {
            // A second before the picture, so a tip that shows after a while and hides 3 s later is in it.
            screen_.mouse(cx, cy, false, static_cast<double>(ts2::platform::ticksNs()) / 1e9 - 1.0);
            lotUi_.mouseMoved(cx, cy);
            lifetimeBenefits_.mouseAt(screen_, cx, cy);
            secondaryAspiration_.mouseAt(screen_, cx, cy);
        } else if (right != 0) {
            if (const auto button = screen_.buttonAt(cx, cy); button && lotLife_) {
                lotAction(lotUi_.rightClicked(*button, *lotLife_, false));
            }
        } else {
            leftClickPanel(cx, cy);
        }
        // The picture is taken before the next frame would bring the puck up to date.
        lotUi_.showStoreyLimits(lotView_.canGoUp(), lotView_.canGoDown());
        lotUi_.showCeilings(lotView_.view.ceilings);
        if (lotLife_) {
            lotUi_.showLife(*lotLife_);
        }
    }
}

// A left click on the lot's panels at a point of the UI.
void Game::leftClickPanel(int cx, int cy) {
    // The mouse is there first, and the press reaches the lot's interface before the click, as with
    // a real mouse.
    if (lotLife_) {
        lotUi_.mouseMoved(cx, cy);
        lotUi_.mouseButton(cx, cy, true, *lotLife_);
    }
    screen_.mouse(cx, cy, true, 0);
    if (const auto clicked = screen_.mouse(cx, cy, false, 0)) {
        if (changeAppearance_.isOpen()) {
            if (const auto ok = changeAppearance_.clicked(screen_, *clicked)) {
                answerChangeAppearance(*ok);
            }
            return;
        }
        if (planOutfit_.isOpen()) {
            if (const auto ok = planOutfit_.clicked(screen_, *clicked)) {
                answerPlanOutfit(*ok);
            }
            return;
        }
        if (lifetimeBenefits_.isOpen()) {
            lifetimeBenefitsClicked(*clicked);
            return;
        }
        if (familyTree_.isOpen()) {
            familyTreeClicked(*clicked);
            return;
        }
        if (quitBox_.isOpen() || colleges_.isOpen() || inNeighborhood_) {
            windowClicked(*clicked);
        } else if (chooserOpen()) {
            menuClicked(*clicked, screen_.id(*clicked));
        } else {
            lotAction(lotUi_.clicked(*clicked));
            if (lotUi_.takeLifetimeTreeClicked()) {
                openLifetimeBenefits();
            }
            if (lotUi_.takeFamilyTreeClicked()) {
                openFamilyTree();
            }
        }
    }
    if (lotLife_) {
        lotUi_.mouseButton(cx, cy, false, *lotLife_);
    }
}

} // namespace app

int runMenu(const std::filesystem::path& install, const std::filesystem::path& shaders, const MenuOptions& options) {
    ts2::diag::info("loading the game's UI");
    ts2::content::UiData data(install);
    ts2::ui::Fonts fonts(install);
    // The cheat window's output asks Windows for a typewriter font, as the game's does. Lucida
    // Console at 10 pixels has the game's character width.
    if (const auto system = ts2::paths::systemFontsFolder(); !system.empty()) {
        (void)fonts.addStyle("CheatConsole = \"Lucida Console\", \"10\", \"\", 0x00000000", system / "lucon.ttf");
    }
    ts2::diag::info(std::format("{} UI and text packages, {} font faces", data.packageCount(), fonts.faceCount()));

    const int width = options.width, height = options.height;
    pf::WindowOptions windowOptions;
    windowOptions.title = "NeoTS2";
    windowOptions.width = width;
    windowOptions.height = height;
    windowOptions.resizable = false;
    windowOptions.highDensity = false;
    // Shown once it has its saved size and a first frame drawn (see Game::run), so it never flashes
    // at its first size.
    windowOptions.hidden = true;
    windowOptions.fitScreen = options.fitScreen && options.shot.empty();
    std::unique_ptr<pf::Window> window;
    {
        const auto rendererOwner = app::openRenderer(window, options.backend, windowOptions, shaders, !options.shot.empty());
        ts2::render::IRenderer& renderer = *rendererOwner;
        // The window can come smaller than asked (SDL 1.2 keeps it on the screen): the game is laid out for the one it has.
        MenuOptions sized = options;
        int actualWidth = 0, actualHeight = 0;
        // Unless told otherwise, the window opens as the Graphics options last left it.
        if (options.shot.empty()) {
            const auto saved = app::GraphicsOptionsPanel::savedDisplay(options.user);
            if (!options.uiScaleGiven) {
                sized.uiScale = saved.uiScale;
            }
            if (saved.fullscreen) {
                ts2::platform::setFirstWindowFullscreen(true);
            } else if (saved.width > 0 && !options.sizeGiven && !options.fitScreen) {
                ts2::platform::resizeFirstWindow(saved.width, saved.height);
            }
        }
        window->size(actualWidth, actualHeight);
        if (actualWidth > 0 && actualHeight > 0) {
            sized.width = actualWidth;
            sized.height = actualHeight;
        }
        renderer.setBumpMapping(options.bumpMapping);
        renderer.setFloorAndWallNormalMapping(options.wallBumps);
        ts2::diag::info(std::format("drawing with {} in a {} x {} window", renderer.device(), sized.width, sized.height));
        ts2::diag::setTimings(options.timings);
        // What shows around the menu: the game's dark blue (as the game shows it).
        renderer.setClearColor(1 / 255.f, 35 / 255.f, 62 / 255.f);
        {
            app::Game game(data, fonts, renderer, install, sized);
            game.run();
            // Loads still running are waited for as the game goes. The window goes first so that
            // quitting doesn't look frozen meanwhile. Normal closing takes a second or two.
            window->hide();
            app::crash::watchClosing(kMaxClosingSeconds);
            if (ts2::diag::timingsOn()) {
                ts2::diag::info("timings:\n" + ts2::diag::takeTimings());
            }
        }
    }
    return 0;
}
