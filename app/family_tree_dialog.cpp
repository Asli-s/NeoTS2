#include "family_tree_dialog.hpp"

#include "content/ui_meters.hpp"

#include <algorithm>
#include <chrono>
#include <format>

namespace app {

namespace {

using ts2::famt::TieType;

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x49065190, kNodeScript = 0x49065191, kImages = 0x499DB772;
constexpr std::uint32_t kTitle = 0xECACD249, kArea = 0x2000, kHighlight = 0x0DA1F074, kOk = 0xCC33DE1F;
// The scroll bars and their track and thumb pictures, as the script names them.
constexpr std::uint32_t kVerticalBar = 0x0D29FEA8, kHorizontalBar = 0x2D29FEC7;
constexpr std::uint32_t kVerticalTrack = 0xAB201995, kVerticalThumb = 0xAB201990, kHorizontalTrack = 0xAB201985, kHorizontalThumb = 0xAB201670;
// A node's windows: its round background (whose picture the portrait is cut to), the portrait's
// shadow, the portrait, the button and the three dots shown when the Sim has family not shown.
constexpr std::uint32_t kBackground = 1, kThumbnail = 2, kButton = 3, kMore = 4, kShadow = 5;
// The lines' pictures. A vertical tile stretched down, horizontal tiles with the stroke at their top
// or bottom stretched across, the four rounded corners and the dashed line to a half brother or sister.
constexpr std::uint32_t kVertical = 0xAB202041, kHorizontalTop = 0xAB202045, kHorizontalBottom = 0xAB202047;
constexpr std::uint32_t kDownTurnLeft = 0xAB202020, kDownTurnRight = 0xAB202025, kFromLeftDown = 0xAB202030, kFromRightDown = 0xAB202035;
constexpr std::uint32_t kHalfLine = 0xAB202070;
// The round pictures the portraits are cut to: a node's and the larger one over the tree's own Sim.
constexpr std::uint32_t kNodeShape = 0xAB202006, kHighlightShape = 0xAB202055;
// The portraits' shadows are moved this far, in portrait pixels.
constexpr int kDefaultShadowX = 25, kDefaultShadowY = 5;
// The script's constants are kept within these, so a broken script can't build a huge tree or
// recurse without end.
constexpr int kMaxLevels = 4, kMaxSpacing = 200;
// A broken family ties record can loop (a Sim its own child) or repeat a tie thousands of times.
// Children stop being placed past this many line pieces, far more than a real tree has.
constexpr std::size_t kMaxPieces = 8192;

FamilyTreeDialog::Rect unite(const FamilyTreeDialog::Rect& a, const FamilyTreeDialog::Rect& b) {
    return {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}

bool overlaps(int al, int at, int ar, int ab, int bl, int bt, int br, int bb) {
    return al < br && bl < ar && at < bb && bt < ab;
}

// A picture in grey as the family tree shows it: each shown pixel's red, green and blue become a
// third of their sum.
ts2::tga::Pixels greyed(ts2::tga::Pixels picture) {
    for (std::size_t i = 0; i + 3 < picture.rgba.size(); i += 4) {
        if (picture.rgba[i + 3] != 0) {
            const auto grey = static_cast<std::uint8_t>(static_cast<float>(picture.rgba[i] + picture.rgba[i + 1] + picture.rgba[i + 2]) * 0.33333334f);
            picture.rgba[i] = picture.rgba[i + 1] = picture.rgba[i + 2] = grey;
        }
    }
    return picture;
}

std::uint64_t nowMs() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::array<int, 2> imageSize(ts2::ui::Screen& screen, std::uint32_t image, std::array<int, 2> fallback) {
    const auto picture = screen.data().image(kImages, image);
    return picture && picture->width > 0 ? std::array<int, 2>{static_cast<int>(picture->width), static_cast<int>(picture->height)} : fallback;
}

} // namespace

bool FamilyTreeDialog::open(ts2::ui::Screen& screen, int width, int height, std::int16_t sim, Family family) {
    close(screen);
    if (!family.exists || !family.exists(sim)) {
        return false;
    }
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    family_ = std::move(family);
    const auto lines = screen.childTexts(root_);
    spacing_ = std::clamp(ts2::ui::Screen::constantOf(lines, "kVerticalSpacing", 45), 0, kMaxSpacing);
    ancestors_ = std::clamp(ts2::ui::Screen::constantOf(lines, "kNumLevelsRecurseAncestors", 2), 0, kMaxLevels);
    descendants_ = std::clamp(ts2::ui::Screen::constantOf(lines, "kNumLevelsRecurseDescendants", 2), 0, kMaxLevels);
    marginX_ = std::clamp(ts2::ui::Screen::constantOf(lines, "kXMargin", 5), 0, kMaxSpacing);
    marginY_ = std::clamp(ts2::ui::Screen::constantOf(lines, "kYMargin", 5), 0, kMaxSpacing);
    shadowX_ = ts2::ui::Screen::constantOf(lines, "kShadowXOffset", kDefaultShadowX);
    shadowY_ = ts2::ui::Screen::constantOf(lines, "kShadowYOffset", kDefaultShadowY);
    // The node's size is read from the node script itself.
    if (const int sample = screen.load(kScripts, kNodeScript, 0, 0); sample >= 0) {
        nodeW_ = screen.width(sample);
        nodeH_ = screen.height(sample);
        screen.remove(sample);
    }
    area_ = screen.find(root_, kArea);
    // The bars are always shown, empty while the whole tree fits.
    verticalBar_.attach(screen, screen.find(root_, kVerticalBar), kImages, kVerticalTrack, kVerticalThumb, false);
    horizontalBar_.attach(screen, screen.find(root_, kHorizontalBar), kImages, kHorizontalTrack, kHorizontalThumb, true);
    verticalBar_.setAlwaysShown(true);
    horizontalBar_.setAlwaysShown(true);
    highlight_ = screen.find(root_, kHighlight);
    title_ = screen.find(root_, kTitle);
    titleFormat_ = screen.text(title_);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    modalBefore_ = screen.modal();
    screen.setModal(root_);
    screen.raise(root_);
    sim_ = sim;
    rebuild(screen);
    return true;
}

void FamilyTreeDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    canvas_ = -1;
    records_.clear();
    pieces_.clear();
    buttons_.clear();
    waiting_.clear();
    family_ = {};
}

bool FamilyTreeDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk && screen.parent(window) == root_) {
        close(screen);
        return true;
    }
    // The tree's own Sim stays picked. Any other Sim's tree is shown instead.
    if (const auto button = buttons_.find(window); button != buttons_.end()) {
        if (button->second != sim_) {
            sim_ = button->second;
            rebuild(screen);
        }
    }
    if (highlight_ >= 0 && screen.parent(window) == highlight_) {
        screen.setChecked(window, true);
    }
    return false;
}

