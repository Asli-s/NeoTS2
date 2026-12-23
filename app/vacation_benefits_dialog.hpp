#pragma once

#include "benefit_popup.hpp"
#include "formats/tga.hpp"
#include "list_box_rows.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace app {

// "Choose Vacation Benefits" (Dialog type 0x4A, UI script 0xACDC6000), shown to a party home from a
// good vacation. Each Sim spends the same number of points on the six benefits, a point each, and
// Accept waits until all of them have.
class VacationBenefitsDialog {
public:
    static constexpr std::size_t kBenefits = 6;
    using Chosen = std::array<bool, kBenefits>;
    using PictureOf = std::function<const ts2::tga::Pixels*(std::size_t benefit)>;
    struct Traveller {
        std::int16_t neighbor = 0;
        std::string name;
        const ts2::tga::Pixels* picture = nullptr;
        Chosen chosen{};
    };
    struct Texts {
        std::vector<std::string> benefits;  // each benefit's "title|body"
        std::string accept, notYet;         // Accept's tip when it can be pressed and when it can't
    };
    // Shows the dialog over everything, in the middle of a `width` x `height` screen, with the first
    // Sim picked. False when a script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Texts texts, int points, std::vector<Traveller> travellers, PictureOf pictureOf);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    const std::vector<Traveller>& travellers() const { return travellers_; }
    void updatePictures(ts2::ui::Screen& screen, const std::function<const ts2::tga::Pixels*(std::int16_t)>& pictureOf);
    // A released button or a click on a row. True for Accept.
    bool clicked(ts2::ui::Screen& screen, int window);
    // The mouse at (x, y) in screen pixels: a benefit's popup shows while the mouse is on its button.
    void mouseAt(ts2::ui::Screen& screen, int x, int y);
    // Moves the popup's fade on. Call it every frame.
    void tick() { popup_.tick(); }
    ListBoxRows& list() { return list_; }

private:
    void refresh(ts2::ui::Screen& screen);
    void showPortrait(ts2::ui::Screen& screen);
    int pointsLeft(const Traveller& sim) const;

    int root_ = -1;
    int modalBefore_ = -1;
    int points_ = 0;
    Texts texts_;
    std::vector<Traveller> travellers_;
    std::vector<int> rows_;
    std::size_t picked_ = 0;
    std::array<int, kBenefits> cells_{};
    PictureOf pictureOf_;
    ts2::tga::Pixels shape_;  // the benefit pictures' shape
    BenefitPopup popup_;
    ListBoxRows list_;
};

} // namespace app
