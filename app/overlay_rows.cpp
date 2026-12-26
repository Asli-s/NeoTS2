#include "overlay_rows.hpp"

#include "content/ui_meters.hpp"
#include "pack_marks.hpp"
#include "plan_outfit_dialog.hpp"

#include <algorithm>
#include <cstdlib>
#include <string_view>
#include <tuple>

namespace app {

namespace {

constexpr std::uint32_t kImages = 0x499DB772;
constexpr std::uint32_t kOverlayGrid = 0x4011, kOverlayPrevious = 0x4008, kOverlayNext = 0x4009, kOverlayBar = 0xEC8D06FF;
constexpr std::uint32_t kOverlayIcon = 0xADA5FB3D, kOverlayItem = 0xCB980E93, kConstantsTable = 0xACA52919;
constexpr std::uint32_t kNoneSlash = 0x3, kOverlayButton = 0x5, kOverlayPicture = 0x6, kOverlayShape = 0xCB002255;
constexpr std::uint32_t kDrawnPicture = 0x6, kDrawnShape = 0xCF090965, kCasItem = 0xCB980E53, kCasShape = 0xCA200705;
constexpr std::uint32_t kEyeItem = 0xCB980E65, kPetEyeItem = 0xFEEDCACB, kEyeShape = 0xCA200870;
constexpr std::uint32_t kFurItem = 0xFEEDDEAD, kEarItem = 0xFEEDCA09, kDisabledCover = 0xAA;
constexpr std::uint32_t kBodyOptions = 0x519D219A, kBodyOptionsTable = 0x919D8269;
constexpr std::uint32_t kCoatColourItem = 0xFEEDCACE;
constexpr std::uint32_t kMarkingItem = 0xFEEDBAA2, kMarkingShape = 0xFEEE9190, kCollarItem = 0xFEEDCACF, kCollarShape = 0xFEEDCC94;
constexpr std::uint32_t kUiImageType = 0x856DDBAC;
constexpr int kOverlayColumns = 4, kOverlaysPerPage = 4;
constexpr int kMaxPerPage = 64;

std::uint32_t pictureShape(std::uint32_t itemScript) {
    switch (itemScript) {
    case kCasItem:
    case kEarItem: return kCasShape;
    case kMarkingItem: return kMarkingShape;
    case kFurItem:
    case kCollarItem: return kCollarShape;
    default: return kDrawnShape;
    }
}

} // namespace

std::uint32_t tableNumber(const std::vector<std::string>& lines, std::string_view name, std::uint32_t fallback) {
    for (const auto& line : lines) {
        if (line.size() > name.size() && line.compare(0, name.size(), name) == 0 && line[name.size()] == '=') {
            return static_cast<std::uint32_t>(std::strtoul(line.c_str() + name.size() + 1, nullptr, 0));
        }
    }
    return fallback;
}

namespace {

bool tableFlag(const std::vector<std::string>& lines, std::string_view name) {
    for (const auto& line : lines) {
        if (line.size() > name.size() && line.compare(0, name.size(), name) == 0 && line[name.size()] == '=') {
            return line.compare(name.size() + 1, std::string::npos, "true") == 0;
        }
    }
    return false;
}

} // namespace

std::pair<std::size_t, std::size_t> scriptGridSize(const std::vector<std::string>& constants, const char* columnsName,
                                                   const char* perPageName, int columns, int perPage) {
    const int page = std::clamp(ts2::ui::Screen::constantOf(constants, perPageName, perPage), 1, kMaxPerPage);
    const int across = std::clamp(ts2::ui::Screen::constantOf(constants, columnsName, columns), 1, page);
    return {static_cast<std::size_t>(across), static_cast<std::size_t>(page)};
}

void OverlayRows::attach(ts2::ui::Screen& screen, int root, std::span<const Kinds> rows, BarPictures bar) {
    clear();
    root_ = root;
    rows_.resize(rows.size());
    for (std::size_t i = 0; i < rows.size(); ++i) {
        auto& row = rows_[i];
        row.component = rows[i].component;
        row.subtypes = rows[i].subtypes;
        row.bins = rows[i].bins;
        row.swap = rows[i].swap;
        const int component = screen.find(root, row.component);
        row.bar.attach(screen, component >= 0 ? screen.find(component, kOverlayBar) : -1, kImages, bar.track, bar.thumb, true);
        const bool bodyOptions = row.component == kBodyOptions;
        const auto constants = screen.childTexts(component >= 0 ? screen.find(component, bodyOptions ? kBodyOptionsTable : kConstantsTable) : -1);
        std::tie(row.columns, row.perPage) =
            bodyOptions ? scriptGridSize(constants, "kCAFBodyOptionGridNumColumns", "kCAFBodyOptionGridNumPerPage", kOverlayColumns, kOverlaysPerPage)
                        : scriptGridSize(constants, "kOverlayGridNumColumns", "kOverlayGridNumPerPage", kOverlayColumns, kOverlaysPerPage);
        row.itemScript = tableNumber(constants, bodyOptions ? "kCAFBodyOptionThumbnailScriptId" : "kOverlayThumbnailScriptId", kOverlayItem);
        row.none = tableFlag(constants, "kUseRemoveOverlaysButton");
    }
}

void OverlayRows::clear() {
    root_ = -1;
    rows_.clear();
    source_ = {};
    worn_.clear();
    faceTone_.clear();
    swatches_.clear();
    pictures_.clear();
}

void OverlayRows::setSource(Source source, std::vector<std::string> worn, std::string faceTone) {
    source_ = std::move(source);
    worn_ = std::move(worn);
    faceTone_ = std::move(faceTone);
    for (auto& row : rows_) {
        row.built = false;
    }
}

void OverlayRows::setFaceTone(std::string tone) {
    faceTone_ = std::move(tone);
    for (auto& row : rows_) {
        row.built = false;
    }
}

void OverlayRows::setKinds(std::size_t row, std::vector<std::uint32_t> subtypes, std::vector<std::uint32_t> bins) {
    auto& r = rows_[row];
    if (r.subtypes != subtypes || r.bins != bins) {
        r.subtypes = std::move(subtypes);
        r.bins = std::move(bins);
        r.built = false;
    }
}

bool OverlayRows::offers(const std::vector<std::uint32_t>& subtypes, const std::vector<std::uint32_t>& bins) const {
    return source_.overlaysOf && !source_.overlaysOf(subtypes, bins, faceTone_).empty();
}

// A list of the none button alone is left empty.
void OverlayRows::fill(ts2::ui::Screen& screen, std::size_t index) {
    auto& row = rows_[index];
    if (!row.built) {
        row.built = true;
        const std::size_t first = std::exchange(row.keepsPage, false) ? row.first : 0;
        row.choices.clear();
        if (row.none) {
            row.choices.push_back({});
        }
        if (source_.overlaysOf) {
            const auto found = source_.overlaysOf(row.subtypes, row.bins, faceTone_);
            row.choices.insert(row.choices.end(), found.begin(), found.end());
        }
        if (row.none && row.choices.size() == 1) {
            row.choices.clear();
        }
        row.first = row.choices.empty() ? 0 : std::min(first, (row.choices.size() - 1) / row.perPage * row.perPage);
    }
    show(screen, row);
}

// The none button is marked when the Sim wears none of the row's choices.
void OverlayRows::show(ts2::ui::Screen& screen, Row& row) {
    for (const int item : row.items) {
        screen.remove(item);
    }
    row.items.clear();
    const int component = root_ >= 0 ? screen.find(root_, row.component) : -1;
    if (component < 0) {
        return;
    }
    const auto wears = [&](const std::string& family) { return std::find(worn_.begin(), worn_.end(), family) != worn_.end(); };
    const bool wornAny =
        std::any_of(row.choices.begin(), row.choices.end(), [&](const Choice& c) { return !c.family.empty() && wears(c.family); });
    if (const int grid = screen.find(component, kOverlayGrid); grid >= 0) {
        constexpr std::uint32_t kScripts = 0xA99D8A11;
        const std::size_t last = std::min(row.choices.size(), row.first + row.perPage);
        for (std::size_t i = row.first; i < last; ++i) {
            const std::size_t at = i - row.first;
            const int item = screen.load(kScripts, row.itemScript, 0, 0, grid);
            if (item < 0) {
                continue;
            }
            screen.move(item, static_cast<int>(at % row.columns) * screen.width(item), static_cast<int>(at / row.columns) * screen.height(item));
            row.items.push_back(item);
            const auto& choice = row.choices[i];
            showPackMarks(screen, item, choice.family.empty() ? kNoPackMark : choice.product);
            if (const int slash = screen.find(item, kNoneSlash); slash >= 0) {
                screen.setVisible(slash, choice.family.empty());
            }
            if (const int button = screen.find(item, kOverlayButton); button >= 0) {
                screen.setChecked(button, choice.family.empty() ? !wornAny : wears(choice.family));
            }
            // The makeup, eye colour and coat colour rows show catalog icons, the others pictures of the face wearing them.
            const bool eyes = row.itemScript == kEyeItem || row.itemScript == kPetEyeItem;
            const bool icons = eyes || row.itemScript == kOverlayItem || row.itemScript == kCoatColourItem;
            screen.setVisible(screen.find(item, kDisabledCover), choice.disabled);
            if (!choice.family.empty() && !icons) {
                auto [kept, drawn] = pictures_.try_emplace({choice.family, faceTone_});
                if (drawn) {
                    if (auto picture = source_.pictureOf ? source_.pictureOf(choice, faceTone_) : std::nullopt) {
                        const auto shape = screen.data().image(kImages, pictureShape(row.itemScript));
                        kept->second = shape ? framedClothingPicture(std::move(*picture), *shape) : std::move(*picture);
                    }
                }
                if (const int window = screen.find(item, kDrawnPicture); window >= 0 && kept->second) {
                    screen.setImage(window, *kept->second);
                }
            } else if (!choice.family.empty() && choice.icon && choice.icon->type == kUiImageType) {
                auto [kept, made] = swatches_.try_emplace(choice.family);
                if (made) {
                    const auto shape = screen.data().image(kImages, eyes ? kEyeShape : kOverlayShape);
                    const auto icon = screen.data().image(choice.icon->group, choice.icon->instance);
                    if (shape && icon) {
                        kept->second = ts2::content::masked(ts2::content::cubicScaled(*icon, shape->width, shape->height), *shape);
                    }
                }
                const int picture = screen.find(item, kOverlayPicture);
                if (picture >= 0 && kept->second) {
                    screen.setImage(picture, *kept->second);
                }
            }
        }
    }
    // The delete button shows only while the Sim wears a choice from Downloads.
    if (const int remove = screen.find(component, kDeleteCustomButton); remove >= 0) {
        screen.setVisible(remove, std::any_of(row.choices.begin(), row.choices.end(),
                                              [&](const Choice& c) { return c.deletable && wears(c.family); }));
    }
    if (const int next = screen.find(component, kOverlayNext); next >= 0) {
        screen.setVisible(next, row.choices.size() > row.first + row.perPage);
    }
    if (const int previous = screen.find(component, kOverlayPrevious); previous >= 0) {
        screen.setVisible(previous, row.first != 0);
    }
    if (const int icon = screen.find(component, kOverlayIcon); icon >= 0) {
        screen.setEnabled(icon, !row.choices.empty());
    }
    const int pages = static_cast<int>((row.choices.size() + row.perPage - 1) / row.perPage);
    row.bar.set(screen, pages, 1, static_cast<int>(row.first / row.perPage));
}

// A choice takes the place of the first worn overlay of its bin (or goes last), clicking the one
// worn takes it off, and the none button takes off every one the row lists.
void OverlayRows::pick(ts2::ui::Screen& screen, Row& row, const Choice& choice) {
    const auto inRow = [&](const std::string& family) {
        return std::any_of(row.choices.begin(), row.choices.end(), [&](const Choice& c) { return !c.family.empty() && c.family == family; });
    };
    const bool wasWorn = !choice.family.empty() && std::find(worn_.begin(), worn_.end(), choice.family) != worn_.end();
    picked_ = choice.family;
    if (row.swap) {
        if (!wasWorn && !choice.family.empty()) {
            if (const auto old = std::find_if(worn_.begin(), worn_.end(), inRow); old != worn_.end()) {
                *old = choice.family;
            } else {
                worn_.push_back(choice.family);
            }
        }
    } else if (choice.family.empty()) {
        std::erase_if(worn_, inRow);
    } else if (wasWorn) {
        std::erase(worn_, choice.family);
    } else {
        const auto sameBin = std::find_if(worn_.begin(), worn_.end(), [&](const std::string& family) {
            const auto bin = source_.binOf ? source_.binOf(family) : std::nullopt;
            return bin && *bin == choice.bin;
        });
        if (sameBin != worn_.end()) {
            *sameBin = choice.family;
        } else {
            worn_.push_back(choice.family);
        }
    }
    show(screen, row);
}

std::optional<std::string> OverlayRows::toDelete(const ts2::ui::Screen& screen, int window) {
    const Row* row = root_ >= 0 && window >= 0 && screen.id(window) == kDeleteCustomButton ? rowOf(screen, window) : nullptr;
    if (row == nullptr) {
        return std::nullopt;
    }
    for (const auto& choice : row->choices) {
        if (choice.deletable && std::find(worn_.begin(), worn_.end(), choice.family) != worn_.end()) {
            return choice.family;
        }
    }
    return std::nullopt;
}

void OverlayRows::relist(bool keepsPage) {
    for (auto& row : rows_) {
        row.built = false;
        row.keepsPage = keepsPage;
    }
}

OverlayRows::Row* OverlayRows::rowOf(const ts2::ui::Screen& screen, int window) {
    for (int w = window; w >= 0; w = screen.parent(w)) {
        for (auto& row : rows_) {
            if (screen.id(w) == row.component) {
                return &row;
            }
        }
    }
    return nullptr;
}

bool OverlayRows::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    bool took = false;
    for (auto& row : rows_) {
        took = took || (e.type == ts2::platform::Event::Type::MouseDown && row.bar.hit(screen, x, y) != GameScrollBar::Part::None);
        if (row.bar.mouseEvent(screen, e, x, y, ts2::platform::ticksNs() / 1'000'000)) {
            row.first = static_cast<std::size_t>(row.bar.value()) * row.perPage;
            show(screen, row);
        }
        took = took || row.bar.holdsMouse();
    }
    return took;
}

