#include "game.hpp"
#include "camera_flash.hpp"
#include "lot_life.hpp"
#include "portraits.hpp"

#include "content/family_snapshot.hpp"
#include "content/lot_pictures.hpp"
#include "content/pencil_sketch.hpp"
#include "content/photo_album.hpp"
#include "content/snapshot_files.hpp"
#include "content/target_pictures.hpp"
#include "content/ui_meters.hpp"
#include "diag/log.hpp"
#include "paths/any_case.hpp"
#include "platform/platform.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <future>
#include <random>
#include <string>
#include <utility>

namespace app {

namespace pf = ts2::platform;

namespace {

constexpr std::uint32_t kGroup = 0xA99D8A11, kFrame = 0x6D3388D3, kMaterial = 0x49596978;
constexpr std::uint32_t kTallScript = 0x3C605F90, kSquareScript = 0x3C605F97, kWideScript = 0x3C605F95;
// Whatever the frame's shape, its picture is stretched to this size.
constexpr unsigned kWidth = 600, kHeight = 450;
constexpr std::size_t kNeighborhoodTypeGlobal = 0x36;

// The rectangle is in pixels of `image`. The result is opaque.
ts2::tga::Pixels stretched(const ts2::scene::Image& image, float left, float top, float width, float height) {
    ts2::tga::Pixels out{kWidth, kHeight, std::vector<std::uint8_t>(std::size_t{kWidth} * kHeight * 4, 255)};
    const auto place = [](float at, unsigned side) {
        const float inside = std::clamp(at, 0.0f, static_cast<float>(side - 1));
        const auto low = static_cast<unsigned>(inside);
        return std::tuple{low, std::min(low + 1, side - 1), inside - static_cast<float>(low)};
    };
    for (unsigned y = 0; y < kHeight; ++y) {
        const auto [y0, y1, fy] = place(top + (static_cast<float>(y) + 0.5f) * height / kHeight - 0.5f, image.height);
        for (unsigned x = 0; x < kWidth; ++x) {
            const auto [x0, x1, fx] = place(left + (static_cast<float>(x) + 0.5f) * width / kWidth - 0.5f, image.width);
            const auto at = [&](unsigned px, unsigned py, std::size_t c) {
                return static_cast<float>(image.rgba[(std::size_t{py} * image.width + px) * 4 + c]);
            };
            for (std::size_t c = 0; c < 3; ++c) {
                const float upper = std::lerp(at(x0, y0, c), at(x1, y0, c), fx), lower = std::lerp(at(x0, y1, c), at(x1, y1, c), fx);
                out.rgba[(std::size_t{y} * kWidth + x) * 4 + c] = static_cast<std::uint8_t>(std::lround(std::lerp(upper, lower, fy)));
            }
        }
    }
    return out;
}

void finishStoring(std::future<void>& storing) {
    if (!storing.valid()) {
        return;
    }
    try {
        storing.get();
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("snapshot: can't be stored: ") + ex.what());
    }
}

} // namespace

// Snapshots and albums are numbered the way new GUIDs are.
std::uint32_t Game::uniqueNumber() {
    return (std::random_device{}() & 7u) << 29 | (ts2::sim::takeGuidCounts(1) & 0x1FFFFFFF);
}

void Game::updateSnapshot() {
    using Frame = ts2::sim::World::SnapshotRequest::Frame;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.snapshotAsked();
    if (asked == nullptr) {
        closeSnapshot();
        return;
    }
    if (asked->portraitOf != 0 || asked->booth) {
        std::optional<ts2::sim::World::Snapshot> made;
        try {
            if (const auto picture = asked->booth ? photoBoothPicture(*asked->booth) : portraitOf(asked->portraitOf, asked->hateLetter)) {
                made = makeSnapshot(asked->material, *picture);
            }
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::string("snapshot: a picture can't be made: ") + ex.what());
        }
        world.answerSnapshot(std::move(made));
        return;
    }
    if (viewfinder_ < 0) {
        if (dialogOpen()) {
            return;
        }
        viewfinder_ = screen_.load(kGroup, asked->frame == Frame::Tall ? kTallScript : asked->frame == Frame::Square ? kSquareScript : kWideScript, 0, 0);
        if (viewfinder_ < 0) {
            ts2::diag::warnOnce("snapshot: the viewfinder's UI script is missing");
            world.answerSnapshot(std::nullopt);
            return;
        }
        screen_.raise(viewfinder_);
    }
    const int width = uiWidth_, height = uiHeight_;
    screen_.move(viewfinder_, (width - screen_.width(viewfinder_)) / 2, (height - screen_.height(viewfinder_)) / 2);
}

