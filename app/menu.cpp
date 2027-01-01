#include "menu.hpp"
#include "game.hpp"
#include "game_shared.hpp"
#include "crash_handler.hpp"
#include "cursors.hpp"
#include "diagnostics.hpp"
#include "first_load.hpp"
#include "lot_ui.hpp"
#include "lot_view.hpp"
#include "message_box.hpp"
#include "names.hpp"
#include "neighborhood.hpp"
#include "neighborhood_ui.hpp"
#include "open_renderer.hpp"
#include "orbit.hpp"
#include "sims_in_view.hpp"

#include "content/downloads.hpp"
#include "content/install.hpp"
#include "content/neighborhood.hpp"
#include "content/ui_data.hpp"
#include "content/user_props.hpp"
#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "formats/reia.hpp"
#include "paths/game_folders.hpp"
#include "platform/platform.hpp"
#include "scene/assets.hpp"
#include "scene/pick.hpp"
#include "settings/screen_choice.hpp"
#include "sim/selection.hpp"
#include "ui/fonts.hpp"
#include "ui/screen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pf = ts2::platform;

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11;
constexpr std::uint32_t kMainMenu = 0x49001017;
constexpr std::uint32_t kNeighborhoodTile = 0x49001018;
constexpr std::uint32_t kTilePicture = 0x000000a1, kTileName = 0x000000a5;
constexpr std::uint32_t kTileButton = 0x000000a2, kTileNameBox = 0x000000b3;
constexpr std::uint32_t kPlusPicture = 0xCCC29095, kPlusTip = 0x00860032;  // Create Custom Neighborhood, a string id, leakcheck: ok
constexpr std::size_t kTileNameCharacters = 30;  // the name box's maxtext
constexpr std::uint32_t kPlumbob = 0x00000abc, kAnimationConstants = 0x8d9df6d4;
constexpr std::uint32_t kNoDescription = 0x00860034;  // a string id, leakcheck: ok
constexpr std::uint32_t kPreview = 0x49001021;

// The preview's sub-neighborhood buttons. A vacation button counts every vacation type.
struct SubHoodButton {
    int pack;
    std::uint32_t id;
    std::int32_t type;
};

constexpr std::size_t kDescriptionCharacters = 1000;  // the description box's maxtext
constexpr SubHoodButton kSubHoodButtons[] = {{1, 0x00002007, 2}, {2, 0x00002008, 3}, {3, 0x00002009, 4}, {10, 0x00002010, 5}};

// The last shown child with this id. A pack's button has a hidden copy for when it isn't installed,
// and the picture's frame shares the shopping button's id.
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
constexpr int kTileGap = 4;  // between neighborhood tiles

// The window pixel of a point of the scene, none behind the camera.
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
    // Kept to what an int holds, against a broken camera.
    if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 1e6f || std::abs(y) > 1e6f) {
        return std::nullopt;
    }
    return std::array<int, 2>{static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y))};
}

std::uint32_t liveCursor(const ts2::scene::Instance* under, bool usable, bool sim) {
    if (usable) {
        return sim ? app::Cursors::kLivePerson : app::Cursors::kLiveObjectAvailable;
    }
    if (under && under->object == 0 && (under->name == "terrain" || under->part == ts2::scene::Part::Floor)) {
        return app::Cursors::kLiveNothing;
    }
    return app::Cursors::kLiveObjectUnavailable;
}

// Keeps 800 x 600 UI pixels, or with `large` the 1024 x 768 that loaded panels of the usual layout need.
float uiScaleFor(int percent, int width, int height, bool large = false) {
    const float fit = large ? std::min(static_cast<float>(width) / ts2::content::UiData::kLargeWidth, static_cast<float>(height) / ts2::content::UiData::kLargeHeight)
                            : std::min(static_cast<float>(width) / ts2::settings::kMinScreenWidth, static_cast<float>(height) / ts2::settings::kMinScreenHeight);
    const float scale = std::max(large ? 0.0f : 1.0f, std::min(static_cast<float>(percent) / 100, fit));
    if (scale * 100 < static_cast<float>(percent)) {
        ts2::diag::info(std::format("the UI is drawn at {:.0f}% to fit the window", scale * 100));
    }
    return scale;
}

// Rounds one side of a quad to whole pixels. Outer edges round out, so the picture covers what is
// below it, and the picture stretches over the added part, as reading past its edge would show the
// next frame of a picture strip. Edges shared with another piece round to the nearest, so pieces
// neither overlap nor part.
void snapSide(float& a0, float& a1, float& t0, float& t1, bool joined0, bool joined1) {
    const float b0 = joined0 ? std::round(a0) : std::floor(a0), b1 = joined1 ? std::round(a1) : std::ceil(a1);
    if (a1 > a0) {
        const float perPixel = (t1 - t0) / (a1 - a0);
        const float s0 = joined0 ? t0 + (b0 - a0) * perPixel : t0, s1 = joined1 ? t1 + (b1 - a1) * perPixel : t1;
        t0 = s0;
        t1 = s1;
    }
    a0 = b0;
    a1 = b1;
}

void sprites(const ts2::ui::Screen& screen, double seconds, float scale, std::vector<ts2::render::Sprite>& out) {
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
        // Sharp text starts on a whole pixel, so the GPU doesn't blur it.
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
        s.texture = q.texture == ts2::ui::kSecondViewTexture ? ts2::render::kInsetTexture : q.texture;
        s.moving = q.moving;
        for (int k = 0; k < 4; ++k) {
            s.color[k] = q.color[static_cast<std::size_t>(k)];
        }
        out.push_back(s);
    }
}

// The filming cheats' effects on the view, none unless enablePostProcessing is on.
std::optional<ts2::render::FilmEffects> filmEffects(const ts2::sim::CheatProperties& cheats) {
    if (!cheats.postProcessing()) {
        return std::nullopt;
    }
    return ts2::render::FilmEffects{cheats.film.bloom, cheats.film.vignette, cheats.film.letterBox, cheats.film.grain};
}

// The game's own startup cheats come first, as they name exit and the other short forms.
void runStartupCheats(ts2::sim::CheatProperties& cheats, const std::vector<ts2::content::Product>& products, const std::filesystem::path& user) {
    std::vector<std::filesystem::path> files;
    if (auto shipped = ts2::content::newestDataFile(products, "Res/Config/globalStartup.cheat")) {
        files.push_back(std::move(*shipped));
    }
    if (!user.empty()) {
        files.push_back(user / "Config" / "userStartup.cheat");
    }
    ts2::sim::runStartupCheats(cheats, files);
}

} // namespace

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
    preview_ = screen_.load(kScripts, kPreview, menuX_, menuY_);
    screen_.setVisible(preview_, false);
    description_.attach(screen_, screen_.find(preview_, kPreviewDescription), kDescriptionCharacters);
    auto products = ts2::content::findProducts(install);
    installedPacks_ = ts2::content::installedPacksMask(products);
    cheats_.gameVersion = std::string("NeoTS2 v") + buildVersion();
    if (!options.user.empty()) {
        cheatConsole_.setHistoryFolder(options.user / "Config");
    }
    runStartupCheats(cheats_, products, options.user);
    constexpr std::uint32_t kSeasonsPack = 7;
    hoodUi_.setSeasonsInstalled((installedPacks_ & (1u << kSeasonsPack)) != 0);
    for (const auto& button : kSubHoodButtons) {
        subHoodTips_.push_back(screen_.tip(shownChild(screen_, preview_, button.id)));
    }
    sims1Turn_ = ts2::content::readUserProps(options.user).flag("rotateCameraSims1Mode").value_or(false);
    lotUi_.setFolders(data, install, std::move(products), options.user);
    lotUi_.designDialog().setBrushShown(options.colourWheel);
    customContentListed_ = ts2::content::customContentAllowed();
    lotUi_.setCoveringTextures([this](std::uint32_t guid, bool wall) -> std::optional<ts2::tga::Pixels> {
        auto image = assets_.get()->patternTexture(ts2::content::coveringPictureName(guid), wall);
        if (!image) {
            return std::nullopt;
        }
        return ts2::tga::Pixels{image->width, image->height, std::move(image->rgba)};
    });
    lotUi_.setGroundTextures([this](const std::string& texture) -> std::optional<ts2::tga::Pixels> {
        auto image = assets_.get()->texture(texture);
        if (!image) {
            return std::nullopt;
        }
        return ts2::tga::Pixels{image->width, image->height, std::move(image->rgba)};
    });
    hoodUi_.gameOptions().takeSettings(lotUi_.gameOptions());
    hoodUi_.graphicsOptions().takeSettings(lotUi_.graphicsOptions());
    hoodUi_.audioOptions().takeSettings(lotUi_.audioOptions());
    realisticShadows_ = lotUi_.graphicsOptions().display().realisticShadows;
    lampShadows_ = lotUi_.graphicsOptions().display().lampShadows;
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
    renderer_.setDetailedTrees(lotUi_.graphicsOptions().display().detailedTrees);
    renderer_.setAmbientOcclusion(ts2::content::kAmbientOcclusionStrengths[static_cast<std::size_t>(lotUi_.graphicsOptions().display().ambientOcclusion)]);
    renderer_.setAmbientOcclusionHalfSize(lotUi_.graphicsOptions().display().occlusionHalfSize);
    // Indexes the sounds now, so a lot opened later plays at once.
    ensureAudio();
    if (audio_ && options_.shot.empty()) {
        audio_->startMenuMusic();
    }
    screen_.setPressHandler([this](int window) { playPressSound(window); });
    screen_.setReleaseHandler([this](int window) {
        if (audio_) {
            (void)audio_->playUiId(screen_.releaseSound(window));
        }
    });
    if (!options_.playSound.empty() && audio_) {
        const double seconds = audio_->playName(options_.playSound);
        ts2::diag::info(seconds > 0 ? std::format("audio: played {} for {:.2f} s", options_.playSound, seconds)
                                    : std::format("audio: {} did not play", options_.playSound));
    }
}