void OverlayRows::tick(ts2::ui::Screen& screen) {
    for (auto& row : rows_) {
        if (row.bar.tick(screen, ts2::platform::ticksNs() / 1'000'000)) {
            row.first = static_cast<std::size_t>(row.bar.value()) * row.perPage;
            show(screen, row);
        }
    }
}

std::optional<bool> OverlayRows::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if (id != kOverlayNext && id != kOverlayPrevious && id != kOverlayButton) {
        return std::nullopt;
    }
    Row* row = rowOf(screen, window);
    if (row == nullptr) {
        return std::nullopt;
    }
    if (id == kOverlayButton) {
        const auto at = std::find(row->items.begin(), row->items.end(), screen.parent(window));
        const std::size_t i = row->first + static_cast<std::size_t>(at - row->items.begin());
        if (at == row->items.end() || i >= row->choices.size()) {
            return false;
        }
        const auto before = worn_;
        pick(screen, *row, row->choices[i]);
        return worn_ != before;
    }
    if (id == kOverlayNext && row->choices.size() > row->first + row->perPage) {
        row->first += row->perPage;
    } else if (id == kOverlayPrevious) {
        row->first = row->first > row->perPage ? row->first - row->perPage : 0;
    }
    show(screen, *row);
    return false;
}

} // namespace app