bool FamilyTreeDialog::mouse(ts2::ui::Screen& screen, int x, int y, bool down) {
    if (root_ < 0) {
        return false;
    }
    if (down && !mouseDown_) {
        mouseDown_ = true;
        if (verticalBar_.mouseDown(screen, x, y, nowMs()) || horizontalBar_.mouseDown(screen, x, y, nowMs())) {
            scroll(screen);
            return true;
        }
    } else if (!down && mouseDown_) {
        mouseDown_ = false;
        const bool held = verticalBar_.holdsMouse() || horizontalBar_.holdsMouse();
        verticalBar_.mouseUp(screen, x, y);
        horizontalBar_.mouseUp(screen, x, y);
        if (held) {
            return true;
        }
    }
    verticalBar_.mouseMove(screen, x, y);
    horizontalBar_.mouseMove(screen, x, y);
    scroll(screen);
    return verticalBar_.holdsMouse() || horizontalBar_.holdsMouse();
}

// Moves the tree to the bars' places, or keeps it centred along a bar with nothing to scroll.
void FamilyTreeDialog::scroll(ts2::ui::Screen& screen) {
    if (canvas_ < 0) {
        return;
    }
    const int x = canvasDx_ > 0 ? -horizontalBar_.value() : centreX_;
    const int y = canvasDy_ > 0 ? -verticalBar_.value() : centreY_;
    if (x != screen.x(canvas_) || y != screen.y(canvas_)) {
        screen.move(canvas_, x, y);
        placeHighlight(screen);
    }
}

void FamilyTreeDialog::tick(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    const auto ms = nowMs();
    if (verticalBar_.tick(screen, ms) | horizontalBar_.tick(screen, ms)) {
        scroll(screen);
    }
    std::erase_if(waiting_, [&](const std::pair<int, std::int16_t>& w) { return showPicture(screen, w.first, w.second); });
}