// Other keys go on to the camera.
bool Game::snapshotKey(const pf::Event& e) {
    if (viewfinder_ < 0 || !lotLife_ || e.repeat || (e.key != pf::Key::C && e.key != pf::Key::Escape)) {
        return false;
    }
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.snapshotAsked();
    std::optional<ts2::sim::World::Snapshot> taken;
    if (asked != nullptr && e.key == pf::Key::C) {
        if (auto picture = framedView()) {
            if (asked->sketch) {
                *picture = ts2::content::pencilSketch(*picture);
            }
            taken = asked->asFile ? keepPhoto(*picture) : makeSnapshot(asked->material, *picture);
        }
    }
    world.answerSnapshot(std::move(taken));
    closeSnapshot();
    return true;
}

std::optional<ts2::tga::Pixels> Game::framedView() {
    const int frame = screen_.find(viewfinder_, kFrame);
    if (frame < 0) {
        ts2::diag::warning("snapshot: the viewfinder has no frame");
        return std::nullopt;
    }
    auto shown = lotShown();
    for (const std::size_t instance : lotLife_->plumbobInstances(lot_)) {
        if (instance < shown.size()) {
            shown[instance] = 0;
        }
    }
    renderer_.show(std::move(shown));
    const auto view = renderer_.drawViewToImage(viewCamera(), static_cast<unsigned>(width_), static_cast<unsigned>(height_));
    renderer_.show(lotShown());
    if (!view || view->width == 0 || view->height == 0) {
        ts2::diag::warning("snapshot: the view can't be drawn into a picture");
        return std::nullopt;
    }
    const auto pixels = [this](int at) { return static_cast<float>(at) * uiScale_; };
    const auto corner = screen_.position(frame);
    return stretched(*view, pixels(corner[0]), pixels(corner[1]), pixels(screen_.width(frame)), pixels(screen_.height(frame)));
}

std::optional<ts2::sim::World::Snapshot> Game::keepPhoto(const ts2::tga::Pixels& picture) {
    constexpr int kQuality = 90;
    const std::uint32_t album = snapshotAlbum(), number = uniqueNumber();
    const int type = lotLife_->simulation().vm().globals[kNeighborhoodTypeGlobal];
    if (album == 0 || !ts2::content::storeSnapshot(openPackage_.parent_path() / "Storytelling", album, number, picture, kQuality, ts2::content::photoPlace(type))) {
        return std::nullopt;
    }
    ts2::diag::info(std::format("photo {:08x} taken for the album {:08x}", number, album));
    return ts2::sim::World::Snapshot{number, {}};
}

// The picture of a Sim (its saved portrait, or one drawn now without it) or of an object type. A hate
// letter's is always drawn now.
std::optional<ts2::tga::Pixels> Game::portraitOf(std::uint32_t guid, bool hateLetter) {
    const std::int16_t neighbor = lotLife_->simulation().world().neighborIdWithGuid(guid);
    if (neighbor == 0) {
        return drawObjectPicture(guid);
    }
    if (hateLetter) {
        return portraitToSave(neighbor, true);
    }
    if (const auto saved = lotLife_->neighborPortrait(neighbor)) {
        if (const auto portrait = ts2::content::readCharacterPortrait(saved->file, saved->instance)) {
            return ts2::content::unpremultiplied(*portrait);
        }
    }
    if (const auto npc = lotLife_->npcPortrait(neighbor)) {
        return npc;
    }
    return portraitToSave(neighbor);
}