void Game::setUpMenu() {
    screen_.setSize(uiWidth_, uiHeight_);
    screen_.setTextSharpness(uiScale_);
    menu_ = screen_.load(kScripts, kMainMenu, 0, 0);
    if (menu_ < 0) {
        throw std::runtime_error("the main menu's UI script is missing");
    }
    menuX_ = (uiWidth_ - screen_.width(menu_)) / 2;
    menuY_ = (uiHeight_ - screen_.height(menu_)) / 2;
    screen_.move(menu_, menuX_, menuY_);
    screen_.setVisible(screen_.find(menu_, kBackdrop), true);
    fitBackdrop();
    plumbob_ = screen_.find(menu_, kPlumbob);
    playPlumbob();
}

// Scaled to cover the screen, where the game leaves a border. The picture is 1024 x 768 inside a
// clear border 10 wide, cut with one pixel more so smoothing doesn't blend it in.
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

// 31 frames at 30 a second, by the clock.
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
    const int w = screen_.width(plumbob_);
    screen_.setImagePart(plumbob_, {w * frame, 0, w * (frame + 1), std::min(screen_.height(plumbob_), screen_.imageSize(plumbob_)[1])});
}

// How the game picks the two Sims is not known yet.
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
    // Whether the game starts the videos over on each page is not known yet.
    readVideos();
    playing_.resize(kPerPage);
    countPages();
}

void Game::countPages() {
    pages_ = static_cast<int>(hoods_.size()) / kPerPage + 1;
}

// The videos take about 100 MB, so they go while the menu is away.
void Game::readVideos() {
    for (const auto& hood : hoods_) {
        const auto path = hood.folder / (hood.folder.filename().u8string() + u8"_Neighborhood.reia");
        videos_.push_back(std::async(std::launch::async, [path] {
            std::ifstream in(path, std::ios::binary);
            return std::vector<std::uint8_t>{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        }).share());
    }
}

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
        const bool plus = n == hoods_.size();
        screen_.setVisible(tile, n <= hoods_.size());
        screen_.setVisible(screen_.find(tile, kTileName), !plus);
        screen_.setVisible(screen_.find(tile, kTileNameBox), !plus);
        if (plus) {
            screen_.setImage(screen_.find(tile, kTilePicture), kImages, kPlusPicture);
            screen_.setTip(screen_.find(tile, kTileButton), data_.text(kNeighborhoodText, kPlusTip));
        }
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
    leaveTileNames();
    const auto& hood = hoods_[chosen_];
    screen_.setText(screen_.find(preview_, kPreviewName), hood.name);
    description_.setText(screen_, hood.description.empty() ? data_.text(kNeighborhoodText, kNoDescription) : hood.description);
    if (auto picture = readImage(hood.thumbnail)) {
        screen_.setImage(screen_.find(preview_, kPreviewPicture), std::move(*picture));
    }
    // A pack's button is grey until the neighborhood has a sub-neighborhood of its kind. Its tip names
    // the neighborhood either way.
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
            return n.prefix == prefix && kind && n.pack == button.pack;
        });
        screen_.setEnabled(window, count > 0);
        if (b < subHoodTips_.size()) {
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
        // Frames build on the last, so a broken one stops the video.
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
    if (deleteHoodAsk_.isOpen()) {
        if (const auto button = deleteHoodAsk_.clicked(screen_, window)) {
            answerDeleteNeighborhood(*button == kYesButton);
        }
        return;
    }
    if (hoodMessage_.isOpen()) {
        if (hoodMessage_.clicked(screen_, window)) {
            hoodMessage_.close(screen_);
        }
        return;
    }
    if (newNeighborhood_.isOpen()) {
        newNeighborhoodAnswer(newNeighborhood_.clicked(screen_, window));
        return;
    }
    if (hoodMaking_.valid()) {
        return;
    }
    const auto tile = std::find(tiles_.begin(), tiles_.end(), screen_.parent(window));
    if (subHoods_.isOpen()) {
        subHoodAnswer(subHoods_.clicked(screen_, window));
        return;
    }
    if (screen_.visible(preview_)) {
        if (id == kPreviewClose || id == kPreviewPlay) {
            leavePreviewDescription();
        }
        if (id == kPreviewClose) {
            screen_.hideDialog(preview_);
            screen_.setModal(-1);
        } else if (id == kPreviewPlay && inLot_) {
            screen_.hideDialog(preview_);
            screen_.setModal(-1);
            closeChooser();
            askToLeave(chosen_);
        } else if (id == kPreviewDelete) {
            askToDeleteNeighborhood();
        } else if (id == kPreviewPlay) {
            openNeighborhood();
        } else if (const auto button = std::ranges::find(kSubHoodButtons, id, &SubHoodButton::id);
                   button != std::end(kSubHoodButtons) && window == shownChild(screen_, preview_, id)) {
            openSubHoodChooser(static_cast<std::uint32_t>(button->type));
        }
    } else if (id == kChooserClose && chooserOpen()) {
        closeChooser();
    } else if (id == kChooserQuit && chooserOpen()) {
        closeChooser();
        openQuitBox();
    } else if (id == kQuit) {
        openQuitBox();
    } else if (id == kNext && page_ + 1 < pages_) {
        leaveTileNames();
        ++page_;
        showPage();
    } else if (id == kPrevious && page_ > 0) {
        leaveTileNames();
        --page_;
        showPage();
    } else if (id == kTileButton && tile != tiles_.end()) {
        // A second click opens the neighborhood without the preview. The tiles' own wait is not
        // known yet, so it is the lots'.
        const auto index = static_cast<std::size_t>(page_ * kPerPage + (tile - tiles_.begin()));
        if (index == hoods_.size()) {
            clickedTile_.reset();
            openNewNeighborhood();
            return;
        }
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

// Starts tracking the Sim, or stops when it is tracked already.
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

// Ends any tracking. False for a Sim that isn't on the lot.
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

// A Sim indoors brings the view to its storey, one outside only when the view is below it.
void Game::showSimStorey(const ts2::sim::SimObject& object) {
    if (object.level <= 0 || object.x == ts2::sim::kOffLot || object.y == ts2::sim::kOffLot) {
        return;
    }
    const int storey = lotView_.ground + object.level - 1;
    // Positions are in 1/65536 tiles.
    const float x = static_cast<float>(object.x) / 65536, y = static_cast<float>(object.y) / 65536;
    // A fenced yard is a room but still outside.
    const auto& rooms = lotLife_->simulation().world().rooms();
    const ts2::sim::RoomInfo* room = rooms.room(rooms.roomAtPosition(object.level - 1, x, y));
    const bool indoors = room != nullptr && room->layerRegion[0] > 0;
    if (indoors || lotView_.view.level < storey) {
        lotView_.changeLevel(storey - lotView_.view.level, orbit_);
    }
}

void Game::followSimStorey() {
    if (cutsceneView_) {
        return;  // the scene shows its own storey
    }
    if (const auto* object = orbit_.subject && lotLife_ ? lotLife_->simulation().world().find(trackedSim_) : nullptr) {
        showSimStorey(*object);
    }
}

// A Sim's joint as last posed, or its root_trans when the rig lacks it. None off the lot.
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

// The neighborhood's Day/Night Toggle.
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
                                                             terrain->tileSize, now.terrain, terrain->plantShades);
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
    unsavedNight_ = {openPackage_, times.atNight};
}

// Sims 1 Style swaps the turn arrows.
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

// As in the original, only in full screen. Windows over the view don't stop it.
void Game::updateEdgeScroll() {
    int width = 0, height = 0;
    pf::firstWindowSize(width, height);
    const bool ownView = inLot_ ? !createSim_ && !cutsceneView_ : inNeighborhood_ && !hoodFlight_;
    const bool on = ownView && !freeCam_ && !turnFrom_ && options_.shot.empty() && width > 0 && height > 0 && pf::firstWindowFullscreen() &&
                    pf::firstWindowFocused() && pf::mouseFocus() != nullptr && lotUi_.gameOptions().flag("edgeScrolling", true);
    if (on) {
        float x = 0, y = 0;
        pf::mousePosition(x, y);
        orbit_.edgeScroll.look(x * static_cast<float>(width_) / static_cast<float>(width), y * static_cast<float>(height_) / static_cast<float>(height),
                               static_cast<float>(width_), static_cast<float>(height_), pf::firstWindowDisplayScale());
    } else {
        orbit_.edgeScroll.stop();
    }
    constexpr std::uint32_t kArrows[3][3] = {{app::Cursors::kScrollUpLeft, app::Cursors::kScrollUp, app::Cursors::kScrollUpRight},
                                             {app::Cursors::kScrollLeft, 0, app::Cursors::kScrollRight},
                                             {app::Cursors::kScrollDownLeft, app::Cursors::kScrollDown, app::Cursors::kScrollDownRight}};
    const auto& way = orbit_.edgeScroll.way();
    if (hoodDrift_ && way != app::EdgeScroll::Way{}) {
        hoodDrift_->interrupt();
    }
    cursors_.setOver(kArrows[static_cast<int>(way[1]) + 1][static_cast<int>(way[0]) + 1]);
}