FamilyTreeDialog::Record* FamilyTreeDialog::record(std::int16_t sim) {
    if (sim == 0 || !family_.exists(sim)) {
        return nullptr;
    }
    return &records_[sim];
}

std::int16_t FamilyTreeDialog::firstTie(std::int16_t sim, TieType type) const {
    const auto ties = family_.ties(sim, type);
    return ties.empty() ? 0 : ties.front();
}

std::vector<std::int16_t> FamilyTreeDialog::tiesOf(std::int16_t sim, TieType type) const {
    auto ties = family_.ties(sim, type);
    std::erase_if(ties, [&](std::int16_t id) { return id == 0 || !family_.exists(id); });
    return ties;
}

// A Sim's parents: the first father and mother ties, when those neighbors exist.
std::pair<std::int16_t, std::int16_t> FamilyTreeDialog::parents(std::int16_t sim) const {
    auto existing = [&](std::int16_t id) { return id != 0 && family_.exists(id) ? id : std::int16_t{0}; };
    return {existing(firstTie(sim, TieType::Father)), existing(firstTie(sim, TieType::Mother))};
}

// Whether two Sims in the tree are each other's first spouse tie.
bool FamilyTreeDialog::areSpouses(std::int16_t a, std::int16_t b) const {
    return a != 0 && b != 0 && hasRecord(a) && hasRecord(b) && firstTie(a, TieType::Spouse) == b && firstTie(b, TieType::Spouse) == a;
}

// A's children in their saved order: all of them without B, those B shares with mode 0, those B
// doesn't share with mode 1.
std::vector<std::int16_t> FamilyTreeDialog::children(std::int16_t a, std::int16_t b, int mode) const {
    auto kids = tiesOf(a, TieType::Child);
    if (b == 0) {
        return kids;
    }
    auto others = tiesOf(b, TieType::Child);
    std::ranges::sort(others);
    std::erase_if(kids, [&](std::int16_t k) { return std::ranges::binary_search(others, k) != (mode == 0); });
    return kids;
}

FamilyTreeDialog::Rect FamilyTreeDialog::makeNode(std::int16_t sim, int x, int y) {
    Record* r = record(sim);
    if (r == nullptr) {
        return {x, y, x, y};
    }
    r->placed = true;
    r->node = {x, y, x + nodeW_, y + nodeH_};
    r->rect = r->node;
    return r->node;
}

FamilyTreeDialog::Rect FamilyTreeDialog::addPiece(std::uint32_t image, int x, int y, int w, int h) {
    const Rect rect{x, y, x + w, y + h};
    pieces_.push_back({image, rect});
    return rect;
}

// A line down from the upper rect's bottom to the lower one's top, centred on the upper one.
FamilyTreeDialog::Rect FamilyTreeDialog::verticalLine(Rect upper, Rect lower) {
    if (overlaps(upper.left, upper.top, upper.right, upper.bottom, lower.left, lower.top, lower.right, lower.bottom)) {
        return upper;
    }
    if (lower.top < upper.top) {
        std::swap(upper, lower);
    }
    const int x = upper.left + (upper.width() - vertical_[0]) / 2;
    const int h = lower.top - upper.bottom;
    const Rect rect{x, upper.bottom, x + vertical_[0], upper.bottom + h};
    if (h > 0) {
        pieces_.push_back({kVertical, rect});
    }
    return rect;
}

// A line across from the left rect's right edge to the right one's left edge, along the left one's
// top when `up`, else along its bottom.
FamilyTreeDialog::Rect FamilyTreeDialog::horizontalLine(Rect left, Rect right, bool up) {
    if (overlaps(left.left, left.top, left.right, left.bottom, right.left, right.top, right.right, right.bottom)) {
        return left;
    }
    if (right.left < left.left) {
        std::swap(left, right);
    }
    const auto& size = up ? horizontalTop_ : horizontalBottom_;
    const int y = up ? left.top : left.bottom - size[1];
    const int w = right.left - left.right;
    const Rect rect{left.right, y, left.right + w, y + size[1]};
    if (w > 0) {
        pieces_.push_back({up ? kHorizontalTop : kHorizontalBottom, rect});
    }
    return rect;
}

