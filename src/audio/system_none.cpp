// Audio without SDL 3: the SDL 1.2 build has no audio backend yet, so sounds are silent and the
// reason is logged once. The interface is the same as system.cpp's.
#include "audio/system.hpp"

#include "diag/log.hpp"

namespace ts2::audio {

struct System::Impl {};

System::System() : impl_(std::make_unique<Impl>()) {}
System::~System() = default;

void System::addInstall(const std::filesystem::path&) {
    diag::warnOnce("this build has no audio: sounds are silent (audio needs SDL 3)");
}

bool System::ready() const { return false; }
void System::setPerformanceLevel(int) {}
int System::performanceLevel() const { return 1; }
void System::play(const Event&) {}
void System::stopObject(std::int16_t) {}
void System::stopAll() {}
std::vector<std::int16_t> System::takeMusicCues() { return {}; }
void System::setPaused(bool) {}
void System::setAway(bool) {}
void System::setSpeed(int) {}
const Tuning& System::tuning() const {
    static const Tuning defaults;
    return defaults;
}
void System::setListener(const Vec3&, const Vec3&, const Vec3&, const Vec3&, const Vec3&) {}
void System::updateCovered(const std::function<bool(std::int16_t)>&) {}
void System::setViewedLevel(std::optional<int>) {}
void System::updatePositions(const std::function<std::optional<Vec3>(std::int16_t)>&) {}
void System::setAmbience(std::optional<AmbienceScene>) {}
void System::update() {}
void System::startMenuMusic() {}
void System::endMenuMusic() {}
void System::enterMusic(Music) {}
void System::lotShown() {}
void System::startCredits() {}
void System::endCredits() {}
void System::previewSong(std::string_view, std::uint32_t) {}
void System::previewCustomSong(const CustomSong&) {}
std::uint32_t System::previewedSong() const { return 0; }
void System::stopPreview() {}
void System::endPreviews() {}
void System::setMusicFolder(const std::filesystem::path&) {}
void System::updateRooms(const std::function<std::optional<RoomAndLevel>(std::int16_t)>&) {}
std::vector<std::string> System::customStationNames() const {
    return {};
}
std::vector<MusicSong> System::customSongs(std::size_t) { return {}; }
void System::saveCustomStation(std::optional<std::size_t>, CustomStation) {}
void System::removeCustomStation(std::size_t) {}
std::vector<std::string> System::categoriesWithSongs() const { return {}; }
std::vector<std::string> System::musicStations(std::string_view) { return {}; }
std::string System::musicTitle(std::string_view) { return {}; }
std::vector<MusicSong> System::musicSongs(std::string_view) { return {}; }
void System::setSongOn(std::string_view, std::uint32_t, bool) {}
std::uint32_t System::playUi(std::string_view) { return 0; }
std::uint32_t System::playUiId(std::uint32_t) { return 0; }
void System::stop(std::uint32_t) {}
void System::end(std::uint32_t) {}
std::uint32_t System::playEffect(std::uint32_t, const Vec3&) { return 0; }
void System::move(std::uint32_t, const Vec3&) {}
std::uint32_t System::playMovie(std::shared_ptr<const Pcm>, std::int16_t, const Vec3&, float, double) { return 0; }
std::optional<double> System::movieTime(std::uint32_t) const { return std::nullopt; }
void System::seekMovie(std::uint32_t, double) {}

double System::playName(std::string_view) {
    diag::warnOnce("this build has no audio: sounds are silent (audio needs SDL 3)");
    return 0;
}

} // namespace ts2::audio
