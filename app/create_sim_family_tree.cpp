#include "create_sim_family_tree.hpp"

#include "content/ui_meters.hpp"
#include "dialog_fills.hpp"
#include "sim/create_sim_tree_layout.hpp"

#include <algorithm>
#include <cstdlib>
#include <format>

namespace app {

namespace {

using ts2::sim::castie::Choice;

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x2C054EF0, kNodeScript = 0xCB980E67, kImages = 0x499DB772;
constexpr std::uint32_t kArea = 0x2000, kAccept = 0xCC33DE0B, kCancel = 0xCC33DE1F;
constexpr std::uint32_t kNodePortrait = 2, kNodeButton = 3, kPortraitShape = 0xAB202050;
// Pixels the mouse moves with the button held before a press becomes a drag.
constexpr int kDragStart = 4;

int left(const ts2::ui::Screen& screen, int window) {
    int x = 0;
    for (; window >= 0; window = screen.parent(window)) {
        x += screen.x(window);
    }
    return x;
}

int top(const ts2::ui::Screen& screen, int window) {
    int y = 0;
    for (; window >= 0; window = screen.parent(window)) {
        y += screen.y(window);
    }
    return y;
}

} // namespace

void CreateSimFamilyTree::open(ts2::ui::Screen& screen, int width, int height, const std::vector<Sim>& sims, bool college) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return;
    }
    college_ = college;
    sims_ = sims;
    household_.clear();
    for (const auto& sim : sims_) {
        auto member = sim.member;
        member.ties = ts2::sim::castie::pageCopy(member.ties);
        household_[sim.neighbor] = member;
    }
    shape_ = screen.data().image(kImages, kPortraitShape);
    paintFills(screen, root_, kScripts, kScript);
    area_ = screen.find(root_, kArea);
    modalBefore_ = screen.modal();
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    rebuild(screen);
}

void CreateSimFamilyTree::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    chooser_.close(screen);
    endDrag(screen);
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = area_ = modalBefore_ = -1;
    nodes_.clear();
    pieces_.clear();
    sims_.clear();
}

// A tree bigger than the area makes the area bigger.
void CreateSimFamilyTree::rebuild(ts2::ui::Screen& screen) {
    for (const auto& [id, node] : nodes_) {
        screen.remove(node);
    }
    for (const int piece : pieces_) {
        screen.remove(piece);
    }
    nodes_.clear();
    pieces_.clear();
    if (area_ < 0) {
        return;
    }
    int nodeWidth = 50, nodeHeight = 46;
    if (const int sample = screen.load(kScripts, kNodeScript, 0, 0); sample >= 0) {
        nodeWidth = screen.width(sample);
        nodeHeight = screen.height(sample);
        screen.remove(sample);
    }
    const auto tree = ts2::sim::castie::layoutTree(household_, nodeWidth, nodeHeight);
    screen.resize(area_, std::max(screen.width(area_), tree.width), std::max(screen.height(area_), tree.height));
    const int dx = (screen.width(area_) - tree.width) / 2, dy = (screen.height(area_) - tree.height) / 2;
    for (const auto& sim : sims_) {
        const auto at = tree.nodes.find(sim.neighbor);
        if (at == tree.nodes.end()) {
            continue;
        }
        const int node = screen.load(kScripts, kNodeScript, at->second.left + dx, at->second.top + dy, area_);
        if (node < 0) {
            continue;
        }
        nodes_[sim.neighbor] = node;
        if (const int button = screen.find(node, kNodeButton); button >= 0) {
            screen.setTip(button, sim.name);
        }
        if (sim.portrait != nullptr && shape_) {
            const int portrait = screen.find(node, kNodePortrait);
            screen.setImage(portrait, ts2::content::masked(ts2::content::cubicScaled(*sim.portrait, shape_->width, shape_->height), *shape_));
        }
    }
    // The line pieces are drawn over the nodes.
    std::map<std::uint32_t, std::optional<ts2::tga::Pixels>> pictures;
    for (const auto& line : tree.lines) {
        auto& picture = pictures[line.image];
        if (!picture) {
            picture = screen.data().image(kImages, line.image);
        }
        const ts2::ui::Window window{{{"iid", "IGZWinBMP"},
                                      {"winflag_visible", "yes"},
                                      {"winflag_ignoremouse", "yes"},
                                      {"area", std::format("(0,0,{},{})", line.rect.width(), line.rect.height())}},
                                     {}};
        const int piece = screen.addWindows({window}, line.rect.left + dx, line.rect.top + dy, area_);
        if (piece >= 0) {
            if (picture) {
                screen.setImage(piece, *picture);
            }
            pieces_.push_back(piece);
        }
    }
}

