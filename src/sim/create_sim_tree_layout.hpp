// Where Create a Sim's Family Tree page puts each Sim and each line, as the game lays it out.
#pragma once

#include "sim/create_sim_ties.hpp"

#include <cstdint>
#include <map>
#include <vector>

namespace ts2::sim::castie {

struct Rect {
    int left = 0, top = 0, right = 0, bottom = 0;
    int width() const { return right - left; }
    int height() const { return bottom - top; }
};

// A line piece: a picture of group 0x499DB772. Elbows keep their size, a vertical stretches its height
// and a horizontal its width.
struct LinePiece {
    enum class Kind { Elbow, Vertical, Horizontal };
    Kind kind = Kind::Elbow;
    std::uint32_t image = 0;
    Rect rect;
};

struct TreeLayout {
    std::map<std::int16_t, Rect> nodes;  // by neighbor id
    std::vector<LinePiece> lines;        // elbows first, then verticals, then horizontals, as drawn
    int width = 0, height = 0;           // the whole tree, which starts at (0, 0)
};

// Lays out the household's Sims as nodes of `nodeWidth` x `nodeHeight` in rows by age, elders on top,
// each family as a tree: a couple side by side, their children a row lower, joined by lines. The
// household is taken in neighbor id order.
TreeLayout layoutTree(const Household& household, int nodeWidth, int nodeHeight);

} // namespace ts2::sim::castie