void Game::moveWorldTip(std::uint64_t now) {
    // A tip shown this frame is newer than `now`.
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

void Game::moveLotCamera(float dt) {
    if (freeCam_) {
        if (!dialogHoldsFreeCamera()) {
            freeCameraLook();
            // The game's free camera checks its corners half a tile out, at half their height.
            freeCam_->run(
                dt,
                [&](float x, float y, std::array<float, 4>& corners, unsigned& counter) {
                    return cameraHeight_.groundBelow(lot_, lotVisible_, lotPlace_, x, y, corners, counter, 0.5f, 0.5f);
                },
                keepNearLot(freeCam_->constraintWidth()));
        }
        lotView_.view.facing = freeCam_->facing();
    } else {
        puckCamera();
        orbit_.keysTaken = cheatConsole_.takesKeys();
        orbit_.cameraHeld = dialogOpen() || cutsceneView_;
        orbit_.gamePixel = pf::firstWindowDisplayScale();
        app::orbitStep(orbit_, dt, width_, height_, [&] { cameraHeight_.apply(orbit_, lot_, lotVisible_, lotPlace_, lotView_.view.level); });
        lotView_.view.facing = orbit_.facing();
    }
    if (lotUi_.trackedCardLeft()) {
        orbit_.subject = nullptr;
    }
    lotUi_.showTracked(orbit_.subject ? trackedSim_ : 0);
    const auto camera = viewCamera();
    const auto eye = camera.eye;
    if (cutsceneCamera_) {
        const float x = camera.target[0] - eye[0], y = camera.target[1] - eye[1], length = std::hypot(x, y);
        lotView_.view.facing = length > 0 ? std::array<float, 2>{x / length, y / length} : lotView_.view.facing;
    }
    float at[3] = {eye[0], eye[1], eye[2]};
    lotPlace_.rigidInverse().apply(at, true);
    lotView_.view.eyeHeight = at[2];
    lotView_.view.eye = std::array<float, 2>{eye[0], eye[1]};  // the placed lot's walls are in the neighborhood's frame
    if (lotLife_) {
        if (const auto* sim = lotLife_->simulation().world().find(lotLife_->selected())) {
            lotView_.seeSim(*sim, lot_, {at[0], at[1], at[2]});
        }
    }
    fadeProps({at[0], at[1], at[2]});
}

bool Game::toolLights() const {
    return buyTool_ == app::LotUi::Tool::Sledgehammer || buyTool_ == app::LotUi::Tool::Eyedropper;
}

void Game::updateHand(const std::vector<std::uint8_t>& shown) {
    // Leaving the mode puts down what the hand holds, or puts it back when it can't stand there.
    // Live mode drops the undo history.
    const bool opened = lotUi_.mode() != handMode_;
    const bool handMode = lotUi_.handMode() && !opened;
    handMode_ = lotUi_.mode();
    if (lotLife_ && (lotUi_.buyOrBuild() || lotUi_.inventoryHand())) {
        const auto& now = lotLife_->limits();
        if (opened || now.dorm != cheats_.get(ts2::sim::kDormLimit) || now.apartment != cheats_.get(ts2::sim::kApartmentLimit) ||
            now.building != cheats_.get(ts2::sim::kApartmentBuildingLimit)) {
            lotLife_->setLimits(ts2::sim::buildLimits(lotLife_->simulation(), cheats_));
            lotUi_.setLimits(lotLife_->limits());
        }
        if (opened && lotUi_.buyOrBuild() && lotLife_->limits().apartments()) {
            (void)lotLife_->simulation().askGlobalTree("CT - EP8 - Gametips - Build Buy Mode", {});
        }
        if (lotUi_.takeFirstSubsortOpened() && lotLife_->limits().apartments()) {
            (void)lotLife_->simulation().askGlobalTree("CT - EP8 - Gametips - Paintings", {});
        }
    }
    if (!buyHand_.carrying() || buyHand_.buying()) {
        buyGrab_.reset();
    }
    // Modifier keys count only with no mouse button held.
    if (handMode && lotLife_ && !buyDragFrom_) {
        // Ctrl+Alt shares a wall, so it puts no copy away.
        const bool ctrl = ts2::platform::ctrlHeld(), alt = ts2::platform::altHeld();
        buyHand_.stash(*lotLife_, ctrl && (!alt || buyHand_.stashed()));
        buyHand_.shareWall(*lotLife_, ctrl && alt && !ts2::platform::keyHeld(ts2::platform::Key::Shift));
    }
    const bool lighting = toolLights();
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
        if (lotLife_ && !lotUi_.inventoryHand()) {
            lotLife_->inventoryCommit();
        }
    } else if (lotUi_.cartTab()) {
        buyHovered_ = 0;
    } else if (hoverAt_ && lotLife_ && !freeCam_) {
        hoverHand(shown);
    }
    if (buyTool_ != app::LotUi::Tool::Eyedropper || !lotUi_.buyOrBuild()) {
        showEyedropTip({}, {});
    }
    renderer_.setTileHighlight(smashLit_);
    lightRail(railLit_);
}

void Game::hoverHand(const std::vector<std::uint8_t>& shown) {
    const auto ray = screenRay(orbit_.camera(), width_, height_, (*hoverAt_)[0], (*hoverAt_)[1]);
    const auto& eye = orbit_.camera().eye;
    buyHovered_ = 0;
    if (buyHand_.stashed()) {
        const auto hit = lotPicker_.pick(lot_, shown, eye, ray, &lotPose_);
        const auto sale = hit ? lotLife_->handSale(hit->object) : std::nullopt;
        buyHovered_ = sale && lotLife_->isDoorOrWindow(sale->guid) ? hit->object : 0;
    } else if (buyHand_.carrying()) {
        // The held object keeps its distance from the mouse as when lifted.
        const auto under = buyGrab_ ? screenRay(orbit_.camera(), width_, height_, (*hoverAt_)[0] + buyGrabScreen_[0], (*hoverAt_)[1] + buyGrabScreen_[1])
                                    : ray;
        // A drag turn keeps the object in place.
        if (const auto at = buyDragFrom_ ? std::nullopt : app::BuyHand::floorPoint(lot_, shown, lotPicker_, eye, under, lot_.groundLevel)) {
            buyHand_.moved(*lotLife_, *at);
            if (const std::uint32_t sound = buyHand_.takeSound(); audio_ && sound != 0) {
                (void)audio_->playUiId(sound);
            }
            openStoreysOverColumn();
            buyFloor_ = at->point;
            if (buyGrab_) {
                const auto& g = *buyGrab_;
                const auto base = app::screenPoint(orbit_.camera(), width_, height_, at->point);
                const auto grabbed = app::screenPoint(orbit_.camera(), width_, height_, {at->point[0] + g[0], at->point[1] + g[1], at->point[2] + g[2]});
                buyGrabScreen_ = {base[0] - grabbed[0], base[1] - grabbed[1]};
            }
        }
    } else if (buyTool_ == app::LotUi::Tool::Wall || buyTool_ == app::LotUi::Tool::Floor || buyTool_ == app::LotUi::Tool::WallPaint ||
               buyTool_ == app::LotUi::Tool::Stairs || buyTool_ == app::LotUi::Tool::Railing || buyTool_ == app::LotUi::Tool::Platform || buyTool_ == app::LotUi::Tool::Roof ||
               buyTool_ == app::LotUi::Tool::GardenPlot || buyTool_ == app::LotUi::Tool::Awning ||
               buyTool_ == app::LotUi::Tool::RoofPattern || buyTool_ == app::LotUi::Tool::AutoRoof || buyTool_ == app::LotUi::Tool::RoofAngle || buyTool_ == app::LotUi::Tool::Level ||
               buyTool_ == app::LotUi::Tool::Sculpt || buyTool_ == app::LotUi::Tool::GroundPaint) {
        lotLife_->setDesignHovered(0);
    } else if (buyTool_ != app::LotUi::Tool::Hand) {
        hoverTool(shown, eye, ray);
    } else if (const auto hit = lotPicker_.pick(lot_, shown, eye, ray, &lotPose_); hit && lotLife_->handLiftable(hit->object)) {
        buyHovered_ = hit->object;
    }
}

void Game::hoverTool(const std::vector<std::uint8_t>& shown, const std::array<float, 3>& eye, const std::array<float, 3>& ray) {
    const auto hit = pickForTool(shown, eye, ray);
    const std::uint32_t object = hit ? hit->object : 0;
    // Staircase pieces (OBJD type 11 or 12) are left to the stairs tool, but these tools
    // take them.
    static constexpr int kStairTypes[] = {11, 12};
    const auto* piece = object != 0 ? lotLife_->simulation().world().find(static_cast<std::int16_t>(object)) : nullptr;
    const bool stairPiece = piece != nullptr && buyTool_ != app::LotUi::Tool::Design &&
                            std::find(std::begin(kStairTypes), std::end(kStairTypes), piece->definition.field(ts2::objd::field::kType)) != std::end(kStairTypes) &&
                            !lotLife_->partOfBuilding(object);
    // An apartment building keeps its walls, floors, fences and roofs.
    const bool built = !lotLife_->limits().apartments();
    const bool takes = object != 0 && (buyTool_ == app::LotUi::Tool::Design
                                           ? canDesign(object)
                                           : stairPiece || lotLife_->toolTakes(object, buyTool_ == app::LotUi::Tool::Sledgehammer));
    lotLife_->setDesignHovered(takes ? object : 0);
    smashLit_.reset();
    const std::array<float, 3> point = hit ? std::array<float, 3>{eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance,
                                                                  eye[2] + ray[2] * hit->distance}
                                           : std::array<float, 3>{};
    if (built && hit && object == 0 && buyTool_ == app::LotUi::Tool::Sledgehammer) {
        smashLit_ = smashHighlight(*hit, point);
    }
    // A fence's rail lights, an arch's pieces don't.
    railLit_.reset();
    if (built && hit && object == 0 && toolLights()) {
        if (const auto fence = fenceAt(*hit, point); fence && !assets_.get()->buildScripts().fenceArches.contains(fence->style)) {
            railLit_ = hit->instance;
        }
    }
    std::string tip;
    if (buyTool_ == app::LotUi::Tool::Eyedropper && hit) {
        if (stairPiece) {
            tip = lotLife_->objectName(piece->definition.guid());
        } else if (takes) {
            const auto guid = lotLife_->eyedropGuid(object);
            tip = guid ? lotLife_->objectName(*guid) : std::string{};
        } else if (const auto fence = built ? fenceAt(*hit, point) : std::nullopt) {
            tip = lotUi_.fenceName(fence->style);
        } else if (const auto awning = built ? awningAt(*hit, point) : std::nullopt) {
            tip = lotUi_.awningName(*awning);
        } else if (const auto* covering = eyedropCovering(*hit, point)) {
            smashLit_ = smashHighlight(*hit, point);
            tip = covering->name;
        }
    }
    showEyedropTip(tip, point);
}