// Joins two Sims' nodes. A parent above a child: down from the parent, across and down to the child,
// leaving and reaching them in their middle when `fullA` or `fullB`, else at a third of the way from
// the side the line goes to. Two Sims in one row: spouses under the row, brothers and sisters
// (`siblings`) over it. Returns the line across.
FamilyTreeDialog::Rect FamilyTreeDialog::connect(std::int16_t a, std::int16_t b, bool siblings, bool fullA, bool fullB) {
    const Record* ra = hasRecord(a) ? &records_.at(a) : nullptr;
    const Record* rb = hasRecord(b) ? &records_.at(b) : nullptr;
    if (ra == nullptr || rb == nullptr || !ra->placed || !rb->placed) {
        return ra != nullptr ? ra->node : Rect{};
    }
    Rect na = ra->node, nb = rb->node;
    if (nb.top < na.top || (nb.top == na.top && nb.left < na.left)) {
        std::swap(na, nb);
        std::swap(fullA, fullB);
    }
    const auto [elbowW, elbowH] = elbow_;
    if (na.top < nb.top) {
        if (na.left == nb.left) {
            return verticalLine(na, nb);
        }
        const bool toRight = na.left < nb.left;
        const int x1 = na.left + (fullA ? na.width() / 2 : toRight ? na.width() * 2 / 3 : na.width() / 3);
        const int x2 = nb.left + (fullB ? nb.width() / 2 : toRight ? nb.width() / 3 : nb.width() * 2 / 3);
        const Rect e1 = addPiece(toRight ? kDownTurnRight : kDownTurnLeft, x1 - elbowW / 2, na.bottom, elbowW, elbowH);
        const Rect e2 = addPiece(toRight ? kFromLeftDown : kFromRightDown, x2 - elbowW / 2, e1.bottom - 2, elbowW, elbowH);
        verticalLine(e2, nb);
        return horizontalLine({e1.left, e1.bottom, e1.right, e1.bottom}, {e2.left, e2.top, e2.right, e2.top}, !toRight);
    }
    const int y = siblings ? na.top - elbowH : na.bottom;
    int x1 = na.left + (na.width() - elbowW) / 2, x2 = nb.left + (nb.width() - elbowW) / 2;
    if (!fullA) {
        x1 = na.left + na.width() * 2 / 3 - elbowW / 2;
    }
    if (!fullB) {
        x2 = nb.left + nb.width() / 3 - elbowW / 2;
    }
    const Rect e1 = addPiece(siblings ? kFromRightDown : kDownTurnRight, x1, y, elbowW, elbowH);
    const Rect e2 = addPiece(siblings ? kFromLeftDown : kDownTurnLeft, x2, y, elbowW, elbowH);
    return horizontalLine(e1, e2, siblings);
}

// Places two Sims side by side from (x, y), each only if not placed yet, and joins them when they
// are spouses. Returns the room they take.
FamilyTreeDialog::Rect FamilyTreeDialog::placeCouple(std::int16_t a, std::int16_t b, int x, int y, bool fullA, bool fullB) {
    Record* ra = record(a);
    Record* rb = record(b);
    if (ra != nullptr) {
        if (!ra->placed) {
            makeNode(a, x, y);
        }
        x = ra->node.right;
    }
    if (rb != nullptr) {
        if (!rb->placed) {
            makeNode(b, x, y);
        }
        x = rb->node.right;
    }
    Rect out{x, y, x, y};
    if (areSpouses(a, b)) {
        out = unite(unite(connect(a, b, false, fullA, fullB), ra->node), rb->node);
        ra->rect = unite(ra->rect, out);
        rb->rect = unite(rb->rect, out);
    } else if (ra != nullptr) {
        out = rb != nullptr ? unite(ra->node, rb->node) : ra->node;
    } else if (rb != nullptr) {
        out = rb->node;
    }
    return out;
}

