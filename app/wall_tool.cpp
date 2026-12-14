#include "wall_tool.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <numbers>

namespace app {

namespace {

// Rounds a half to the even neighbour, as the game does.
int roundEven(float v) {
    return static_cast<int>(std::nearbyint(v));
}

// By direction: 0 is -x, 2 is -y, 4 is +x, 6 is +y, and the odd ones lie between.
constexpr std::array<std::array<int, 2>, 8> kSteps{{{-1, 0}, {-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}}};

int sign(int v) {
    return (v > 0) - (v < 0);
}

// With `back` each section points from its far corner to its near one.
void addRun(WallTool::Plan& plan, const WallTool::Corner& a, const WallTool::Corner& b, bool back = false) {
    const int dx = b.x - a.x, dy = b.y - a.y;
    const int count = std::max(std::abs(dx), std::abs(dy));
    if (count == 0) {
        return;
    }
    WallTool::Run run{a, b, {}};
    WallTool::Corner at = a;
    for (int i = 0; i < count; ++i) {
        const WallTool::Corner next{at.x + sign(dx), at.y + sign(dy), a.storey};
        run.sections.push_back(plan.sections.size());
        plan.sections.push_back(back ? WallTool::Section{next, at} : WallTool::Section{at, next});
        at = next;
    }
    plan.runs.push_back(std::move(run));
}

// Rooms are laid out in the wall graph's x and y, the tool's swapped. The new room's side depends on it.
WallTool::Corner flip(const WallTool::Corner& c) {
    return {c.y, c.x, c.storey};
}

WallTool::Plan flipped(WallTool::Plan plan) {
    plan.end = flip(plan.end);
    for (auto& s : plan.sections) {
        s = {flip(s[0]), flip(s[1])};
    }
    for (auto& r : plan.runs) {
        r.from = flip(r.from);
        r.to = flip(r.to);
    }
    return plan;
}

bool onRun(const WallTool::Run& run, const WallTool::Corner& c) {
    const int dx = run.to.x - run.from.x, dy = run.to.y - run.from.y;
    const int count = std::max(std::abs(dx), std::abs(dy));
    const int k = std::max(std::abs(c.x - run.from.x), std::abs(c.y - run.from.y));
    return k <= count && c.x == run.from.x + sign(dx) * k && c.y == run.from.y + sign(dy) * k;
}

} // namespace

WallTool::Mode WallTool::modeFor(bool ctrl, bool shift, bool alt, Mode base) {
    if (ctrl && !alt) {
        return Mode::Demolish;
    }
    if (ctrl && alt) {
        return shift ? Mode::OctagonRoom : Mode::DiagonalRoom;
    }
    return shift && !alt ? Mode::Room : base;
}

WallTool::Mode WallTool::baseMode(int clone) {
    switch (clone) {
    case 1: return Mode::Room;
    case 2: return Mode::DiagonalRoom;
    case 3: return Mode::OctagonRoom;
    default: return Mode::Wall;
    }
}

WallTool::Corner WallTool::snap(float x, float y, int storey) {
    return {static_cast<int>(std::floor(x + 0.5f)), static_cast<int>(std::floor(y + 0.5f)), storey};
}

WallTool::Plan WallTool::line(const Corner& start, float x, float y) {
    const float dx = x - static_cast<float>(start.x), dy = y - static_cast<float>(start.y);
    // In eighths of a turn from -x.
    const float eighths = (std::atan2(dy, dx) + std::numbers::pi_v<float>) * 4.0f / std::numbers::pi_v<float>;
    const int direction = ((roundEven(eighths) % 8) + 8) % 8;
    const int count = std::max(std::abs(roundEven(dx)), std::abs(roundEven(dy)));
    const auto& step = kSteps[static_cast<std::size_t>(direction)];
    Plan plan;
    plan.end = {start.x + step[0] * count, start.y + step[1] * count, start.storey};
    plan.diagonal = direction % 2 == 1 && count > 0;
    addRun(plan, start, plan.end);
    return plan;
}

WallTool::Plan WallTool::room(const Corner& start, float x, float y) {
    const float dx = x - static_cast<float>(start.x), dy = y - static_cast<float>(start.y);
    const int width = std::abs(roundEven(dx)), depth = std::abs(roundEven(dy));
    const Corner end{start.x + (dx > 0 ? width : -width), start.y + (dy > 0 ? depth : -depth), start.storey};
    if (width == 0 || depth == 0) {
        Plan plan;
        plan.end = end;
        addRun(plan, start, end);
        return plan;
    }
    // The first two runs point back when the far corner lies the same way along both axes, the other
    // two when not. The room inside is then on the sections' left and takes the new number.
    const Corner s = flip(start), e = flip(end);
    const bool back = sign(e.x - s.x) == sign(e.y - s.y);
    Plan plan;
    plan.end = e;
    addRun(plan, s, {e.x, s.y, s.storey}, back);
    addRun(plan, {e.x, s.y, s.storey}, e, back);
    addRun(plan, s, {s.x, e.y, s.storey}, !back);
    addRun(plan, {s.x, e.y, s.storey}, e, !back);
    plan.shape = Plan::Shape::Rectangle;
    return flipped(std::move(plan));
}

WallTool::Corner WallTool::diagonalEnd(const Corner& start, float x, float y) {
    // The quarter of its tile the mouse is in names the edge.
    const int tileX = static_cast<int>(std::floor(x)), tileY = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(tileX), fy = y - static_cast<float>(tileY);
    std::array<std::array<int, 2>, 2> edge{};
    if (fx <= fy) {
        edge = fx + fy < 1.0f ? std::array<std::array<int, 2>, 2>{{{tileX, tileY}, {tileX, tileY + 1}}}
                              : std::array<std::array<int, 2>, 2>{{{tileX, tileY + 1}, {tileX + 1, tileY + 1}}};
    } else {
        edge = fx + fy >= 1.0f ? std::array<std::array<int, 2>, 2>{{{tileX + 1, tileY}, {tileX + 1, tileY + 1}}}
                               : std::array<std::array<int, 2>, 2>{{{tileX, tileY}, {tileX + 1, tileY}}};
    }
    // Diagonals keep x + y even or odd, so the end is the edge's corner that matches the start.
    const auto odd = [](int a, int b) { return ((a + b) % 2 + 2) % 2; };
    const auto& end = odd(edge[0][0], edge[0][1]) == odd(start.x, start.y) ? edge[0] : edge[1];
    return {end[0], end[1], start.storey};
}

WallTool::Plan WallTool::diagonalRoom(const Corner& start, float x, float y) {
    const Corner far = diagonalEnd(start, x, y);
    const int dx = far.x - start.x, dy = far.y - start.y;
    if (std::abs(dx) == std::abs(dy)) {
        return line(start, x, y);
    }
    // The other two corners are where diagonals from the start and the end meet.
    const Corner p{(start.x - start.y + far.x + far.y) / 2, (start.y - start.x + far.x + far.y) / 2, start.storey};
    const Corner q{(start.x + far.x + start.y - far.y) / 2, (start.y + far.y + start.x - far.x) / 2, start.storey};
    // Two chains of sections step one column along the graph's x from the leftmost corner, the lower
    // one first, until they meet. Every section points along x.
    const Corner s = flip(start), e = flip(far);
    const bool swapEnds = std::abs(e.x - s.x) > std::abs(e.y - s.y) ? e.x < s.x : e.y < s.y;
    const Corner& a = swapEnds ? e : s;
    const Corner& b = swapEnds ? s : e;
    const Corner u{(a.x + a.y + b.x - b.y) / 2, (a.x + a.y - b.x + b.y) / 2, s.storey};
    const Corner v{(a.x - a.y + b.x + b.y) / 2, (a.y - a.x + b.x + b.y) / 2, s.storey};
    const bool fromU = b.x - a.x < b.y - a.y;
    const Corner left = fromU ? u : a;
    const int lowerTurn = fromU ? a.x : u.x, upperTurn = fromU ? b.x : v.x;
    Plan plan;
    plan.end = far;
    plan.diagonal = true;
    plan.shape = Plan::Shape::Diamond;
    int column = left.x, lower = left.y, upper = left.y;
    do {
        const int nextLower = column < lowerTurn ? lower - 1 : lower + 1;
        const int nextUpper = column < upperTurn ? upper + 1 : upper - 1;
        plan.sections.push_back(Section{flip({column, lower, s.storey}), flip({column + 1, nextLower, s.storey})});
        plan.sections.push_back(Section{flip({column, upper, s.storey}), flip({column + 1, nextUpper, s.storey})});
        ++column;
        lower = nextLower;
        upper = nextUpper;
    } while (lower < upper);
    // Where the game puts a diamond's posts is not known yet. They go along the four sides.
    const std::array<Corner, 4> corners{start, p, far, q};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        Run run{corners[i], corners[(i + 1) % corners.size()], {}};
        for (std::size_t k = 0; k < plan.sections.size(); ++k) {
            if (onRun(run, plan.sections[k][0]) && onRun(run, plan.sections[k][1])) {
                run.sections.push_back(k);
            }
        }
        plan.runs.push_back(std::move(run));
    }
    return plan;
}