void Game::updateBuildTools(const std::vector<std::uint8_t>& shown) {
    using Tool = app::LotUi::Tool;
    using Mouse = std::optional<std::array<float, 2>>;
    const auto ray = [&](Tool tool, const Mouse& mouse) -> std::optional<std::array<float, 3>> {
        if (!mouse || buyTool_ != tool || toolCancelled_) {
            return std::nullopt;
        }
        return screenRay(orbit_.camera(), width_, height_, (*mouse)[0], (*mouse)[1]);
    };
    updateWallTool(shown, ray(Tool::Wall, wallMouse_));
    updateFloorTool(shown, ray(Tool::Floor, floorMouse_));
    updatePaintTool(ray(Tool::WallPaint, paintMouse_));
    updateStairsTool(ray(Tool::Stairs, stairsMouse_));
    updateRailingTool(ray(Tool::Railing, railingMouse_));
    updatePlatformTool(shown, ray(Tool::Platform, platformMouse_));
    updatePlotTool(shown, ray(Tool::GardenPlot, plotMouse_));
    updateAwningTool(shown, ray(Tool::Awning, awningMouse_));
    updateRoofTool(shown, ray(Tool::Roof, roofMouse_));
    updateRoofAngleTool(ray(Tool::RoofAngle, roofMouse_));
    updateLevelTool(shown, ray(Tool::Level, levelScreenMouse_));
    updateSculptTool(shown, ray(Tool::Sculpt, sculptScreenMouse_));
    updateGroundPaintTool(shown, ray(Tool::GroundPaint, groundPaint_.mouse));
}

void Game::updateHover(const std::vector<std::uint8_t>& shown, std::uint64_t now) {
    if (!lotUi_.liveMode() || lotUi_.inventoryHand()) {
        clearSnowByCursor(std::nullopt);
        hovered_ = 0;
        hoveredSim_ = false;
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
        if (spotTipObject_ != 0 || spotTipShown_) {
            spotTipObject_ = 0;
            screen_.setSpotTip({});
            spotTipShown_.reset();
        }
    }
    // Only with no button held.
    if (hoverAt_ && lotLife_ && !freeCam_) {
        const auto ray = screenRay(orbit_.camera(), width_, height_, (*hoverAt_)[0], (*hoverAt_)[1]);
        const auto hit = lotPicker_.pick(lot_, shown, orbit_.camera().eye, ray, &lotPose_);
        const std::uint32_t object = hit ? hit->object : 0;
        const bool orders = lotLife_->takesOrders();
        hovered_ = orders && lotLife_->hoverable(object, mouseShift_) ? object : 0;
        if (hit) {
            const auto& eye = orbit_.camera().eye;
            hoveredPoint_ = {eye[0] + ray[0] * hit->distance, eye[1] + ray[1] * hit->distance, eye[2] + ray[2] * hit->distance};
        }
        hoveredSim_ = hovered_ != 0 && lotLife_->isSim(hovered_);
        liveCursor_ = orders ? liveCursor(hit ? &lot_.instances[hit->instance] : nullptr, hovered_ != 0, hoveredSim_)
                             : app::Cursors::kLiveObjectUnavailable;
        cursors_.show(liveCursor_);
        const bool seeThrough = snow_.byCursor && lotUi_.gameOptions().flag(app::GameOptionsPanel::kXRayCursor, true);
        clearSnowByCursor(seeThrough && hit && hit->object == 0 ? openGround(shown, ray) : std::nullopt);
        if (object == 0 && orders && tipOverNeighborLot((*hoverAt_)[0], (*hoverAt_)[1], now)) {
            spotTipObject_ = 0;
            liveCursor_ = app::Cursors::kLiveObjectAvailable;
            cursors_.show(liveCursor_);
        } else if (object != spotTipObject_ || object == 0) {
            spotTipObject_ = object;
            spotTipPoint_ = hoveredPoint_;
            const HoverTip tip = hoverTip(object);
            screen_.setSpotTip(tip.text, tip.picture);
            spotTipShown_ = tip.text.empty() ? std::nullopt : std::optional(now);
        }
        hoverAt_.reset();
    }
}

void Game::moveSpotTip(std::uint64_t now) {
    // It hides after 3 s, until the mouse has been on something else.
    constexpr std::uint64_t kSpotTipTimeoutNs = 3'000'000'000;
    if (spotTipShown_ && (freeCam_ || now - *spotTipShown_ >= kSpotTipTimeoutNs)) {
        screen_.setSpotTip({});
        spotTipShown_.reset();
    }
    moveWorldTip(now);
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
}

void Game::updatePortraits(std::uint64_t now) {
    const bool shooting = !options_.shot.empty();
    // Reading a picture back waits for the lot's textures, so they go first.
    if (!householdShown_ && ((!stepTaken_ && renderer_.uploaded()) || shooting)) {
        drawHousehold(now);
    }
    if (householdShown_ && lotLife_->selectableSims() != householdDrawn_) {
        drawHousehold(now);
    }
    if (householdShown_ && portraitRedraw_) {
        redrawPortrait(now);
    }
    if (householdShown_ && !portraitRedraw_) {
        portraitRedraw_ = lotLife_->takeStalePortrait();
    }
    if (householdShown_ && !lotUi_.portraitsWanted().empty()) {
        drawNeighborPortrait(now);
    }
}

// The game pauses once as the last Sim the player can select goes, only in Live mode.
void Game::pauseWithoutSims() {
    const bool any = !lotLife_->selectableSims().empty();
    if (std::exchange(hadSelectableSims_, any) && !any && lotUi_.liveMode() && !watchingCutscene() && !lotLife_->paused() &&
        !ts2::sim::keepsPlayGoing(lotLife_->simulation().world())) {
        lotLife_->setPaused(true);
        playerPaused_ = true;
    }
}

bool Game::playableSimHere() {
    return !lotLife_->selectableSims().empty() || ts2::sim::keepsPlayGoing(lotLife_->simulation().world());
}

std::optional<ts2::scene::objectfade::View> Game::objectFade() const {
    const auto& rig = freeCam_ ? freeRig_ : orbit_.rig;
    if (createSimView() || cutsceneCamera_ || !rig) {  // a cutscene's camera has its own (cutsceneFade)
        return std::nullopt;
    }
    ts2::scene::objectfade::View view;
    view.distance = rig->param("objectfadedistance", 0);
    view.falloff = rig->param("objectfadefalloff", 1);
    view.everyObject = rig->param("objectfadeallobjects", 0) > 0;
    if (!(view.distance > 0)) {
        return std::nullopt;
    }
    const auto camera = viewCamera();
    float length = 0;
    for (std::size_t k = 0; k < 3; ++k) {
        view.eye[k] = camera.eye[k];
        view.ahead[k] = camera.target[k] - camera.eye[k];
        length += view.ahead[k] * view.ahead[k];
    }
    if (!(length > 0)) {
        return std::nullopt;
    }
    for (float& part : view.ahead) {
        part /= std::sqrt(length);
    }
    return view;
}

void Game::runLotLife(std::uint64_t now) {
    lotLife_->markOnScreen(simsInView(lot_, renderer_, viewCamera(), width_, height_));
    lotLife_->setCamera(viewCamera().eye);
    lotLife_->setObjectFade(objectFade());
    const bool wholeHouse = cutsceneView_ && lotLife_->simulation().world().cutscene() && lotLife_->simulation().world().cutscene()->wholeHouse;
    lotLife_->setObjectHiding(objectHiding_ || wholeHouse ? std::optional{lotView_.view.level - lotView_.ground} : std::nullopt);
    lotLife_->simulation().setLiveTool(lotUi_.mode() == app::LotUi::Mode::Live);
    using SimMode = ts2::sim::LotSimulation::Mode;
    const auto mode = lotUi_.mode();
    // A lot being left keeps its mode, as its save may have ended Live mode.
    if (!leavingFor_) {
        lotLife_->simulation().setMode(mode == app::LotUi::Mode::Buy       ? SimMode::Buy
                                       : mode == app::LotUi::Mode::Build   ? SimMode::Build
                                       : mode == app::LotUi::Mode::Options ? SimMode::Options
                                       : lotUi_.inventoryHand()            ? SimMode::Rewards
                                                                           : SimMode::Live);
    }
    lotLife_->setSummerLooks(lotUi_.buyOrBuild());
    lotLife_->setSaleLooks(lotUi_.buyOrBuild(), shopFrom_.has_value());
    lotLife_->setLot(lotContent_);
    lotLife_->speedThroughSleep();
    lotLife_->update(std::min(100.0, static_cast<double>(now - lastFrame_) / 1e6), lot_);
    // A carried door or window already cuts the wall.
    const bool carrying = buyHand_.carrying();
    const bool letGo = std::exchange(carriedLastFrame_, carrying) && !carrying;
    const bool objectsChanged = std::exchange(recutPending_, false);
    if (objectsChanged || carrying || letGo) {
        recutWalls();
    }
    if (objectsChanged) {
        checkColumns();
        lotLife_->linkElevators(buyHand_.carried());
    }
    lotLife_->showElevatorMarkers(buyHand_.carrying() ? buyHand_.carried() : 0, buyHand_.buying());
    lotRan_ = lotRan_ || !lotLife_->paused();
    if (lotDaylight_) {
        lotDaylight_->update(static_cast<double>(now - lastFrame_) / 1e9, lotLife_->simulation().globals(), *assets_.get(), lot_, renderer_,
                             *lotLife_);
    }
}