// Places a Sim at (x, y) with `levels` generations of its parents above it, the first parent's
// side first, the Sim under its parents' middle. Returns the room it all takes.
FamilyTreeDialog::Rect FamilyTreeDialog::placeAncestors(std::int16_t sim, int x, int y, int levels) {
    Rect room{x, y, x, y};
    const auto [p0, p1] = levels > 0 ? parents(sim) : std::pair<std::int16_t, std::int16_t>{};
    if (p0 != 0 || p1 != 0) {
        const int parentY = y - spacing_ - nodeH_;
        if (levels == 1) {
            room = placeCouple(p0, p1, x, parentY, true, true);
        } else {
            int next = x;
            if (p0 != 0) {
                next = placeAncestors(p0, x, parentY, levels - 1).right;
            }
            if (p1 != 0) {
                placeAncestors(p1, next, parentY, levels - 1);
            }
            room = placeCouple(p0, p1, 0, 0, true, true);
        }
    }
    const int nx = p0 != 0 && p1 != 0 ? room.left + (room.width() - nodeW_) / 2 : room.left;
    const Rect node = makeNode(sim, nx, y);
    if (p0 != 0 && p1 != 0 && areSpouses(p0, p1)) {
        verticalLine(room, node);
    } else {
        for (const std::int16_t parent : {p0, p1}) {
            if (parent != 0) {
                connect(parent, sim, false, true, false);
            }
        }
    }
    return unite(room, node);
}

// Places A's children in a row `spacing` under y, from x to the right or the left, each after the
// whole tree of the one before, with `levels` generations of theirs. B and `mode` pick them as
// children() does. Returns the room it all takes.
FamilyTreeDialog::Rect FamilyTreeDialog::placeChildren(std::int16_t a, std::int16_t b, int x, int y, int levels, bool toRight, int mode) {
    Rect room{x, y, x, y};
    if (levels <= 0 || pieces_.size() >= kMaxPieces) {
        return room;
    }
    const int rowY = y + spacing_;
    const auto kids = children(a, b, mode);
    if (kids.empty()) {
        return room;
    }
    room = {x, rowY, x, rowY};
    for (const std::int16_t kid : kids) {
        const int kx = toRight ? room.right : room.left - nodeW_;
        const Rect node = makeNode(kid, kx, rowY);
        room = unite(room, node);
        room = unite(room, placeChildren(kid, 0, kx, node.bottom, levels - 1, toRight, 0));
    }
    const std::int16_t first = kids.front(), last = kids.back();
    const bool hasA = hasRecord(a), hasB = b != 0 && hasRecord(b);
    if (hasA && hasB && mode == 0) {
        // The couple's shared children hang from the line between them.
        const Rect& f = records_.at(first).node;
        verticalLine({f.left, records_.at(a).rect.bottom, f.right, records_.at(a).rect.bottom}, f);
    } else {
        connect(a, first, false, !hasB, true);
    }
    if (first != last) {
        const Rect line = connect(first, last, true, true, true);
        for (const std::int16_t kid : kids) {
            if (kid != first && kid != last) {
                const Rect& n = records_.at(kid).node;
                verticalLine({n.left, line.top, n.right, line.top}, n);
            }
        }
    }
    return room;
}

void FamilyTreeDialog::layout() {
    records_.clear();
    pieces_.clear();
    spouse_.reset();
    siblings_.clear();
    record(sim_);
    if (const std::int16_t spouse = firstTie(sim_, TieType::Spouse); record(spouse) != nullptr) {
        spouse_ = spouse;
    }
    for (const std::int16_t sibling : tiesOf(sim_, TieType::Sibling)) {
        record(sibling);
        siblings_.push_back(sibling);
    }
    placeAncestors(sim_, 0, 0, ancestors_);
    const std::int16_t spouse = spouse_.value_or(0);
    // The spouse's line leaves the Sim a third of the way along when the Sim has children with others.
    const bool otherChildren = spouse != 0 && !children(sim_, spouse, 1).empty();
    const Rect couple = placeCouple(sim_, spouse, 0, 0, !otherChildren, true);
    // Brothers and sisters with both the Sim's parents, or with its one parent or none like it, go
    // to the couple's left, then the half brothers and sisters further left.
    const auto [p0, p1] = parents(sim_);
    std::vector<std::int16_t> full, half;
    for (const std::int16_t s : siblings_) {
        const auto [s0, s1] = parents(s);
        bool isFull = false;
        if (p0 == 0 && p1 == 0) {
            isFull = s0 == 0 && s1 == 0;
        } else {
            isFull = (s0 != 0 || s1 != 0) && ((p0 == s0 && p1 == s1) || (p1 == s0 && p0 == s1)) && (p0 == 0 || p1 == 0 || areSpouses(p0, p1));
        }
        (isFull ? full : half).push_back(s);
    }
    int x = couple.left;
    for (const std::int16_t s : full) {
        x -= nodeW_;
        makeNode(s, x, 0);
    }
    for (const std::int16_t s : half) {
        x -= nodeW_;
        makeNode(s, x, 0);
    }
    if (!full.empty() && full.back() != sim_) {
        const Rect line = connect(sim_, full.back(), true, true, true);
        for (const std::int16_t s : full) {
            if (s != full.back() && s != sim_) {
                const Rect& n = records_.at(s).node;
                verticalLine({n.left, line.top, n.right, line.top}, n);
            }
        }
    }
    for (const std::int16_t s : half) {
        const Rect& n = records_.at(s).node;
        const Rect corner = addPiece(kFromRightDown, n.left + (nodeW_ - elbow_[0]) / 2, n.top - elbow_[1], elbow_[0], elbow_[1]);
        addPiece(kHalfLine, corner.right, corner.top, halfLine_[0], halfLine_[1]);
    }
    // The Sim's children: those it shares with its spouse from under the couple's middle to the
    // right, then its other children to the left.
    const int bottom = records_.at(sim_).node.bottom;
    if (spouse != 0) {
        placeChildren(sim_, spouse, couple.left + (couple.width() - nodeW_) / 2, bottom, descendants_, true, 0);
        placeChildren(sim_, spouse, couple.left + nodeW_ / 2, bottom, descendants_, false, 1);
    } else {
        placeChildren(sim_, 0, couple.left, bottom, descendants_, true, 0);
    }
}

