#include "game.hpp"
#include "lot_life.hpp"

#include "content/photo_album.hpp"
#include "content/ui_text.hpp"
#include "diag/log.hpp"

#include <cstdint>
#include <format>
#include <optional>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // the text file, leakcheck: ok

} // namespace

// The photo organizer. Pauses the game.
void Game::updatePhotoOrder() {
    constexpr std::uint32_t kOwnerText = 0x00A90005;  // a string id, leakcheck: ok
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.photoOrderAsked();
    if (asked == nullptr) {
        closePhotoOrder();
        return;
    }
    if (photoOrganizer_.isOpen()) {
        photoOrganizer_.tick(screen_, ts2::platform::ticksNs() / 1'000'000, lotLife_->funds());
        return;
    }
    if (dialogOpen()) {
        return;
    }
    const auto family = world.playedFamily();
    PhotoOrganizerDialog::Setup setup;
    setup.storytelling = openPackage_.parent_path() / "Storytelling";
    setup.album = snapshotAlbum();
    setup.newAlbum = uniqueNumber();
    setup.owner = ts2::content::formatted(data_.text(kUiText, kOwnerText), {family ? world.familyName(*family) : openName_});
    setup.albumPrice = asked->albumPrice;
    setup.printPrice = asked->printPrice;
    if (photoOrganizer_.open(screen_, uiWidth_, uiHeight_, std::move(setup), lotLife_->funds())) {
        endCameraDrag();
        pausedBeforePhotoOrder_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("photo organizer: the window's UI script is missing, nothing is ordered");
        world.answerPhotoOrder(std::nullopt);
    }
}

bool Game::photoOrderEvent(const ts2::platform::Event& e, int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (photoOrganizer_.event(screen_, e, x, y)) {
        return true;
    }
    if (const auto clicked = clickAt(x, y)) {
        answerPhotoOrder(photoOrganizer_.clicked(screen_, *clicked));
    }
    return true;
}

void Game::answerPhotoOrder(PhotoOrganizerDialog::Answer answer) {
    using Answer = PhotoOrganizerDialog::Answer;
    if (answer == Answer::None) {
        return;
    }
    std::optional<ts2::sim::World::PhotoOrder> order;
    if (answer == Answer::Album) {
        order = orderPhotoAlbum();
    } else if (answer == Answer::Print) {
        order = orderPhotoPrint();
    }
    if (order && !order->print) {
        photoOrganizer_.keepAlbum();
    }
    lotLife_->simulation().world().answerPhotoOrder(std::move(order));
    closePhotoOrder();
}

// The album put together in the organizer, written with the household's names.
std::optional<ts2::sim::World::PhotoOrder> Game::orderPhotoAlbum() {
    constexpr std::uint32_t kFamilyTitle = 0x00160008, kHouseholdTitle = 0x00C80001, kNeighborhoodTitle = 0x0084000F;  // string ids, leakcheck: ok
    constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A;
    const auto& world = lotLife_->simulation().world();
    ts2::content::PhotoAlbum album;
    album.number = photoOrganizer_.newAlbum();
    album.neighborhoodName = openName_;
    album.photos = photoOrganizer_.albumPhotos();
    if (const auto family = world.playedFamily()) {
        album.family = *family;
        album.familyName = world.familyName(*family);
        album.lot = static_cast<std::uint32_t>(world.lotNumber().value_or(0));
        album.lotName = world.lotName(world.lotNumber().value_or(0));
        album.title = ts2::content::formatted(data_.text(kUiText, world.studentHousehold(*family) ? kHouseholdTitle : kFamilyTitle), {album.familyName});
    } else {
        album.title = ts2::content::formatted(data_.text(kNeighborhoodText, kNeighborhoodTitle), {openName_});
    }
    if (!ts2::content::writePhotoAlbum(openPackage_.parent_path() / "Storytelling", album)) {
        return std::nullopt;
    }
    ts2::diag::info(std::format("photo album {:08x} ordered with {} photos", album.number, album.photos.size()));
    return ts2::sim::World::PhotoOrder{album.number, std::nullopt};
}

std::optional<ts2::sim::World::PhotoOrder> Game::orderPhotoPrint() {
    const auto* asked = lotLife_->simulation().world().photoOrderAsked();
    const auto photo = photoOrganizer_.picked();
    const auto picture = photo ? ts2::content::readPhoto(ts2::content::photoPicture(openPackage_.parent_path() / "Storytelling", *photo)) : std::nullopt;
    if (asked == nullptr || !picture) {
        ts2::diag::warning("photo organizer: the photo can't be read, nothing is ordered");
        return std::nullopt;
    }
    auto print = makeSnapshot(asked->material, *picture);
    if (!print) {
        return std::nullopt;
    }
    return ts2::sim::World::PhotoOrder{print->number, std::move(print->picture)};
}

void Game::closePhotoOrder() {
    if (!photoOrganizer_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforePhotoOrder_) {
        lotLife_->setPaused(*pausedBeforePhotoOrder_);
    }
    pausedBeforePhotoOrder_.reset();
    photoOrganizer_.close(screen_);
}

// A photo album's window. Pauses the game.
void Game::updatePhotoAlbum() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.photoAlbumAsked();
    if (asked == nullptr) {
        closePhotoAlbum();
        return;
    }
    if (photoAlbum_.isOpen() || dialogOpen()) {
        return;
    }
    const auto storytelling = openPackage_.parent_path() / "Storytelling";
    if (photoAlbum_.open(screen_, uiWidth_, uiHeight_, storytelling, ts2::content::readPhotoAlbum(storytelling, asked->album))) {
        endCameraDrag();
        pausedBeforePhotoAlbum_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("photo album: the window's UI script is missing");
        world.answerPhotoAlbum();
    }
}

bool Game::photoAlbumEvent(int x, int y) {
    cursors_.show(Cursors::kArrow);
    if (const auto clicked = clickAt(x, y); clicked && photoAlbum_.clicked(screen_, *clicked)) {
        lotLife_->simulation().world().answerPhotoAlbum();
        closePhotoAlbum();
    }
    return true;
}

// Escape closes either window.
bool Game::photoWindowKeys(const ts2::platform::Event& e) {
    using Type = ts2::platform::Event::Type;
    if ((!photoOrganizer_.isOpen() && !photoAlbum_.isOpen()) || quitBox_.isOpen() || e.type != Type::KeyDown || e.key != ts2::platform::Key::Escape) {
        return false;
    }
    if (photoOrganizer_.isOpen()) {
        answerPhotoOrder(PhotoOrganizerDialog::Answer::Closed);
    } else {
        lotLife_->simulation().world().answerPhotoAlbum();
        closePhotoAlbum();
    }
    return true;
}

void Game::closePhotoAlbum() {
    if (!photoAlbum_.isOpen()) {
        return;
    }
    if (lotLife_ && pausedBeforePhotoAlbum_) {
        lotLife_->setPaused(*pausedBeforePhotoAlbum_);
    }
    pausedBeforePhotoAlbum_.reset();
    photoAlbum_.close(screen_);
}

} // namespace app
