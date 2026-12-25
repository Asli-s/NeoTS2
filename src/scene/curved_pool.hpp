// The rounded corners the curved pool tool makes (content::CurvedPoolCorner): where their quarter
// circle lies, and the shapes of the ground floor and terrain left outside it.
#pragma once

#include "content/lot.hpp"

#include <array>
#include <map>
#include <utility>
#include <vector>

namespace ts2::scene::curvedpool {

using Point = std::array<float, 2>;
using Polygon = std::vector<Point>;

// The radius of the quarter circle, in tiles. The game cuts the ground floor and terrain inside it
// (its poolShapeMask model) and draws its curved wall just inside it (poolShapeWall).
constexpr float kRadius = 2.0f;

// The centre of the corner's quarter circle: the inner corner of its 2 by 2 tiles.
Point centre(const content::CurvedPoolCorner& corner);

// The outer corner of its 2 by 2 tiles, the one farthest from the centre.
Point outerCorner(const content::CurvedPoolCorner& corner);

// The turn of the poolShapeWall and poolShapeMask models, in radians about the vertical axis, as the
// game turns them: an eighth turn for each step of direction + 6. They are placed at (x, y).
float turn(const content::CurvedPoolCorner& corner);

// The four straight pool walls a corner stands in front of, in order along its curve. Each from
// (x0, y0) to (x1, y1) on the pool's storey, with the pool on its right.
std::array<std::array<float, 4>, 4> wallsBehind(const content::CurvedPoolCorner& corner);

// The same walls' faces, as LightMaps::wallRects names them.
std::array<std::array<int, 5>, 4> facesBehind(const content::CurvedPoolCorner& corner);

// The wall whose pattern the curved wall takes, the first of those behind it.
std::array<float, 4> patternWall(const content::CurvedPoolCorner& corner);

// How far along the curved wall a point of the poolShapeWall model is, from 0 where the curve begins,
// beside patternWall, to 1 at its end.
float alongWall(float x, float y);

// Whether the corner's quarter circle reaches into the box from (x0, y0) to (x1, y1).
bool touches(const content::CurvedPoolCorner& corner, float x0, float y0, float x1, float y1);

// The corners by the tiles of their 2 by 2 blocks. A corner's circle reaches no other tile.
using TileCorners = std::map<std::pair<int, int>, std::vector<content::CurvedPoolCorner>>;
TileCorners byTile(const std::vector<content::CurvedPoolCorner>& corners);

// What is left of a convex polygon (counter-clockwise or clockwise) outside the quarter circles of
// the corners, as convex polygons. The circle is taken as a 64-sided polygon through it.
std::vector<Polygon> outside(const Polygon& polygon, const std::vector<content::CurvedPoolCorner>& corners);

} // namespace ts2::scene::curvedpool