void FamilyTreeDialog::rebuild(ts2::ui::Screen& screen) {
    if (canvas_ >= 0) {
        screen.remove(canvas_);
        canvas_ = -1;
    }
    buttons_.clear();
    waiting_.clear();
    vertical_ = imageSize(screen, kVertical, {6, 6});
    horizontalTop_ = imageSize(screen, kHorizontalTop, {3, 3});
    horizontalBottom_ = imageSize(screen, kHorizontalBottom, {3, 3});
    elbow_ = imageSize(screen, kDownTurnRight, {8, 13});
    halfLine_ = imageSize(screen, kHalfLine, {40, 15});
    layout();
    if (title_ >= 0) {
        std::string title = titleFormat_;
        if (const auto at = title.find("%s"); at != std::string::npos) {
            title.replace(at, 2, family_.name(sim_));
        }
        screen.setText(title_, title);
    }
    // The canvas holds everything with a margin round it, centred in the area.
    Rect all = records_.at(sim_).node;
    for (const auto& [sim, r] : records_) {
        if (r.placed) {
            all = unite(all, r.node);
        }
    }
    for (const auto& piece : pieces_) {
        all = unite(all, piece.rect);
    }
    const int w = all.width() + 2 * marginX_, h = all.height() + 2 * marginY_;
    const int dx = marginX_ - all.left, dy = marginY_ - all.top;
    canvasShiftX_ = dx;
    canvasShiftY_ = dy;
    const int offX = (screen.width(area_) - w) / 2, offY = (screen.height(area_) - h) / 2;
    const ts2::ui::Window canvas{{{"iid", "IGZWinFlatRect"},
                                  {"winflag_visible", "yes"},
                                  {"style", "nofill"},
                                  {"area", std::format("(0,0,{},{})", w, h)}},
                                 {}};
    canvas_ = screen.addWindows({canvas}, offX, offY, area_);
    centreX_ = offX;
    centreY_ = offY;
    // How much larger than its area the tree is each way.
    canvasDx_ = w - screen.width(area_);
    canvasDy_ = h - screen.height(area_);
    horizontalBar_.set(screen, w, screen.width(area_), -offX);
    verticalBar_.set(screen, h, screen.height(area_), -offY);
    // The line pieces are stretched over their windows.
    std::map<std::uint32_t, std::optional<ts2::tga::Pixels>> pictures;
    for (const auto& piece : pieces_) {
        auto& picture = pictures[piece.image];
        if (!picture) {
            picture = screen.data().image(kImages, piece.image);
        }
        const ts2::ui::Window line{{{"iid", "IGZWinBMP"},
                                    {"winflag_visible", "yes"},
                                    {"winflag_ignoremouse", "yes"},
                                    {"area", std::format("(0,0,{},{})", piece.rect.width(), piece.rect.height())}},
                                   {}};
        const int window = screen.addWindows({line}, piece.rect.left + dx, piece.rect.top + dy, canvas_);
        if (window >= 0 && picture) {
            screen.setImage(window, *picture);
        }
    }
    for (const auto& [sim, r] : records_) {
        if (!r.placed) {
            continue;
        }
        const int node = screen.load(kScripts, kNodeScript, r.node.left + dx, r.node.top + dy, canvas_);
        if (node >= 0) {
            fillNode(screen, node, sim, sim == sim_);
            showMore(screen, node, sim);
        }
    }
    if (highlight_ >= 0) {
        fillNode(screen, highlight_, sim_, true);
    }
    scroll(screen);
    placeHighlight(screen);
}