WallTool::Plan WallTool::octagonRoom(const Corner& centre, int size, int turn) {
    // An odd size can't be centred, and the turn picks the side of its extra tile in the graph's x and
    // y. Doubled coordinates keep the halves whole.
    const Corner c = flip(centre);
    const int half = size / 2, rest = size - half;
    std::array<int, 2> near{1, -1}, far{-1, 1};
    switch (turn) {
    case 2: near = {1, 1}, far = {-1, -1}; break;
    case 4: near = {-1, 1}, far = {1, -1}; break;
    case 6: near = {-1, -1}, far = {1, 1}; break;
    default: break;
    }
    const int middleX = 2 * c.x + near[0] * half + far[0] * rest, middleY = 2 * c.y + near[1] * half + far[1] * rest;
    const int diagonal = size / 3;
    const int a = size - 2 * diagonal, b = size;
    const auto at = [&](int x, int y) { return Corner{(middleX + x) / 2, (middleY + y) / 2, c.storey}; };
    const std::array<Corner, 8> corners{at(a, -b), at(b, -a), at(b, a), at(a, b), at(-a, b), at(-b, a), at(-b, -a), at(-a, -b)};
    // The room inside is on the sides' right, so an octagon drawn inside a room keeps its number.
    Plan plan;
    plan.end = {c.x + far[0] * rest, c.y + far[1] * rest, c.storey};
    plan.shape = Plan::Shape::Octagon;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        addRun(plan, corners[i], corners[(i + 1) % corners.size()]);
    }
    return flipped(std::move(plan));
}

std::string WallTool::sizeText(const Corner& start, const Plan& plan) {
    const int alongX = start.x - plan.end.x;
    if (!plan.diagonal) {
        return std::format("{} x {}", std::abs(alongX), std::abs(start.y - plan.end.y));
    }
    // One side counts the diagonal steps, the other what is left of the x run.
    const int half = (alongX - plan.end.y + start.y) / 2;
    return std::format("{} x {} (diagonal)", std::abs(half), std::abs(half - alongX));
}

} // namespace app