// Four pictures of the Sims in the clothes they wear, two by two, each in another of the mood's four
// poses, in any order.
std::optional<ts2::tga::Pixels> Game::photoBoothPicture(const ts2::sim::World::SnapshotRequest::Booth& booth) {
    constexpr unsigned kSide = 256;
    constexpr std::size_t kLifeStage = 0x3A, kPersonFlags = 0x54;
    constexpr std::int16_t kTeen = 0x10, kVampire = 0x04;
    const auto stage = lotLife_->photoBoothStage();
    const auto backdrop = stage ? lotLife_->addPhotoBackdrop(lot_) : std::nullopt;
    if (!backdrop) {
        ts2::diag::warnOnce("snapshot: the photo booth's backdrop can't be read from the game's files");
        return std::nullopt;
    }
    const auto& world = lotLife_->simulation().world();
    std::vector<const ts2::sim::SimObject*> sims;
    for (const std::int16_t id : booth.sims) {
        if (const auto* sim = world.find(id); sim != nullptr && sim->isPerson()) {
            sims.push_back(sim);
        }
    }
    std::vector<FamilyPictureActor> actors;
    std::vector<std::pair<int, const ts2::sim::SimObject*>> stands;
    for (std::size_t i = 0; i < sims.size(); ++i) {
        const int slot = sims.size() == 1 ? 3 : static_cast<int>(i) + 1;
        const auto at = stage->slots.find(slot);
        if (auto actor = lotLife_->addPhotoSim(lot_, sims[i]->id, at != stage->slots.end() ? at->second : ts2::scene::Transform{})) {
            actors.push_back({std::move(*actor), {}});
            stands.emplace_back(slot, sims[i]);
        }
    }
    const auto send = [&] {
        for (const std::size_t instance : backdrop->instances) {
            renderer_.setInstance(lot_, instance);
        }
        for (const auto& a : actors) {
            for (const auto& s : a.actor.skinned) {
                renderer_.setInstance(lot_, s.instance);
            }
        }
    };
    ts2::tga::Pixels joined{kSide * 2, kSide * 2, std::vector<std::uint8_t>(std::size_t{kSide} * kSide * 16, 255)};
    bool drawn = true;
    try {
        renderer_.addMaterials(lot_);
        renderer_.addMeshes(lot_);
        send();
        std::array<int, 4> numbers{1, 2, 3, 4};
        std::shuffle(numbers.begin(), numbers.end(), std::mt19937(std::random_device{}()));
        for (unsigned shot = 0; shot < numbers.size() && drawn; ++shot) {
            for (std::size_t i = 0; i < actors.size(); ++i) {
                const auto& data = stands[i].second->personData;
                actors[i].pose = ts2::scene::photoBoothPose(static_cast<ts2::scene::BoothMood>(booth.mood), numbers[shot], stands[i].first,
                                                            data[kLifeStage] < kTeen, (data[kPersonFlags] & kVampire) != 0);
            }
            const auto picture = drawBoothPicture(lot_, renderer_, lotLife_->animations(), actors, backdrop->instances, stage->view, kSide);
            drawn = picture && picture->width == kSide && picture->height == kSide;
            for (unsigned y = 0; y < kSide && drawn; ++y) {
                const auto row = picture->rgba.begin() + static_cast<std::ptrdiff_t>(std::size_t{y} * kSide * 4);
                const std::size_t to = (std::size_t{shot / 2 * kSide + y} * kSide * 2 + shot % 2 * kSide) * 4;
                std::copy(row, row + kSide * 4, joined.rgba.begin() + static_cast<std::ptrdiff_t>(to));
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("snapshot: a photo booth's picture can't be drawn: ") + ex.what());
        drawn = false;
    }
    lotLife_->removeObjectPicture(lot_, *backdrop);
    for (const auto& a : actors) {
        lotLife_->removePictureSim(lot_, a.actor);
    }
    send();
    renderer_.show(lotShown());
    return drawn ? std::optional(std::move(joined)) : std::nullopt;
}

std::optional<ts2::sim::World::Snapshot> Game::makeSnapshot(const std::string& material, const ts2::tga::Pixels& image) {
    const auto base = assets_.get()->byName(kMaterial, material + "_txmt");
    if (!base) {
        ts2::diag::warning("snapshot: no material " + material);
        return std::nullopt;
    }
    const std::uint32_t number = std::random_device{}();
    try {
        return ts2::sim::World::Snapshot{number, ts2::content::makeLotPicture(ts2::content::paintingName(number), *base, image)};
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("snapshot: ") + ex.what());
        return std::nullopt;
    }
}

void Game::closeSnapshot() {
    if (viewfinder_ >= 0) {
        screen_.remove(viewfinder_);
        viewfinder_ = -1;
    }
}

// The household's album, made at its first snapshot and saved with the lot, else the neighborhood's.
// 0 when the neighborhood has no number.
std::uint32_t Game::snapshotAlbum() {
    if (inLot_ && lotLife_) {
        auto& world = lotLife_->simulation().world();
        if (const auto family = world.playedFamily()) {
            std::uint32_t album = world.familyAlbum(*family);
            if (album == 0) {
                album = uniqueNumber();
                world.setFamilyAlbum(*family, album);
            }
            return album;
        }
    }
    return static_cast<std::uint32_t>(hood_.id.value_or(0));
}

