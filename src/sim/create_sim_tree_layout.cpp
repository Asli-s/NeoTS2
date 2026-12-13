#include "sim/create_sim_tree_layout.hpp"

#include <algorithm>
#include <optional>

namespace ts2::sim::castie {

namespace {

constexpr std::uint32_t kParent0 = 0, kParent1 = 1, kSpouse = 2, kSibling = 3, kChild = 4;
constexpr int kElder = 51, kAdult = 50;
// Pixels between rows, which the lines between them cross.
constexpr int kRowGap = 37;
constexpr std::uint32_t kElbowFromTopLeft = 0xCA202010, kVertical = 0xCA202015, kHorizontalUp = 0xCA202020, kElbowFromRightDown = 0xCA202025,
                        kElbowFromTopRight = 0xCA202035, kElbowFromLeftDown = 0xCA202040, kHorizontalDown = 0xCA202050;
constexpr int kElbowWidth = 8, kElbowHeight = 7, kVerticalWidth = 6, kHorizontalHeight = 3;
// A line pushed lower until it clears the ones before it. The game's loop has no end for a bracket
// over a row, so this caps it.
constexpr int kMostPushes = 32;
// Ties can't loop in a family the page makes, but a broken file's could.
constexpr int kMostDepth = 64;

bool overlaps(const Rect& a, const Rect& b) {
    return a.right > b.left && a.left < b.right && a.bottom > b.top && a.top < b.bottom;
}

Rect unite(const Rect& a, const Rect& b) {
    return {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}

Rect shifted(const Rect& r, int dx, int dy) {
    return {r.left + dx, r.top + dy, r.right + dx, r.bottom + dy};
}

// Whether a Sim reached from `id` by child ties is its own descendant. `state` is 1 on the path, 2 done.
bool childLoop(const Household& h, std::int16_t id, std::map<std::int16_t, int>& state) {
    int& s = state[id];
    if (s != 0) {
        return s == 1;
    }
    s = 1;
    for (const auto& t : h.at(id).ties) {
        if (t.type == kChild && h.contains(t.other) && childLoop(h, t.other, state)) {
            return true;
        }
    }
    state[id] = 2;
    return false;
}

class Layout {
public:
    Layout(const Household& h, int w, int nh) : h_(h), w_(w), nh_(nh) {}

    TreeLayout run();

private:
    using Ids = std::vector<std::int16_t>;

    bool has(std::int16_t id) const { return h_.contains(id); }
    std::optional<std::int16_t> firstTie(std::int16_t id, std::uint32_t type) const {
        const auto it = h_.find(id);
        if (it == h_.end()) {
            return std::nullopt;
        }
        for (const auto& t : it->second.ties) {
            if (t.type == type) {
                return t.other;
            }
        }
        return std::nullopt;
    }
    std::optional<std::int16_t> firstRecord(std::int16_t id, std::uint32_t type) const {
        const auto other = firstTie(id, type);
        return other && has(*other) ? other : std::nullopt;
    }
    Ids records(std::int16_t id, std::uint32_t type) const {
        Ids out;
        if (const auto it = h_.find(id); it != h_.end()) {
            for (const auto& t : it->second.ties) {
                if (t.type == type && has(t.other)) {
                    out.push_back(t.other);
                }
            }
        }
        return out;
    }
    bool hasParent(std::int16_t id) const { return firstRecord(id, kParent0) || firstRecord(id, kParent1); }
    int bucket(std::int16_t id) const { return ageGroup(h_.at(id).lifeStage); }
    bool placed(std::int16_t id) const { return nodes_.contains(id); }

    bool attached(std::int16_t id) const;
    std::int16_t pick(const Ids& list, bool parentless) const;
    Rect placeGroup(std::int16_t id, int x, int y);
    Rect placeSpouse(std::int16_t id, int x, int y);
    Rect placeRow(int x, int y, Ids ids);
    bool spouseJoins(std::int16_t id, std::int16_t spouse) const;
    void gather(std::int16_t id, Ids& list, bool withSpouse, int depth) const;
    Rect subtree(std::int16_t id, bool withSpouse) const;
    bool slideLeft(int limit, std::int16_t id, bool recurse, int depth);
    void slideRoot(std::int16_t id);
    Rect bounds() const;

    void add(LinePiece::Kind kind, std::uint32_t image, const Rect& r) { pieces_.push_back({kind, image, r}); }
    void vertical(Rect a, Rect b);
    std::optional<Rect> horizontal(Rect a, Rect b, bool up, bool measure);
    std::optional<Rect> connect(Rect a, Rect b, bool up, bool centreA, bool centreB);
    void siblingLines();
    void spouseLines();
    void parentLines();

    const Household& h_;
    int w_, nh_;
    std::map<std::int16_t, Rect> nodes_, siblingRect_, coupleRect_;
    std::vector<LinePiece> pieces_;
    std::vector<Rect> horizontals_;
};

bool Layout::attached(std::int16_t id) const {
    if (hasParent(id)) {
        return false;
    }
    if (const auto s = firstRecord(id, kSpouse); s && placed(*s)) {
        return true;
    }
    for (const std::uint32_t type : {kSibling, kChild}) {
        for (const std::int16_t other : records(id, type)) {
            if (placed(other)) {
                return true;
            }
        }
    }
    return false;
}

// The Sim to place next: mostly the first in the list, but one tied to Sims already placed, an elder
// with children, and a Sim with children or a spouse come before others of its age.
std::int16_t Layout::pick(const Ids& list, bool parentless) const {
    std::int16_t best = list.front();
    for (std::size_t i = 1; i < list.size(); ++i) {
        const std::int16_t cur = list[i];
        if (cur == best || !has(cur) || !has(best)) {
            continue;
        }
        if (placed(best)) {
            if (!placed(cur)) {
                best = cur;
            }
            continue;
        }
        if (placed(cur)) {
            continue;
        }
        if (parentless) {
            if (hasParent(cur)) {
                continue;
            }
            if (hasParent(best)) {
                best = cur;
                continue;
            }
        }
        const bool a = attached(cur), b = attached(best);
        if (a != b) {
            if (a) {
                best = cur;
            }
            continue;
        }
        const bool curChildren = !records(cur, kChild).empty(), bestChildren = !records(best, kChild).empty();
        if (bucket(cur) == kElder) {
            const bool bestElder = bucket(best) == kElder;
            if (curChildren && (!bestElder || !bestChildren)) {
                best = cur;
            } else if (!records(cur, kSibling).empty() && (!bestElder || records(best, kSibling).empty())) {
                best = cur;
            }
        } else if (bucket(cur) == bucket(best) && !a) {
            if (curChildren && !bestChildren) {
                best = cur;
            } else if (firstRecord(cur, kSpouse) && !firstRecord(best, kSpouse)) {
                best = cur;
            }
        }
    }
    return best;
}

// A spouse stands beside the Sim unless it has a parent of its own, or both have brothers or sisters.
bool Layout::spouseJoins(std::int16_t id, std::int16_t spouse) const {
    return !firstTie(spouse, kParent0) && !(!records(id, kSibling).empty() && !records(spouse, kSibling).empty());
}

Rect Layout::placeGroup(std::int16_t id, int x, int y) {
    Rect r{x, y, x, y};
    if (!placed(id)) {
        nodes_[id] = {x, y, x + w_, y + nh_};
        r = nodes_[id];
    }
    if (firstRecord(id, kSpouse)) {
        r = unite(r, placeSpouse(id, nodes_[id].right, y));
    }
    if (const Ids children = records(id, kChild); !children.empty()) {
        r = unite(r, placeRow(x, y + nh_ + kRowGap, children));
    }
    return r;
}

Rect Layout::placeSpouse(std::int16_t id, int x, int y) {
    const auto spouse = firstRecord(id, kSpouse);
    if (!spouse || placed(*spouse) || !spouseJoins(id, *spouse)) {
        return {x, y, x, y};
    }
    nodes_[*spouse] = {x, y, x + w_, y + nh_};
    return nodes_[*spouse];
}

Rect Layout::placeRow(int x, int y, Ids ids) {
    // A couple's only child stands under the middle of the couple.
    if (ids.size() == 1 && firstRecord(ids[0], kParent0) && firstRecord(ids[0], kParent1)) {
        return placeGroup(ids[0], x + w_ / 2, y);
    }
    Rect r{x, y, x, y};
    while (!ids.empty()) {
        const std::int16_t k = pick(ids, false);
        if (!placed(k)) {
            r = unite(r, placeGroup(k, r.right, y));
        }
        ids.erase(std::find(ids.begin(), ids.end(), k));
    }
    return r;
}

void Layout::gather(std::int16_t id, Ids& list, bool withSpouse, int depth) const {
    if (depth > kMostDepth) {
        return;
    }
    if (withSpouse) {
        if (const auto spouse = firstRecord(id, kSpouse); spouse && spouseJoins(id, *spouse)) {
            list.push_back(*spouse);
        }
    }
    for (const std::int16_t child : records(id, kChild)) {
        list.push_back(child);
        gather(child, list, true, depth + 1);
    }
}

Rect Layout::subtree(std::int16_t id, bool withSpouse) const {
    Rect r = nodes_.at(id);
    Ids list;
    gather(id, list, withSpouse, 0);
    for (const std::int16_t e : list) {
        if (const auto it = nodes_.find(e); it != nodes_.end()) {
            r = unite(r, it->second);
        }
    }
    return r;
}

// Moves a Sim, with its descendants when `recurse`, left in steps of a node to the farthest free
// spot right of `limit`.
bool Layout::slideLeft(int limit, std::int16_t id, bool recurse, int depth) {
    if (!placed(id) || depth > kMostDepth) {
        return false;
    }
    Ids family;
    if (recurse) {
        gather(id, family, false, 0);
        for (std::size_t i = 0; i < family.size(); ++i) {
            const std::int16_t e = family[i];
            if (!placed(e)) {
                continue;
            }
            int parentLeft = nodes_[id].left;
            if (const auto p0 = firstRecord(e, kParent0); p0 && placed(*p0)) {
                parentLeft = nodes_[*p0].left;
            } else if (const auto p1 = firstRecord(e, kParent1); !firstTie(e, kParent0) && p1 && placed(*p1)) {
                parentLeft = nodes_[*p1].left;
            }
            if (nodes_[e].left < parentLeft) {
                return false;
            }
            if (slideLeft(parentLeft, e, true, depth + 1)) {
                i = static_cast<std::size_t>(-1);
            }
        }
        if (const auto spouse = firstRecord(id, kSpouse); spouse && slideLeft(nodes_[id].left, *spouse, false, depth + 1)) {
            return true;
        }
    }
    const Rect r = recurse ? subtree(id, false) : nodes_[id];
    int best = 0;
    for (int shift = w_; r.left - shift > limit; shift += w_) {
        const Rect at = shifted(r, -shift, 0);
        bool free = true;
        for (const auto& [other, rect] : nodes_) {
            if (other != id && std::find(family.begin(), family.end(), other) == family.end() && overlaps(rect, at)) {
                free = false;
                break;
            }
        }
        if (free) {
            best = shift;
        }
    }
    if (best == 0) {
        return false;
    }
    nodes_[id] = shifted(nodes_[id], -best, 0);
    for (const std::int16_t e : family) {
        if (placed(e)) {
            nodes_[e] = shifted(nodes_[e], -best, 0);
        }
    }
    return true;
}

// Moves a whole family left in steps of a node until it would meet another family's box.
void Layout::slideRoot(std::int16_t id) {
    Ids family;
    gather(id, family, true, 0);
    const Ids siblings = records(id, kSibling);
    family.insert(family.end(), siblings.begin(), siblings.end());
    Rect r = subtree(id, true);
    for (const std::int16_t s : siblings) {
        if (placed(s)) {
            r = unite(r, subtree(s, true));
        }
    }
    const auto boxOf = [&](std::int16_t other) {
        Rect box = subtree(other, true);
        for (const std::int16_t s : records(other, kSibling)) {
            if (placed(s)) {
                box = unite(box, subtree(s, true));
            }
        }
        return box;
    };
    int moved = 0;
    for (int shift = w_; r.left - shift >= 0; shift += w_) {
        const Rect at = shifted(r, -shift, 0);
        bool free = true;
        for (const auto& [other, rect] : nodes_) {
            if (other != id && std::find(family.begin(), family.end(), other) == family.end() && overlaps(boxOf(other), at)) {
                free = false;
                break;
            }
        }
        if (!free) {
            break;
        }
        moved = shift;
    }
    if (moved == 0) {
        return;
    }
    nodes_[id] = shifted(nodes_[id], -moved, 0);
    for (const std::int16_t e : family) {
        if (placed(e) && e != id) {
            nodes_[e] = shifted(nodes_[e], -moved, 0);
        }
    }
}

Rect Layout::bounds() const {
    Rect b{};
    bool first = true;
    for (const auto& [id, rect] : nodes_) {
        b = first ? rect : unite(b, rect);
        first = false;
    }
    return b;
}

void Layout::vertical(Rect a, Rect b) {
    if (overlaps(a, b)) {
        return;
    }
    if (a.top > b.top) {
        std::swap(a, b);
    }
    const int x = a.left + (a.width() - kVerticalWidth) / 2;
    if (const int height = b.top - a.bottom; height > 0) {
        add(LinePiece::Kind::Vertical, kVertical, {x, a.bottom, x + kVerticalWidth, b.top});
    }
}

std::optional<Rect> Layout::horizontal(Rect a, Rect b, bool up, bool measure) {
    if (overlaps(a, b)) {
        return std::nullopt;
    }
    if (a.left > b.left) {
        std::swap(a, b);
        measure = false;
    }
    const int y = up ? a.top : a.bottom - kHorizontalHeight;
    const int width = b.left - a.right;
    if (width <= 0) {
        return std::nullopt;
    }
    const Rect r{a.right, y, a.right + width, y + kHorizontalHeight};
    if (!measure) {
        add(LinePiece::Kind::Horizontal, up ? kHorizontalUp : kHorizontalDown, r);
    }
    return r;
}

std::optional<Rect> Layout::connect(Rect a, Rect b, bool up, bool centreA, bool centreB) {
    if (a.top > b.top) {
        return connect(b, a, up, centreB, centreA);
    }
    if (a.top < b.top) {
        // From a row down to a lower one.
        if (a.left == b.left) {
            vertical(a, b);
            return std::nullopt;
        }
        const bool right = b.left > a.left;
        const int x1 = a.left + (centreA ? a.width() / 2 : right ? a.width() * 2 / 3 : a.width() / 3);
        const int x2 = b.left + (centreB ? b.width() / 2 : right ? b.width() / 3 : b.width() * 2 / 3);
        const Rect e2{x2 - 4, b.top - kElbowHeight, x2 - 4 + kElbowWidth, b.top};
        const Rect e1{x1 - 4, b.top - 12, x1 - 4 + kElbowWidth, b.top - 12 + kElbowHeight};
        add(LinePiece::Kind::Elbow, right ? kElbowFromLeftDown : kElbowFromRightDown, e2);
        add(LinePiece::Kind::Elbow, right ? kElbowFromTopRight : kElbowFromTopLeft, e1);
        vertical(a, e1);
        horizontal({e1.left, e1.bottom, e1.right, e1.bottom}, {e2.left, e2.top, e2.right, e2.top}, !right, false);
        return std::nullopt;
    }
    // Two Sims in one row: a bracket over them, or under them.
    if (a.left > b.left) {
        std::swap(a, b);
        std::swap(centreA, centreB);
    }
    const int x1 = centreA ? a.left + (a.width() - kElbowWidth) / 2 : a.left + a.width() * 2 / 3 - 4;
    const int x2 = centreB ? b.left + (b.width() - kElbowWidth) / 2 : b.left + b.width() / 3 - 4;
    const int y = up ? a.top - kElbowHeight : a.bottom;
    Rect e1{x1, y, x1 + kElbowWidth, y + kElbowHeight}, e2{x2, y, x2 + kElbowWidth, y + kElbowHeight};
    int pushes = 0;
    for (auto line = horizontal(e1, e2, up, true); line && pushes < kMostPushes; line = horizontal(e1, e2, up, true)) {
        if (std::none_of(horizontals_.begin(), horizontals_.end(), [&](const Rect& h) { return overlaps(*line, h); })) {
            break;
        }
        e1.bottom += kElbowHeight;
        e2.bottom += kElbowHeight;
        ++pushes;
    }
    const Rect old1{x1, y, x1 + kElbowWidth, y + kElbowHeight}, old2{x2, y, x2 + kElbowWidth, y + kElbowHeight};
    e1 = shifted(old1, 0, pushes * kElbowHeight);
    e2 = shifted(old2, 0, pushes * kElbowHeight);
    add(LinePiece::Kind::Elbow, up ? kElbowFromRightDown : kElbowFromTopRight, e1);
    add(LinePiece::Kind::Elbow, up ? kElbowFromLeftDown : kElbowFromTopLeft, e2);
    if (pushes > 0) {
        vertical(old1, e1);
        vertical(old2, e2);
    }
    const auto line = horizontal(e1, e2, up, false);
    if (line) {
        horizontals_.push_back(*line);
    }
    return line;
}

void Layout::siblingLines() {
    std::vector<std::int16_t> done;
    for (const auto& [id, member] : h_) {
        if (!placed(id) || std::find(done.begin(), done.end(), id) != done.end()) {
            continue;
        }
        Ids set = records(id, kSibling);
        if (set.empty()) {
            continue;
        }
        set.push_back(id);
        std::erase_if(set, [&](std::int16_t s) { return !placed(s); });
        done.insert(done.end(), set.begin(), set.end());
        const auto byLeft = [&](std::int16_t x, std::int16_t y) { return nodes_[x].left < nodes_[y].left; };
        const std::int16_t leftmost = *std::min_element(set.begin(), set.end(), byLeft);
        const std::int16_t rightmost = *std::max_element(set.begin(), set.end(), byLeft);
        if (leftmost == rightmost) {
            continue;
        }
        const auto line = connect(nodes_[leftmost], nodes_[rightmost], true, true, true);
        const Rect around = unite(unite(line.value_or(nodes_[leftmost]), nodes_[leftmost]), nodes_[rightmost]);
        for (const std::int16_t s : set) {
            siblingRect_[s] = around;
            if (s != leftmost && s != rightmost && line) {
                vertical({nodes_[s].left, line->top, nodes_[s].right, line->top + 2}, nodes_[s]);
            }
        }
    }
}

void Layout::spouseLines() {
    std::vector<std::int16_t> done;
    for (const auto& [id, member] : h_) {
        const auto spouse = firstRecord(id, kSpouse);
        if (!spouse || !placed(id) || !placed(*spouse) || std::find(done.begin(), done.end(), id) != done.end()) {
            continue;
        }
        done.push_back(id);
        done.push_back(*spouse);
        const auto line = connect(nodes_[id], nodes_[*spouse], false, true, true);
        const Rect around = unite(unite(line.value_or(nodes_[id]), nodes_[id]), nodes_[*spouse]);
        coupleRect_[id] = coupleRect_[*spouse] = around;
    }
}

void Layout::parentLines() {
    std::vector<std::int16_t> joined;
    for (const auto& [id, member] : h_) {
        if (!placed(id)) {
            continue;
        }
        std::optional<std::int16_t> last;
        Ids kids;
        for (const std::int16_t c : records(id, kChild)) {
            if (placed(c)) {
                kids.push_back(c);
                if (std::find(joined.begin(), joined.end(), c) == joined.end()) {
                    last = c;
                }
            }
        }
        if (!last) {
            continue;
        }
        joined.insert(joined.end(), kids.begin(), kids.end());
        Rect t = siblingRect_[*last], u = coupleRect_[id];
        if (u.width() > t.width()) {
            if (u.left <= t.left && u.right >= t.right) {
                u.left = t.left;
                u.right = t.right;
            }
            if (t.width() == w_ && kids.size() == 1 && !hasParent(kids[0])) {
                u.top = t.top - nh_ - kRowGap;
                u.bottom = t.top - kRowGap;
            }
        } else {
            t.left = u.left;
            t.right = u.right;
            if (u.width() == w_) {
                t.top = u.bottom + kRowGap;
                t.bottom = t.top + nh_;
            }
        }
        connect(u, t, true, true, true);
    }
}

TreeLayout Layout::run() {
    TreeLayout out;
    if (h_.empty()) {
        return out;
    }
    Ids list;
    for (const auto& [id, member] : h_) {
        if (std::find(list.begin(), list.end(), id) != list.end()) {
            continue;
        }
        list.push_back(id);
        if (const auto spouse = firstRecord(id, kSpouse); spouse && std::find(list.begin(), list.end(), *spouse) == list.end()) {
            list.push_back(*spouse);
        }
    }
    Ids roots;
    int x = 0;
    while (!list.empty()) {
        const std::int16_t root = pick(list, true);
        list.erase(std::find(list.begin(), list.end(), root));
        if (placed(root)) {
            continue;
        }
        const int group = bucket(root);
        const int y = group == kElder ? 0 : group == kAdult ? nh_ + kRowGap : 2 * (nh_ + kRowGap);
        placeGroup(root, x, y);
        const Ids siblings = records(root, kSibling);
        placeRow(bounds().right, y, siblings);
        Ids family{root};
        family.insert(family.end(), siblings.begin(), siblings.end());
        for (std::size_t i = 0; i < family.size(); ++i) {
            if (slideLeft(nodes_[root].left, family[i], true, 0)) {
                i = static_cast<std::size_t>(-1);
            }
        }
        roots.push_back(root);
        x = bounds().right;
    }
    for (const std::int16_t root : roots) {
        slideRoot(root);
    }
    for (const auto& [id, rect] : nodes_) {
        siblingRect_[id] = coupleRect_[id] = rect;
    }
    siblingLines();
    spouseLines();
    parentLines();

    Rect all = bounds();
    for (const auto& p : pieces_) {
        all = unite(all, p.rect);
    }
    for (const auto& [id, rect] : nodes_) {
        out.nodes[id] = shifted(rect, -all.left, -all.top);
    }
    for (const auto kind : {LinePiece::Kind::Elbow, LinePiece::Kind::Vertical, LinePiece::Kind::Horizontal}) {
        for (const auto& p : pieces_) {
            if (p.kind == kind) {
                out.lines.push_back({p.kind, p.image, shifted(p.rect, -all.left, -all.top)});
            }
        }
    }
    out.width = all.width();
    out.height = all.height();
    return out;
}

} // namespace

// The slides step a node's width, so a node of no width would never end them. Child ties that loop,
// which only a broken file has, would never end either, so they are left out.
TreeLayout layoutTree(const Household& household, int nodeWidth, int nodeHeight) {
    nodeWidth = std::max(1, nodeWidth);
    nodeHeight = std::max(1, nodeHeight);
    std::map<std::int16_t, int> state;
    for (const auto& [id, member] : household) {
        if (childLoop(household, id, state)) {
            Household cut = household;
            for (auto& [cutId, cutMember] : cut) {
                std::erase_if(cutMember.ties, [](const famt::Tie& t) { return t.type == kChild; });
            }
            return Layout(cut, nodeWidth, nodeHeight).run();
        }
    }
    return Layout(household, nodeWidth, nodeHeight).run();
}

} // namespace ts2::sim::castie