void Game::updateInventoryHand() {
    if (lotUi_.takeColourPicked() && buyHand_.buying()) {
        buyHand_.recolour(*lotLife_, lotUi_.boughtColours());
    }
    if (lotUi_.takeRewardColourPicked() && buyHand_.givingCareer()) {
        buyHand_.recolour(*lotLife_, lotUi_.rewardColours());
    }
    if (lotUi_.takeRewardsTabChanged()) {
        if (buyHand_.carrying() && (lotUi_.rewardsInventoryTab() || lotUi_.cartTab())) {
            buyHand_.cancel(*lotLife_);
            cursors_.show(app::Cursors::kArrow);
        }
        buyHand_.clearHistory(*lotLife_);
    }
    if (const auto item = lotUi_.takeCartRemoved()) {
        lotLife_->cart().remove(*item);
        lotUi_.selectNoReward();
    }
    // A reward let go of before it is put down is deleted.
    const auto picked = lotUi_.takeRewardPicked();
    if (picked && picked->from == app::RewardsPanel::From::Cart) {
        lotUi_.showCartItem(*lotLife_, *picked);
    } else if (picked && picked->from != app::RewardsPanel::From::Inventory) {
        lotUi_.showReward(*lotLife_, *picked);
    }
    if (picked && !picked->canHave) {
        if (picked->from == app::RewardsPanel::From::Inventory) {
            if (const auto made = lotLife_->inventoryTake(lotLife_->selected(), picked->guid, picked->stackPlace)) {
                lotUi_.showInventoryItem(*lotLife_, *made, *picked);
                buyHand_.takeOut(*lotLife_, *made, false, lotLife_->selected());
                buyHand_.cancel(*lotLife_);
            }
        }
    } else if (picked && lotUi_.inventoryHand() && picked->from == app::RewardsPanel::From::Career) {
        buyHand_.buyCareer(*lotLife_, picked->guid, lotLife_->selected());
        cursors_.show(buyHand_.carrying() ? app::Cursors::kHandHolding : app::Cursors::kArrow);
    } else if (picked && lotUi_.inventoryHand()) {
        const bool fromInventory = picked->from == app::RewardsPanel::From::Inventory;
        const auto made = fromInventory ? lotLife_->inventoryTake(lotLife_->selected(), picked->guid, picked->stackPlace) : lotLife_->handCreate(picked->guid);
        if (made) {
            buyHand_.takeOut(*lotLife_, *made, !fromInventory, lotLife_->selected());
            cursors_.show(app::Cursors::kHandHolding);
            if (fromInventory && (!picked->handedOver || picked->count > 1)) {
                lotUi_.showInventoryItem(*lotLife_, *made, *picked);
            }
        }
    }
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
    aspiration_.tick(screen_);
    familyTree_.tick(screen_);
    if (lotUi_.takeInventoryDeleteClicked() && buyHand_.carrying() && lotUi_.inventoryHand()) {
        deleteInInventoryHand();
    }
    lotUi_.setInventoryHolding(buyHand_.takingOut() || buyHand_.givingCareer());
    if (const auto history = lotUi_.takeInventoryHistoryClicked()) {
        undoHand(*history);
    }
    const bool cart = lotUi_.cartTab();
    lotUi_.setInventoryHistory(!buildBuyBlocked_ && (cart ? lotLife_->cart().canUndo() : buyHand_.canUndo()),
                               !buildBuyBlocked_ && (cart ? lotLife_->cart().canRedo() : buyHand_.canRedo()));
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
}

void Game::updateCatalogPicks() {
    if (const auto bought = lotUi_.takeBought(); bought && lotUi_.buyOrBuild()) {
        // Garden plots are drawn, not put down one by one.
        if (*bought == kGardenPlotGuid) {
            pickBuyTool(app::LotUi::Tool::GardenPlot);
        } else {
            buyHand_.buy(*lotLife_, *bought, lotUi_.boughtColours());
            buyTool_ = app::LotUi::Tool::Hand;
            cursors_.show(buyHand_.carrying() ? app::Cursors::kHandHolding : app::Cursors::kArrow);
        }
    } else if (buyTool_ == app::LotUi::Tool::GardenPlot && !lotUi_.gardenOpen()) {
        buyTool_ = app::LotUi::Tool::Hand;
    }
    if (lotUi_.takePickRefused() && lotUi_.buyOrBuild()) {
        pickBuyTool(app::LotUi::Tool::Hand);
        if (audio_) {
            (void)audio_->playUi("ui_error");
        }
    }
    // The held object's panel is for lifted objects only.
    lotUi_.setHeld(buyHand_.buying() ? 0 : buyHand_.carried());
    lotUi_.setBuying(buyHand_.buying());
    buyHand_.setInBuild(lotUi_.mode() == app::LotUi::Mode::Build);
    // Leaving a tool's category puts the hand back.
    const bool wallEntryClicked = lotUi_.takeWallToolClicked();
    if (lotUi_.takeWallPicked() || wallEntryClicked) {
        pickBuyTool(app::LotUi::Tool::Wall);
        startWallTool();
    } else if (buyTool_ == app::LotUi::Tool::Wall && !lotUi_.wallCategoryOpen()) {
        buyTool_ = app::LotUi::Tool::Hand;
    }
    if (lotUi_.takeFloorPicked()) {
        pickBuyTool(app::LotUi::Tool::Floor);
    } else if (buyTool_ == app::LotUi::Tool::Floor && !lotUi_.floorCategoryOpen()) {
        buyTool_ = app::LotUi::Tool::Hand;
    }
    if (lotUi_.takeWallCoveringPicked()) {
        pickBuyTool(app::LotUi::Tool::WallPaint);
    } else if (buyTool_ == app::LotUi::Tool::WallPaint && !lotUi_.wallCoveringCategoryOpen()) {
        buyTool_ = app::LotUi::Tool::Hand;
    }
    if (lotUi_.takeStaircasePicked()) {
        pickBuyTool(app::LotUi::Tool::Stairs);
        stairsMouseMoved_ = true;
    } else if (buyTool_ == app::LotUi::Tool::Stairs && !lotUi_.staircaseListOpen()) {
        buyTool_ = app::LotUi::Tool::Hand;
    }
    if (lotUi_.takeRailingsPicked()) {
        pickBuyTool(app::LotUi::Tool::Railing);
    } else if (buyTool_ == app::LotUi::Tool::Railing && !lotUi_.stairsCategoryOpen()) {
        buyTool_ = app::LotUi::Tool::Hand;
    }
    if (lotUi_.takePlatformPicked()) {
        pickBuyTool(app::LotUi::Tool::Platform);
    } else if (buyTool_ == app::LotUi::Tool::Platform && !lotUi_.platformCategoryOpen()) {
        buyTool_ = app::LotUi::Tool::Hand;
    }
    if (lotUi_.takeAwningPicked()) {
        pickBuyTool(app::LotUi::Tool::Awning);
    } else if (buyTool_ == app::LotUi::Tool::Awning && !lotUi_.awningsOpen()) {
        buyTool_ = app::LotUi::Tool::Hand;
    }
    if (lotUi_.takeRoofPicked()) {
        pickBuyTool(app::LotUi::Tool::Roof);
    } else if (buyTool_ == app::LotUi::Tool::Roof && !lotUi_.roofTypesOpen()) {
        buyTool_ = app::LotUi::Tool::Hand;
    }
    const auto roofOption = lotUi_.roofOptionOpen();
    if (lotUi_.takeRoofOptionOpened() && roofOption) {
        pickBuyTool(*roofOption);
    } else if ((buyTool_ == app::LotUi::Tool::RoofPattern || buyTool_ == app::LotUi::Tool::AutoRoof || buyTool_ == app::LotUi::Tool::RoofAngle) &&
               roofOption != buyTool_) {
        buyTool_ = app::LotUi::Tool::Hand;
    }
    if (const auto pattern = lotUi_.takeRoofPattern()) {
        pickBuyTool(app::LotUi::Tool::RoofPattern);
        setRoofPattern(*pattern);
    }
    askCustomDelete();
    if (const auto roofs = lotUi_.takeAutoRoof()) {
        pickBuyTool(app::LotUi::Tool::AutoRoof);
        buildAutoRoof(roofs->kind, roofs->keep);
    }
    if (lotUi_.takeFlattenLot()) {
        askFlattenLot();
    }
    if (lotUi_.takeElevationPicked()) {
        const auto choice = lotUi_.elevationChoice();
        pickBuyTool(choice && choice->brush ? app::LotUi::Tool::Sculpt : app::LotUi::Tool::Level);
        sculptPicked_ = true;
    } else if ((buyTool_ == app::LotUi::Tool::Level || buyTool_ == app::LotUi::Tool::Sculpt) && !lotUi_.elevationOpen()) {
        buyTool_ = app::LotUi::Tool::Hand;
    }
    if (lotUi_.takeGroundPaintPicked()) {
        pickBuyTool(app::LotUi::Tool::GroundPaint);
        groundPaint_.picked = true;
    } else if (buyTool_ == app::LotUi::Tool::GroundPaint && !lotUi_.groundPaintsOpen()) {
        buyTool_ = app::LotUi::Tool::Hand;
    }
    lotUi_.setTool(buyTool_);
}

void Game::followLotMode() {
    // Leaving Buy or Build undoes the day/night button.
    const bool buyOrBuild = lotUi_.mode() == app::LotUi::Mode::Buy || lotUi_.mode() == app::LotUi::Mode::Build;
    if (wasBuyOrBuild_ && !buyOrBuild) {
        ts2::sim::updateTimeOfDay(lotLife_->simulation().globals());
    }
    wasBuyOrBuild_ = buyOrBuild;
    // Options keeps the current view.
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
}

