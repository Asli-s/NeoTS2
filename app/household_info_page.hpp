#pragma once

#include "card_sims.hpp"
#include "description_box.hpp"
#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace app {

// The lot card's Info page (the "Advanced" layout of the lot card script).
class HouseholdInfoPage {
public:
    static constexpr std::uint32_t kLayout = 0xc000;
    static constexpr std::uint32_t kEnter = 0xc002, kFriends = 0xc003, kBackToHouse = 0xc004, kBackToApartments = 0xc005, kClose = 0xc00a;

    // `layout` is the page's window, with the windows of other neighborhood types already hidden.
    void attach(ts2::ui::Screen& screen, int layout, std::function<void(std::uint32_t, std::int16_t)> given);

    struct Contents {
        std::string lot, household, worth, bio;
        bool apartment = false;  // its lot can't be renamed or packaged here
    };
    void show(const Contents& contents, const std::vector<CardSim>& sims);
    // The same Sim stays chosen.
    void setSims(const std::vector<CardSim>& sims);
    // True when `id` was a Sim's tab.
    bool clicked(std::uint32_t id);

    DescriptionBox& bio() { return bio_; }

private:
    void showTabs();
    void showChosen();
    // The game gives a Sim without an aspiration a random one when it shows here.
    void giveAspiration();

    ts2::ui::Screen* screen_ = nullptr;
    int layout_ = -1, details_ = -1;
    int meterFill_ = -1;
    ts2::tga::Pixels meterPicture_, meterGradient_;
    std::function<void(std::uint32_t, std::int16_t)> given_;
    std::string noBio_;
    DescriptionBox bio_;
    std::vector<CardSim> sims_;
    std::size_t chosen_ = 0;
};

} // namespace app