std::optional<std::int16_t> CreateSimFamilyTree::nodeAt(ts2::ui::Screen& screen, int x, int y) const {
    for (const auto& [id, node] : nodes_) {
        const int button = screen.find(node, kNodeButton);
        const int window = button >= 0 ? button : node;
        const int l = left(screen, window), t = top(screen, window);
        if (x >= l && x < l + screen.width(window) && y >= t && y < t + screen.height(window)) {
            return id;
        }
    }
    return std::nullopt;
}

void CreateSimFamilyTree::endDrag(ts2::ui::Screen& screen) {
    if (dragPicture_ >= 0) {
        screen.remove(dragPicture_);
    }
    dragPicture_ = -1;
    dragging_ = false;
    pressed_.reset();
}

bool CreateSimFamilyTree::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    if (root_ < 0 || chooser_.isOpen()) {
        return false;
    }
    if (e.type == Type::MouseDown && e.button == ts2::platform::MouseButton::Left) {
        pressed_ = nodeAt(screen, x, y);
        pressX_ = x;
        pressY_ = y;
        return false;
    }
    if (e.type == Type::MouseMotion && pressed_) {
        if (!dragging_ && std::abs(x - pressX_) + std::abs(y - pressY_) >= kDragStart) {
            dragging_ = true;
            const auto sim = std::find_if(sims_.begin(), sims_.end(), [&](const Sim& s) { return s.neighbor == *pressed_; });
            const int node = nodes_.at(*pressed_);
            const int portrait = screen.find(node, kNodePortrait);
            const ts2::ui::Window window{{{"iid", "IGZWinBMP"},
                                          {"winflag_visible", "yes"},
                                          {"winflag_ignoremouse", "yes"},
                                          {"area", std::format("(0,0,{},{})", screen.width(portrait), screen.height(portrait))}},
                                         {}};
            dragPicture_ = screen.addWindows({window}, 0, 0);
            if (dragPicture_ >= 0 && sim != sims_.end() && sim->portrait != nullptr && shape_) {
                screen.setImage(dragPicture_, ts2::content::masked(ts2::content::cubicScaled(*sim->portrait, shape_->width, shape_->height), *shape_));
            }
        }
        if (dragPicture_ >= 0) {
            screen.move(dragPicture_, x - screen.width(dragPicture_) / 2, y - screen.height(dragPicture_) / 2);
            screen.raise(dragPicture_);
        }
        return dragging_;
    }
    // The release still goes to the screen, to let go of the pressed button.
    if (e.type == Type::MouseUp && e.button == ts2::platform::MouseButton::Left && pressed_) {
        const bool dragged = dragging_;
        const std::int16_t source = *pressed_;
        endDrag(screen);
        if (dragged) {
            if (const auto target = nodeAt(screen, x, y); target && *target != source) {
                drop(screen, source, *target);
            }
        }
    }
    return false;
}

void CreateSimFamilyTree::drop(ts2::ui::Screen& screen, std::int16_t source, std::int16_t target) {
    const auto& a = household_.at(source);
    const auto& b = household_.at(target);
    if (!ts2::sim::castie::opensChooser(a, b)) {
        rebuild(screen);
        return;
    }
    const auto nameOf = [&](std::int16_t id) {
        const auto it = std::find_if(sims_.begin(), sims_.end(), [&](const Sim& s) { return s.neighbor == id; });
        return it != sims_.end() ? it->name : std::string{};
    };
    const Choice now = ts2::sim::castie::current(household_, source, target);
    const Choice first = now != Choice::None ? now : ts2::sim::castie::preselected(a, b);
    source_ = source;
    target_ = target;
    chooser_.open(screen, root_, nameOf(source), nameOf(target), ts2::sim::castie::offered(a, b, college_), first);
}

void CreateSimFamilyTree::answer(ts2::ui::Screen& screen, Choice choice) {
    chooser_.close(screen);
    if (choice != Choice::None && choice != ts2::sim::castie::current(household_, source_, target_)) {
        ts2::sim::castie::apply(household_, source_, target_, choice);
    }
    rebuild(screen);
}

CreateSimFamilyTree::Result CreateSimFamilyTree::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0) {
        return Result::None;
    }
    if (chooser_.isOpen()) {
        if (const auto choice = chooser_.clicked(screen, window)) {
            answer(screen, *choice);
        }
        return Result::None;
    }
    const std::uint32_t id = screen.id(window);
    return id == kAccept ? Result::Accept : id == kCancel ? Result::Cancel : Result::None;
}

CreateSimFamilyTree::Result CreateSimFamilyTree::key(ts2::ui::Screen& screen, bool accept) {
    if (chooser_.isOpen()) {
        answer(screen, chooser_.answer(accept));
        return Result::None;
    }
    return accept ? Result::Accept : Result::Cancel;
}

} // namespace app