void Game::showLotPanels(std::uint64_t now) {
    lotUi_.setHistory(buyHand_.canUndo(), buyHand_.canRedo());
    moneyText_.update(screen_, static_cast<double>(now - lastFrame_) / 1e9);
    showMovedMoney(static_cast<double>(now - lastFrame_) / 1e9);
    lotUi_.hideForScripts(lotLife_->simulation().world().interfaceHidden());
    lotUi_.showLife(*lotLife_);
    lotAction(lotUi_.takeRewardsSwitched());
    if (const auto asked = lotUi_.pictureToDraw()) {
        auto colours = asked->also;
        colours.insert(colours.begin(), {asked->material, asked->subset});
        lotUi_.setDrawnPicture(*asked, asked->awning     ? drawAwningPicture(asked->model)
                                       : asked->dormer    ? drawDormerPicture(asked->model)
                                       : asked->platform  ? drawPlatformPicture(*asked->platform)
                                       : asked->guid != 0 ? drawObjectPicture(asked->guid, asked->named)
                                                          : drawColourPicture(asked->model, colours));
    }
    lotUi_.showNotifications(*lotLife_, static_cast<double>(now - lastFrame_) / 1e9);
    if (const auto sounds = lotUi_.takeNotificationSounds(); audio_) {
        if (sounds.opened) {
            (void)audio_->playUi("ui_text_notification_open");
        }
        if (sounds.closed) {
            (void)audio_->playUi("ui_text_notification_close");
        }
    }
    for (const std::string& sound : lotUi_.takeDateSounds()) {
        if (audio_) {
            (void)audio_->playUi(sound);
        }
    }
    if (const std::string sound = lotUi_.takePanelSound(); audio_ && !sound.empty()) {
        (void)audio_->playUi(sound);
    }
}

void Game::updateLotRequests() {
    updateBabyNames();
    updatePhoneBook();
    updateTypePicker();
    updateSimPicker();
    updateTripPlan();
    updateVacationBenefits();
    updateVacationMementos();
    updateAspiration();
    updatePrice();
    updateMajor();
    updatePurchase();
    updateLeftovers();
    updateRack();
    updateNaming();
    updateAdoption();
    updateGroups();
    updateRoommates();
    updateCustomClothing();
    updatePetLook();
    updateBreed();
    updateCagePet();
    updatePhotoOrder();
    updatePhotoAlbum();
    updateNovel();
    updateCustomPicture();
    updateBugBox();
    updateSong();
    updateSpellbook();
    updateBusinessInfo();
    updateSnapshot();
    updateStock();
    updateGift();
    updateHiring();
    updateDestination();
    updateChangeAppearance();
    updatePlanOutfit();
    updatePieHead();
    updateMessage();
    // Two saves at once would undo each other.
    if (!hoodMaking_.valid() && !collegeMaking_.valid()) {
        updateExitLot();
        updateTravel();
    }
    updateBuildBuyBlock();
    updateObjectErrors();
    followSimStorey();
}

void Game::updateLot(std::uint64_t now) {
    const float dt = std::min(0.1f, static_cast<float>(now - lastFrame_) / 1e9f);
    moveLotCamera(dt);
    lotView_.view.buildGrid = lotUi_.handMode();
    lotView_.view.buildMode = lotUi_.mode() == app::LotUi::Mode::Build;
    const auto shown = lotShown();
    lotVisible_ = shown;
    renderer_.show(shown);
    if (lotLight_.sunApart || lotLight_.lampShadows) {
        renderer_.setSunCasters(sunCasters());
    }
    lotUi_.showWallMode(lotView_.wallMode());
    lotUi_.showStoreyLimits(lotView_.canGoUp(), lotView_.canGoDown());
    lotUi_.showCeilings(lotView_.view.ceilings);
    if (lotLife_) {
        lotLife_->setTestingCheats(cheats_.testingCheats());
        lotUi_.setTestingCheats(cheats_.testingCheats());
        lotLife_->setMoveObjects(cheats_.moveObjects);
        lotLife_->setPetActionCancel(cheats_.petActionCancel());
        lotLife_->setControlPets(cheats_.controlPets());
        lotLife_->simulation().world().setShowsHeadlines(cheats_.showHeadlines());
        lotLife_->simulation().world().menuCheats = {cheats_.ageSims(), cheats_.addNeighborToFamily()};
        lotLife_->simulation().world().faceBlendLimits = cheats_.faceBlendLimits;
        lotLife_->setSlowMotion(cheats_.slowMotionStepMs);
        buyHand_.setSnap(*lotLife_, {cheats_.snapObjectsToGrid(), handQuarterTiles_ && cheats_.quarterTilePlacement()});
    }
    updateHand(shown);
    updateBuildTools(shown);
    updateHover(shown, now);
    moveSpotTip(now);
    renderer_.setHighlight(hoveredSim_ ? 0 : hovered_, ts2::scene::hoverAmbient(static_cast<double>(now) / 1e9));
    const bool shooting = !options_.shot.empty();
    if (!lotLife_ && (!stepTaken_ || shooting)) {
        startLotLife();
    }
    if (lotLife_) {
        updatePortraits(now);
        runLotLife(now);
        pauseWithoutSims();
        followCutscene(dt);
        updateInventoryHand();
        updateCatalogPicks();
        followLotMode();
        showLotPanels(now);
        updateLotRequests();
        updatePicture();
        pressScriptButtons();
    }
    app::animateActors(lot_, lotLife_ ? lotLife_->seconds() : static_cast<double>(now - lotShown_) / 1e9, renderer_, lotPose_);
    updateLotEffects(dt);
    if (lotLife_) {
        updateLotSnow();
    }
    if (!lotLife_ || !lotLife_->paused()) {
        lotRealSeconds_ += std::min(0.1, static_cast<double>(now - lastFrame_) / 1e9);
    }
    renderer_.setTime(static_cast<float>(lotRealSeconds_));
    if (lotLife_) {
        sendLotChanges();
        updateTvStations();
    }
}

void Game::sendLotChanges() {
    // Worked out again, or a Sim a script just hid would show for a frame.
    if (lotLife_->shownChanged()) {
        lotVisible_ = lotShown();
        renderer_.show(lotVisible_);
    }
    if (!lotLife_->changedInstances().empty() || !lotLife_->changedMeshes().empty()) {
        renderer_.addMaterials(lot_);
        renderer_.addMeshes(lot_);
        if (!lotLife_->changedMeshes().empty()) {
            renderer_.replaceMeshes(lot_, lotLife_->changedMeshes());
        }
        for (const std::size_t instance : lotLife_->changedInstances()) {
            renderer_.setInstance(lot_, instance);
            // The scene keeps the loaded place, so this frame's pose is used.
            const auto posed = std::find_if(lotPose_.places.begin(), lotPose_.places.end(), [&](const auto& p) { return p.first == instance; });
            if (posed != lotPose_.places.end()) {
                renderer_.setPlace(instance, posed->second);
            }
            lotPicker_.update(lot_, instance);
        }
    }
    if (!lotLife_->changedInstances().empty() || groundCut_ != lot_.lotGround.get()) {
        updateGroundHoles();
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
        renderer_.setShapeAdds(instance, lot_.instances[instance].shapeAdds);
        renderer_.setRefusedLook(instance, lot_.instances[instance].refusedLook);
        renderer_.setShapeLight(instance, lot_.instances[instance].whiteAmbient, lot_.instances[instance].shapeSolid);
    }
    for (const std::size_t instance : lotLife_->shaded()) {
        renderer_.setObjectShadow(instance, lot_.instances[instance].shadow);
    }
    for (const std::size_t instance : lotLife_->reflectionChanged()) {
        renderer_.setNoReflection(instance, lot_.instances[instance].noReflection);
    }
    if (!lotLife_->changedMaterials().empty()) {
        renderer_.addMaterials(lot_);
        for (const auto& [instance, materials] : lotLife_->changedMaterials()) {
            renderer_.setMaterials(instance, materials);
        }
    }
    updateRecolour();
    release(lotLife_->objectMaterials().freeUnusedPictures(lot_));
    release(lotLife_->objectMaterials().freeUnusedOutfits(lot_));
}

