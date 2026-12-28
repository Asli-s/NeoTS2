#include "game.hpp"

#include <cstdint>

namespace app {

AudioOptionsPanel& Game::shownAudioOptions() {
    return createSim_ ? createSimOptions_.audioOptions() : openAudioOptions();
}

void Game::updateCustomStations(std::uint64_t ms) {
    // Until the music is indexed a station's songs are unknown, and saving it would lose them.
    if (shownAudioOptions().takeCustomStations() && audio_ && audio_->ready() && !customStations_.isOpen()) {
        customStations_.open(screen_, uiWidth_, uiHeight_, *audio_);
    }
    customStations_.tick(screen_, ms);
}

void Game::turnMusicOn() {
    AudioOptionsPanel& panel = shownAudioOptions();
    panel.turnMusicOn();
    if (!panel.takeChanged()) {
        return;
    }
    if (createSim_) {
        createSimOptionChanged(CreateSimOptions::Result::AudioChanged);
    } else {
        (inLot_ ? hoodUi_.audioOptions() : lotUi_.audioOptions()).takeSettings(panel);
        applyAudioOptions();
    }
}

bool Game::customStationsEvent(const ts2::platform::Event& e) {
    using Type = ts2::platform::Event::Type;
    const bool mouse = e.type == Type::MouseMotion || e.type == Type::MouseDown || e.type == Type::MouseUp || e.type == Type::MouseWheel;
    if (!customStations_.isOpen() || quitBox_.isOpen() || errorBox_.isOpen() || (!mouse && e.type != Type::KeyDown && e.type != Type::Text)) {
        return false;
    }
    if ((e.type == Type::MouseDown || e.type == Type::MouseUp) && e.button == ts2::platform::MouseButton::Left) {
        down_ = e.type == Type::MouseDown;
    }
    const auto [x, y] = scriptedMouse_ ? toUi(e.x, e.y) : mouseOnUi();
    if (!customStations_.event(screen_, e, x, y) && mouse) {
        cursors_.show(Cursors::kArrow);
        if (const auto clicked = clickAt(x, y)) {
            customStations_.clicked(screen_, *clicked);
        }
    }
    if (customStations_.takeMusicOn()) {
        turnMusicOn();
    }
    return true;
}

} // namespace app
