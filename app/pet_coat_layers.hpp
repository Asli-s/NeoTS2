#pragma once

#include "game_scroll_bar.hpp"
#include "overlay_rows.hpp"
#include "platform/platform.hpp"
#include "sim/pet_look_edit.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace app {

std::vector<std::string> catalogFamilies(const std::vector<std::string>& guids);
std::vector<std::string> dashedGuids(const std::vector<std::string>& families);

class PetCoatLayers {
public:
    struct Source {
        OverlayRows::Source overlays;
        std::function<std::string(const std::string& family)> nameOf;
    };

    void attach(ts2::ui::Screen& screen, int page);
    void setSource(ts2::ui::Screen& screen, Source source, std::uint32_t species);
    void setLook(const ts2::sim::PetLook& look, bool keepPicked);
    void show(ts2::ui::Screen& screen);

    bool clicked(ts2::ui::Screen& screen, int window);
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    bool tick(ts2::ui::Screen& screen);
    const ts2::sim::PetLook& look() const { return look_; }

private:
    std::size_t lastFirstLayer() const;
    void showLayers(ts2::ui::Screen& screen);
    void showPicked(ts2::ui::Screen& screen);
    void showFur(ts2::ui::Screen& screen);
    void pickLayer(ts2::ui::Screen& screen, std::size_t layer);
    void setLayers(ts2::ui::Screen& screen, std::vector<ts2::sim::CoatMark> layers, std::size_t picked);
    bool clickedLayers(ts2::ui::Screen& screen, int window, std::uint32_t id);
    void followLayerBar(ts2::ui::Screen& screen);

    int page_ = -1;
    Source source_;
    std::uint32_t species_ = 2;
    ts2::sim::PetLook look_;
    std::vector<ts2::sim::CoatMark> layers_;
    std::size_t picked_ = 0, firstLayer_ = 0;
    std::size_t layersShown_ = 2;
    std::uint32_t layerItem_ = 0;
    std::vector<int> layerRows_;
    GameScrollBar layerBar_, amountBar_;
    OverlayRows colours_, markings_;
};

} // namespace app