void Game::release(const std::optional<app::ObjectMaterials::Freed>& freed) {
    if (freed) {
        renderer_.releaseUploaded(freed->meshes, freed->images, freed->cubes);
    }
}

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
        if (options_.play < 0) {
            for (const auto& [wx, wy, kind] : options_.uiClicks) {
                const auto [cx, cy] = toUi(static_cast<float>(wx), static_cast<float>(wy));
                if (const auto clicked = screen_.click(cx, cy)) {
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

constexpr int kMinimizedWaitMs = 100;

void Game::showLoadedNeighborhood() {
    if (hoodShownNext_) {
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
    } else if (familyScreen_) {
        updateFamilyScreen();
    } else if (loadingScreen_.isOpen() && !hoodShownNext_ && !createSim_ && !collegeMaking_.valid() && !hoodMaking_.valid() && collegesAfterLot_.empty()) {  // the build failed
        loadingScreen_.close(screen_);
        hoodFromLot_ = false;
    }
    // The lot still uses the neighborhood's scene, so this waits until the lot is freed. A flight over the
    // neighborhood plays to its end first.
    if (!inLot_ && !loadingScene() && !loading(lotFreeing_) && !hoodFlight_) {
        if (auto refreshed = finished(hoodRefreshing_, "neighborhood")) {
            showRefreshedNeighborhood(std::move(*refreshed));
        }
    }
    freeEmptyApartments();
    // Read at once, so the family bin and lot cards are ready when the lot is left.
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
            apartmentsToFree_ = hoodUi_.anyApartmentEmpty();
            // The season may have passed while the lot was played.
            if (const auto weather = ts2::content::neighborhoodWeather(openPackage_)) {
                hood_.stats.weather = *weather;
                if (ts2::scene::seasonLook(*weather) != hood_.stats.season) {
                    refreshNeighborhood();
                }
            }
        }
    }
}

void Game::showLoadedLot() {
    lotLeft_.releaseSome(32);
    hoodLeft_.releaseSome(32);
    if (leavingFor_ && !loading(hoodPreparing_)) {
        // Even a failed upload leaves the lot, to an empty view.
        if (auto prepared = finished(hoodPreparing_, "neighborhood")) {
            hood_.gpu = std::move(*prepared);
        }
        leaveLotFor(*std::exchange(leavingFor_, std::nullopt));
    }
    if (travelTo_ && !inLot_ && !leavingFor_ && !building_.valid() && !hoodShownNext_ && !loading(lotBuilding_)) {
        enterLot(*std::exchange(travelTo_, std::nullopt));
    }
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
}

void Game::tickPanels(std::uint64_t now) {
    if (!inLot_ && !inNeighborhood_) {
        cursors_.show(app::Cursors::kArrow);
    }
    cursors_.setBusy(loadingScene());
    cursors_.animate(static_cast<double>(now) / 1e9);
    cheatConsole_.tick(screen_, now / 1'000'000);
    tickGraphicsOptions(now / 1'000'000);
    screen_.blinkCaret(now / 1'000'000);
    if (inNeighborhood_ && !inLot_) {
        hoodUi_.tick();
    }
    if (phoneBook_.isOpen()) {
        phoneBook_.tick(screen_, now / 1'000'000);
    }
    if (typePicker_.isOpen()) {
        typePicker_.list().tick(now / 1'000'000);
    }
    if (simPicker_.isOpen()) {
        for (auto* list : simPicker_.lists()) {
            list->tick(now / 1'000'000);
        }
    }
    if (vacationBenefits_.isOpen()) {
        vacationBenefits_.list().tick(now / 1'000'000);
        vacationBenefits_.tick();
    }
    if (tripPlanner_.isOpen()) {
        for (auto* list : tripPlanner_.lists()) {
            list->tick(now / 1'000'000);
        }
    }
    if (sendToCollege_.isOpen()) {
        for (auto* list : sendToCollege_.lists()) {
            list->tick(now / 1'000'000);
        }
    }
    if (destination_.isOpen()) {
        for (auto* list : destination_.lists()) {
            list->tick(now / 1'000'000);
        }
    }
    if (auto* list = colleges_.list()) {
        list->tick(now / 1'000'000);
    }
    if (auto* list = subHoods_.list()) {
        list->tick(now / 1'000'000);
    }
    newNeighborhood_.tick(screen_, now / 1'000'000);
    updateGiftCodes(now / 1'000'000);
    updateCustomStations(now / 1'000'000);
    updateStoryEditor(now / 1'000'000);
    updateSendToCollege(now / 1'000'000);
    if (clickedTile_ && now - tileClickedAt_ > kDoubleClickNs) {
        chosen_ = *clickedTile_;
        clickedTile_.reset();
        showPreview();
    }
}

void Game::moveHoodCamera(std::uint64_t now) {
    if (hoodFlight_) {
        return;
    }
    if (freeCam_) {
        if (!dialogHoldsFreeCamera()) {
            freeCameraLook();
            freeCam_->run(std::min(0.1f, static_cast<float>(now - lastFrame_) / 1e9f), hoodFreeGround(), hoodFreeBounds());
        }
    } else {
        // No drift, so pictures repeat.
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
}

void Game::updateNeighborhood(std::uint64_t now) {
    finishNewLot();
    // These change the neighborhood's scene, so they wait while a worker reads it.
    const bool sceneFree = !hoodSceneInUse();
    if (const auto choice = sceneFree ? hoodUi_.takePlaceChoice() : std::nullopt) {
        startPlacingLot(*choice);
    }
    askDecorationDelete();
    if (const auto choice = sceneFree ? hoodUi_.takeDecorationChoice() : std::nullopt) {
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
    if (renderer_.uploaded() && sceneFree) {
        if (const auto asked = hoodUi_.decorationPictureToDraw()) {
            hoodUi_.setDrawnDecorationPicture(asked->first, drawDecorationPicture(asked->first, asked->second));
        }
    }
    if (!freeCam_ && sceneFree) {
        showLotTag();
        showFriendArcs();
        showMoveInOutlines();
    }
    if (clickedLot_ != 0 && now - clickedAt_ > kDoubleClickNs) {
        showLotCard(clickedLot_);
        clickedLot_ = 0;
    }
    renderer_.setTime(static_cast<float>(static_cast<double>(now) / 1e9));
    renderer_.setLotTime(static_cast<double>(now) / 1e9);
    placePlumbobs(now);
    if (renderer_.uploaded() && sceneFree) {
        followEffectCubes();
    }
    updateHoodEffects(std::min(0.1f, static_cast<float>(now - lastFrame_) / 1e9f));
    stepImposterBaker();
    if (sceneFree) {
        drawPreparedFamilyPicture();
        drawTenantPortrait();
    }
    moveWorldTip(now);
}

void Game::showFilmEffects() {
    const std::uint64_t now = ts2::platform::ticksNs();
    const std::uint64_t before = std::exchange(filmClockNs_, now);
    if (!(inLot_ && lotLife_ && lotLife_->paused())) {
        filmSeconds_ = std::fmod(filmSeconds_ + static_cast<double>(now - before) / 1e9, 1.0);
    }
    std::optional<ts2::render::FilmEffects> film = cutsceneFilm_ ? cutsceneFilm_ : filmEffects(cheats_);
    if (film) {
        film->seconds = static_cast<float>(filmSeconds_);
    }
    renderer_.setFilmEffects(film);
}

void Game::drawFrame() {
    showFilmEffects();
    showSprites(static_cast<double>(ts2::platform::ticksNs()) / 1e9, inNeighborhood_ || inLot_);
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
        const ts2::render::Camera camera = inLot_ || inNeighborhood_ ? shakenCamera() : ts2::render::Camera{};
        drawPicture();
        const bool drawn = heldFrames_ ? renderer_.drawKept(camera) : renderer_.draw(camera);
        if (!windowShown_) {
            ts2::platform::showFirstWindow();
            windowShown_ = true;
            // A hidden window only goes fullscreen once it is shown.
            takeWindowSize();
            windowSize_.gameSized(ts2::platform::ticksNs());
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
}

void Game::run() {
    startFromOptions();
    if (options_.gamepad) {
        pf::useGamepads();
    }
    running_ = options_.shot.empty() || building_.valid();
    lastFrame_ = ts2::platform::ticksNs();
    lastTimings_ = lastFrame_;
    struct ResizeRedraw {
        explicit ResizeRedraw(Game& game) { pf::setResizeRedraw([&game] { game.redrawWhileResized(); }); }
        ~ResizeRedraw() { pf::setResizeRedraw({}); }
        ResizeRedraw(const ResizeRedraw&) = delete;
        ResizeRedraw& operator=(const ResizeRedraw&) = delete;
    } const resizeRedraw(*this);
    while (running_) {
        ts2::diag::Timer frameTimer("frame");
        stepTaken_ = false;
        pf::Event e;
        const auto nextEvent = [&] {
            polling_ = true;
            const bool more = pf::pollEvent(e);
            polling_ = false;
            return more;
        };
        while (nextEvent()) {
            addPadClick(e);
            handleEvent(e);
        }
        largePanels_ = largePanels_ || (!openFolder_.empty() && !data_.smallLayouts());
        updateGamepad();
        applyTypedOptions();
        runShownSave();
        runShownBulldoze();
        finishCollege();
        finishNewNeighborhood();
        followWindowFocus();
        // A minimized game stops, unless Sim While Minimized is on.
        if (running_ && pf::firstWindowMinimized() && !simInBackground_) {
            pf::waitForEvent(kMinimizedWaitMs);
            continue;
        }
        if (windowShown_ && options_.shot.empty() && !pf::firstWindowMinimized()) {
            takeWindowSize();
            keepWindowSize();
        }
        if (options_.takeInstallWarning && options_.shot.empty()) {
            if (const std::string warning = options_.takeInstallWarning(); !warning.empty()) {
                app::showMessage(app::MessageKind::Warning, warning, pf::mouseFocus());
            }
        }
        showLoadedNeighborhood();
        showLoadedLot();
        const std::uint64_t now = frameTime(ts2::platform::ticksNs());
        reportFrame(now);
        tickPanels(now);
        updateAudio();
        updateSnapshotFlash();
        updateEdgeScroll();
        if (inLot_) {
            if (createSim_) {
                updateCreateSim(now);
            } else {
                updateLot(now);
            }
            // Uploaded pictures keep no decoded pixels.
            const std::size_t uploaded = std::min(renderer_.imagesUploaded(), lot_.images.size());
            if (uploaded > pixelsKeptFrom_) {
                ts2::scene::dropPixelsDrawnFromBlocks(lot_, pixelsKeptFrom_, uploaded);
                pixelsKeptFrom_ = uploaded;
            }
        } else if (inNeighborhood_) {
            moveHoodCamera(now);
        }
        if (inNeighborhood_) {
            updateNeighborhood(now);
        }
        if (chooserOpen() || (!inLot_ && !inNeighborhood_)) {
            playVideos();
        }
        if (screen_.visible(preview_)) {
            description_.tick(screen_, ts2::platform::ticksNs() / 1'000'000);
        }
        if (auto* bio = hoodUi_.textBox()) {
            bio->tick(screen_, ts2::platform::ticksNs() / 1'000'000);
        }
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
        drawFrame();
        paceFrame();
    }
    keepWindowSize(true);
    if (hoodMaking_.valid()) {
        hoodMaking_.wait();
    }
    if (collegeMaking_.valid()) {
        collegeMaking_.wait();
    }
    if (building_.valid()) {
        building_.wait();
    }
    closeStoryEditor();
    restoreUnsavedNewLot();
    if (inNeighborhood_) {
        if (moveLot_.saved.valid()) {
            moveLot_.saved.wait();
            finishLotPlacing();
        }
        saveDecorations();
    }
    saveNeighborhoodTexts();
    saveHoodCamera();
    waitForHoodCamera();
    gameWide_->save(options_.lock);
    skinCatalogs_.stop();
}

void Game::takeWindowSize(bool force) {
    int width = 0, height = 0;
    ts2::platform::firstWindowSize(width, height);
    if (width <= 0 || height <= 0 || (!force && width == width_ && height == height_)) {
        return;
    }
    if (width != width_ || height != height_) {
        ts2::diag::info(std::format("the window is now {} x {}", width, height));
    }
    width_ = width;
    height_ = height;
    uiScale_ = uiScaleFor(uiPercent_, width_, height_, largePanels_);
    uiWidth_ = static_cast<int>(static_cast<float>(width_) / uiScale_ + 0.01f);
    uiHeight_ = static_cast<int>(static_cast<float>(height_) / uiScale_ + 0.01f);
    const auto before = screen_.places();
    const auto was = screen_.size();
    screen_.setSize(uiWidth_, uiHeight_);
    screen_.setTextSharpness(std::max(1.0f, uiScale_));
    lotUi_.setSize(uiWidth_, uiHeight_);
    hoodUi_.setSize(uiWidth_, uiHeight_);
    menuX_ = (uiWidth_ - screen_.width(menu_)) / 2;
    menuY_ = (uiHeight_ - screen_.height(menu_)) / 2;
    screen_.move(menu_, menuX_, menuY_);
    screen_.move(preview_, menuX_, menuY_);
    fitBackdrop();
    if (loadingScreen_.isOpen()) {
        loadingScreen_.resize(screen_, uiWidth_, uiHeight_);
    }
    for (auto* panel : {&lotUi_.graphicsOptions(), &hoodUi_.graphicsOptions()}) {
        panel->setWindowSize(width_, height_);
        panel->centreBox();
    }
    screen_.refit(before, was);
    cheatConsole_.fit(screen_, uiWidth_);
}

void Game::redrawWhileResized() {
    constexpr std::uint64_t kEveryNs = 100'000'000;
    const std::uint64_t now = ts2::platform::ticksNs();
    if (!polling_ || !windowShown_ || now - resizeDrawn_ < kEveryNs || pf::firstWindowMinimized()) {
        return;
    }
    try {
        takeWindowSize();
        drawFrame();
    } catch (const std::exception& problem) {
        // An exception must not pass through the system's code that calls this.
        ts2::diag::warnOnce(std::string("the window could not be drawn while it was resized: ") + problem.what());
    }
    resizeDrawn_ = ts2::platform::ticksNs();
}

void Game::keepWindowSize(bool closing) {
    if (!windowShown_ || !options_.shot.empty() || pf::firstWindowMinimized()) {
        return;
    }
    const auto chosen = windowSize_.look(width_, height_, pf::firstWindowState(), ts2::platform::ticksNs(), closing);
    if (!chosen || options_.user.empty()) {
        return;
    }
    const auto room = pf::firstWindowRoom();
    const bool largest = room.screenWidth > 0 && (chosen->maximized || (chosen->width == room.width && chosen->height == room.height));
    const std::array<int, 2> size = largest ? std::array{room.screenWidth, room.screenHeight} : std::array{chosen->width, chosen->height};
    for (auto* panel : {&lotUi_.graphicsOptions(), &hoodUi_.graphicsOptions(), &createSimOptions_.graphicsOptions()}) {
        panel->takePlayersSize(size);
    }
    const auto save = largest ? ts2::settings::saveScreenSize : ts2::settings::saveWindowSize;
    const bool saved = save(options_.user, size[0], size[1]);
    if (!saved) {
        ts2::diag::warnOnce("the window's size could not be saved");
    }
}

void Game::showSprites(double seconds, bool scene) {
    for (const int t : screen_.takeChangedTextures()) {
        unsent_.insert(t);
    }
    thread_local std::vector<ts2::render::Sprite> shown;
    sprites(screen_, seconds, uiScale_, shown);
    if (watchingCutscene()) {
        shown.clear();
    }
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
    // A picture uploads only once, so the screen keeps just what its mouse tests read.
    for (const int t : send) {
        auto px = screen_.takePixels(t);
        staged_.push_back({px.width, px.height, std::move(px.rgba)});
        upload.emplace_back(t, &staged_.back());
    }
    renderer_.setSprites(upload);
    renderer_.setSpriteScale(uiScale_);
    renderer_.showSprites(shown, scene);
}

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

// Takes the picture the options ask for. False while it must wait.
bool Game::takePicture() {
    if (inNeighborhood_ && !inLot_ && !options_.uiClicks.empty() && !uiClicked_) {
        uiClicked_ = true;
        for (const auto& [wx, wy, kind] : options_.uiClicks) {
            const auto [cx, cy] = toUi(static_cast<float>(wx), static_cast<float>(wy));
            if (const auto clicked = screen_.click(cx, cy)) {
                windowClicked(*clicked);
            }
        }
        showSprites(static_cast<double>(ts2::platform::ticksNs()) / 1e9, true);
        return false;
    }
    if (hoodRefreshing_.valid()) {
        return false;
    }
    if (inLot_ && !options_.uiClicks.empty() && !uiClicked_) {
        uiClicked_ = true;
        clickPanels();
        showSprites(static_cast<double>(ts2::platform::ticksNs()) / 1e9, true);
    }
    if (inLot_ && options_.hoverX >= 0 && !lotHovered_) {
        if (lotLife_ && householdShown_) {
            lotHovered_ = true;
            hoverAt_ = {static_cast<float>(options_.hoverX), static_cast<float>(options_.hoverY)};
        }
        return false;
    }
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
    // Set every frame, so effects turned to the camera face it.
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
        // As if resting for a second, so tips show.
        const double nowSeconds = static_cast<double>(ts2::platform::ticksNs()) / 1e9;
        for (const auto& [wx, wy, kind] : options_.uiClicks) {
            const auto [cx, cy] = toUi(static_cast<float>(wx), static_cast<float>(wy));
            if (kind == 0 && changeAppearance_.isOpen()) {
                if (const auto clicked = screen_.click(cx, cy, nowSeconds)) {
                    if (const auto ok = changeAppearance_.clicked(screen_, *clicked)) {
                        answerChangeAppearance(*ok);
                    }
                }
                continue;
            }
            if (kind == 0 && planOutfit_.isOpen()) {
                if (const auto clicked = screen_.click(cx, cy, nowSeconds)) {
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
    // Time 0, so pictures repeat.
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

} // namespace app

namespace {

constexpr unsigned kMaxClosingSeconds = 30;

} // namespace

int runMenu(const std::filesystem::path& install, const std::filesystem::path& shaders, const MenuOptions& options) {
    ts2::diag::info("loading the game's UI");
    ts2::content::UiData data(install);
    ts2::ui::Fonts fonts(install);
    // The cheat window's font comes with the game. Lucida Console is nearly as wide.
    if (const auto system = ts2::paths::systemFontsFolder();
        !fonts.addStyle("CheatConsole = \"Letter Gothic Std\", \"11\", \"\", 0x00000000") && !system.empty()) {
        (void)fonts.addStyle("CheatConsole = \"Lucida Console\", \"10\", \"\", 0x00000000", system / "lucon.ttf");
    }
    ts2::diag::info(std::format("{} UI and text packages, {} font faces", data.packageCount(), fonts.faceCount()));

    const int width = options.width, height = options.height;
    pf::WindowOptions windowOptions;
    windowOptions.title = "NeoTS2";
    windowOptions.width = width;
    windowOptions.height = height;
    // Not in the original game: its window can't be resized.
    windowOptions.resizable = true;
    windowOptions.minWidth = ts2::settings::kMinScreenWidth;
    windowOptions.minHeight = ts2::settings::kMinScreenHeight;
    windowOptions.highDensity = false;
    // Hidden until its first frame, so it never flashes at the wrong size.
    windowOptions.hidden = true;
    windowOptions.fitScreen = options.fitScreen && options.shot.empty();
    std::unique_ptr<pf::Window> window;
    {
        auto rendererOwner = app::openRenderer(window, options.backend, windowOptions, shaders, !options.shot.empty());
        ts2::render::IRenderer& renderer = *rendererOwner;
        // SDL 1.2 can make the window smaller than asked.
        MenuOptions sized = options;
        int actualWidth = 0, actualHeight = 0;
        bool fullscreen = false;
        if (options.shot.empty()) {
            const auto saved = app::GraphicsOptionsPanel::savedDisplay(options.user);
            if (!options.uiScaleGiven) {
                sized.uiScale = saved.uiScale;
            }
            fullscreen = saved.fullscreen;
            if (fullscreen) {
                ts2::platform::setFirstWindowFullscreen(true);
            } else if (!options.sizeGiven && !options.fitScreen) {
                ts2::platform::resizeFirstWindow(saved.width > 0 ? saved.width : width, saved.width > 0 ? saved.height : height);
            }
        }
        window->size(actualWidth, actualHeight);
        if (actualWidth > 0 && actualHeight > 0) {
            sized.width = actualWidth;
            sized.height = actualHeight;
        }
        renderer.setBumpMapping(options.bumpMapping);
        renderer.setFloorAndWallNormalMapping(options.wallBumps);
        ts2::diag::info(std::format("drawing with {} in a {} x {} {}", renderer.device(), sized.width, sized.height, fullscreen ? "fullscreen window" : "window"));
        ts2::diag::setTimings(options.timings);
        renderer.setClearColor(1 / 255.f, 35 / 255.f, 62 / 255.f);
        {
            app::Game game(data, fonts, renderer, install, sized);
            game.run();
            // Hidden first, so waiting for loads doesn't look frozen.
            window->hide();
            app::crash::watchClosing(kMaxClosingSeconds);
            if (ts2::diag::timingsOn()) {
                ts2::diag::info("timings:\n" + ts2::diag::takeTimings());
            }
        }
        // Video memory is left to the system, which frees it at once on exit. The renderer frees it piece
        // by piece, which can take half a minute when memory is short.
        (void)rendererOwner.release();
    }
    return 0;
}
