#pragma once

#include "collection_page.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace app {

class CreateSimStrip {
public:
    enum class Click { None, Taken, New, Delete, Add, Remove };

    void attach(ts2::ui::Screen& screen, int page, std::uint32_t kind);
    std::uint32_t kind() const { return kind_; }
    void setEntries(ts2::ui::Screen& screen, std::vector<CollectionPage::Entry> entries);
    void showAll(ts2::ui::Screen& screen);
    bool collecting() const { return alwaysShown_ ? chosen_.has_value() : collecting_; }
    std::optional<std::uint64_t> chosen() const { return chosen_; }
    void choose(ts2::ui::Screen& screen, std::uint64_t id);
    Click clicked(ts2::ui::Screen& screen, int window);
    void showButtons(ts2::ui::Screen& screen, bool picked);
    bool takeChanged();

private:
    void show(ts2::ui::Screen& screen);
    std::optional<std::size_t> placeOf(std::optional<std::uint64_t> id) const;

    int page_ = -1, strip_ = -1;
    std::uint32_t kind_ = 0;
    bool alwaysShown_ = false;
    bool collecting_ = false;
    bool changed_ = false;
    std::vector<CollectionPage::Entry> entries_;
    std::optional<std::uint64_t> chosen_;
    CollectionPage cells_;
};

} // namespace app