// The tree's own Sim is shown again larger over its node, its button kept down.
void FamilyTreeDialog::placeHighlight(ts2::ui::Screen& screen) {
    if (highlight_ < 0 || canvas_ < 0 || !hasRecord(sim_)) {
        return;
    }
    const Rect& n = records_.at(sim_).node;
    const auto [cx, cy] = screen.position(canvas_);
    const auto [rx, ry] = screen.position(root_);
    const int hx = cx - rx + n.left + canvasShiftX_ + (nodeW_ - screen.width(highlight_)) / 2;
    const int hy = cy - ry + n.top + canvasShiftY_ + (nodeH_ - screen.height(highlight_)) / 2;
    screen.move(highlight_, hx, hy);
    // Scrolled out of the area, it is hidden with its node.
    const int mx = hx + screen.width(highlight_) / 2, my = hy + screen.height(highlight_) / 2;
    const int ax = screen.x(area_), ay = screen.y(area_);
    screen.setVisible(highlight_, mx >= ax && mx < ax + screen.width(area_) && my >= ay && my < ay + screen.height(area_));
}

void FamilyTreeDialog::fillNode(ts2::ui::Screen& screen, int node, std::int16_t sim, bool isRoot) {
    const int button = screen.find(node, kButton);
    const std::string name = family_.name(sim);
    screen.setTip(button, name);
    if (node != highlight_) {
        buttons_[button] = sim;
    }
    screen.setChecked(button, isRoot);
    if (!showPicture(screen, node, sim)) {
        waiting_.emplace_back(node, sim);
    }
}

// Puts the Sim's portrait and its shadow on a node, scaled to the node's round picture and cut to
// it, in grey when the Sim's portrait is shown so. False while the portrait isn't ready.
bool FamilyTreeDialog::showPicture(ts2::ui::Screen& screen, int node, std::int16_t sim) {
    const ts2::tga::Pixels* picture = family_.picture ? family_.picture(sim) : nullptr;
    if (picture == nullptr || picture->width == 0) {
        return picture != nullptr;
    }
    const int background = screen.find(node, kBackground);
    const auto shape = screen.data().image(kImages, node == highlight_ ? kHighlightShape : kNodeShape);
    if (!shape || shape->width == 0 || background < 0) {
        return true;
    }
    const bool grey = family_.grey && family_.grey(sim);
    auto fitted = [&](const ts2::tga::Pixels& p) { return ts2::content::masked(ts2::content::cubicScaled(p, shape->width, shape->height), *shape); };
    screen.setImage(screen.find(node, kThumbnail), fitted(grey ? greyed(*picture) : *picture));
    const int shadow = screen.find(node, kShadow);
    const auto silhouette = ts2::content::portraitSilhouette(*picture);
    screen.setVisible(shadow, silhouette.width > 0);
    if (silhouette.width > 0) {
        screen.setImage(shadow, fitted(ts2::content::placed(silhouette, silhouette.width, silhouette.height, shadowX_, shadowY_)));
    }
    return true;
}

// Shows a node's three dots when one of the Sim's parents, its spouse, a brother or sister or a
// child isn't in the tree, a tie to a neighbor no longer there included.
void FamilyTreeDialog::showMore(ts2::ui::Screen& screen, int node, std::int16_t sim) {
    const int more = screen.find(node, kMore);
    bool missing = false;
    if (family_.hasTies(sim)) {
        auto outside = [&](std::int16_t id) {
            return id != 0 && (!family_.exists(id) || !hasRecord(id) || !records_.at(id).placed);
        };
        for (const TieType type : {TieType::Father, TieType::Mother, TieType::Spouse}) {
            missing = missing || outside(firstTie(sim, type));
        }
        for (const TieType type : {TieType::Sibling, TieType::Child}) {
            for (const std::int16_t id : family_.ties(sim, type)) {
                missing = missing || outside(id);
            }
        }
    }
    screen.setVisible(more, missing);
}

} // namespace app