void Game::takeAlbumSnapshot() {
    if (options_.lock == nullptr || createSim_ || (inLot_ ? !lotLife_ : !inNeighborhood_)) {
        return;
    }
    const std::uint32_t album = snapshotAlbum();
    if (album == 0) {
        return;
    }
    const auto& options = inLot_ ? lotUi_.cameraOptions() : hoodUi_.cameraOptions();
    auto [width, height] = ts2::content::snapshotSize(options.number("snapshotPictureSize", 2));
    auto view = renderer_.drawViewToImage(viewCamera(), width, height);
    // Some old graphics cards can't draw a picture larger than the window.
    constexpr unsigned kLeastWidth = 400;
    while (!view && width > kLeastWidth) {
        width /= 2;
        height /= 2;
        view = renderer_.drawViewToImage(viewCamera(), width, height);
    }
    if (!view || view->width == 0 || view->height == 0) {
        ts2::diag::warning("snapshot: the view can't be drawn into a picture");
        return;
    }
    if (snapshotFlash_ >= 0) {
        screen_.remove(snapshotFlash_);
    }
    snapshotFlash_ = addFlash(screen_, uiWidth_, uiHeight_);
    snapshotFlashStart_ = std::chrono::steady_clock::now();
    if (audio_) {
        (void)audio_->playUi("ui_camera_photo");
    }
    showSnapshotHelp(album);
    const int quality = ts2::content::snapshotQuality(options.number("snapshotPictureQuality", 2));
    snapshotStoring_ = std::async(std::launch::async, [previous = std::move(snapshotStoring_), folder = openPackage_.parent_path() / "Storytelling", album,
                                                       number = uniqueNumber(), quality,
                                                       picture = ts2::tga::Pixels{view->width, view->height, std::move(view->rgba)}]() mutable {
        finishStoring(previous);
        if (ts2::content::storeSnapshot(folder, album, number, picture, quality)) {
            ts2::diag::info(std::format("snapshot {:08x} taken for the album {:08x}", number, album));
        }
    });
}

void Game::storeFamilySnapshot(std::uint32_t album, const std::optional<ts2::tga::Pixels>& family) {
    if (options_.lock == nullptr || album == 0) {
        return;
    }
    constexpr int kQuality = 90;  // whatever the Snapshot Quality option says
    const unsigned height = ts2::content::snapshotSize(hoodUi_.cameraOptions().number("snapshotPictureSize", 2))[1];
    snapshotStoring_ = std::async(std::launch::async, [previous = std::move(snapshotStoring_), folder = openPackage_.parent_path() / "Storytelling", album,
                                                       number = uniqueNumber(), height, family,
                                                       backgroundFile = options_.user / "Storytelling" / "CAS_auto_bg.jpg"]() mutable {
        finishStoring(previous);
        const auto background = ts2::content::readPhoto(ts2::paths::anyCase(backgroundFile));
        const auto picture = background ? ts2::content::familySnapshot(*background, family ? &*family : nullptr, height) : std::nullopt;
        if (!picture) {
            ts2::diag::info("snapshot: the new household's album starts empty, as its background can't be read");
        } else if (ts2::content::storeSnapshot(folder, album, number, *picture, kQuality)) {
            ts2::diag::info(std::format("snapshot {:08x} of the new household stored for the album {:08x}", number, album));
        }
    });
}

void Game::finishSnapshot() {
    finishStoring(snapshotStoring_);
}

void Game::showSnapshotHelp(std::uint32_t album) {
    if (snapshotHelpSeen_ || ts2::content::snapshotHelpShown(options_.user, album)) {
        return;
    }
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kGameName = 0x00010012, kOk = 2;  // string ids, leakcheck: ok
    constexpr std::uint32_t kFamilyHelp = 0x00A9002C, kHouseholdHelp = 0x00CB0001;                         // string ids, leakcheck: ok
    constexpr std::int32_t kUniversity = 2;
    const std::int32_t type = inLot_ ? lotLife_->simulation().vm().globals[kNeighborhoodTypeGlobal] : hoodUi_.hoodType();
    hoodMessage_.open(screen_, uiWidth_, uiHeight_, data_.text(kUiText, kGameName),
                      data_.text(kUiText, type == kUniversity ? kHouseholdHelp : kFamilyHelp), {{kOk, data_.text(kUiText, kOkText)}}, nullptr);
    ts2::content::rememberSnapshotHelp(options_.user, album);
    snapshotHelpSeen_ = true;
}

void Game::updateSnapshotFlash() {
    if (snapshotFlash_ >= 0 && !stepFlash(screen_, snapshotFlash_, snapshotFlashStart_)) {
        snapshotFlash_ = -1;
    }
}

} // namespace app
