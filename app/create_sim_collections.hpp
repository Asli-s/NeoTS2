#pragma once

#include "collection_windows.hpp"
#include "formats/scenegraph.hpp"
#include "formats/tga.hpp"
#include "scene/buy_collections.hpp"

#include <cstdint>
#include <filesystem>
#include <future>
#include <optional>
#include <span>
#include <vector>

namespace app {

class CreateSimCollections {
public:
    bool read(const std::filesystem::path& folder);
    bool ready() const { return all_.has_value(); }
    std::vector<CollectionPage::Entry> entries(std::uint32_t kind, const ts2::scene::CatalogBins& bins) const;
    ts2::scene::BuyCollection* find(std::optional<std::uint64_t> id);

    std::optional<std::uint64_t> make(const MakeCollectionWindow::Answer& answer, const ts2::scene::CatalogBins& bins);
    void remove(std::uint64_t id);
    void add(std::uint64_t id, const ts2::scenegraph::Link& item);
    void takeOut(std::uint64_t id, const ts2::scenegraph::Link& item);
    void takeOutOfAll(std::span<const ts2::scenegraph::Link> items);

    void openMake(ts2::ui::Screen& screen, std::uint32_t kind);
    void openChoose(ts2::ui::Screen& screen, std::uint32_t kind, const ts2::scene::CatalogBins& bins, const ts2::scenegraph::Link& item);
    void showChoice(const ts2::scene::CatalogBins& bins, std::optional<std::uint64_t> chosen);
    bool windowOpen() const { return makeWindow.isOpen() || chooseWindow.isOpen(); }
    void event(const ts2::platform::Event& e, int x, int y);
    void tick();
    void close();

    MakeCollectionWindow makeWindow;
    ChooseCollectionWindow chooseWindow;
    std::uint32_t kind = 0;
    std::optional<ts2::scenegraph::Link> item;
    std::uint64_t asked = 0;

private:
    std::filesystem::path folder_;
    std::future<std::vector<ts2::scene::BuyCollection>> reading_;
    std::optional<std::vector<ts2::scene::BuyCollection>> all_;
    std::vector<ts2::tga::Pixels> icons_;
};

} // namespace app
