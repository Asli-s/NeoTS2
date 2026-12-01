#pragma once

// The heights of pagoda roofs, in grid steps, as the game fills them: rising on a curve set by the
// install's pagoda settings instead of a straight slope. Tables run row by row, nx by ny points,
// both odd as the roof grids are.

#include "content/user_props.hpp"

#include <vector>

namespace ts2::scene::pagoda {

// A hip, rising from all four edges, its corners flared up when `flare`. A straight pagoda (not
// `diagonal`) is lifted so that its middle row stands one step high at the column twice the eave
// setting, a diagonal one by less when it flares.
std::vector<float> hip(int nx, int ny, bool flare, bool diagonal, const content::PagodaTuning& tuning);

// A gable, rising from two edges to the middle: along the rows when `lengthwise`, along the columns
// otherwise.
std::vector<float> gable(int nx, int ny, bool lengthwise, bool diagonal, const content::PagodaTuning& tuning);

// A shed, rising across the whole grid from one edge: along the rows when `lengthwise` (upward when
// `rowsUp`), along the columns otherwise (rightward when `columnsUp`).
std::vector<float> shed(int nx, int ny, bool lengthwise, bool columnsUp, bool rowsUp, bool diagonal,
                        const content::PagodaTuning& tuning);

} // namespace ts2::scene::pagoda
