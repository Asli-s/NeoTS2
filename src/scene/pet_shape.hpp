#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// A made pet's parts (face, body, tail), shaped by its age data's sculpt steps.
namespace ts2::scene::pet {

// One mesh group of a part. Points are matched between meshes by vertex id, and parts meet at
// points that share a seam id (0 for none).
struct Group {
    std::string name;
    std::string material;  // its stock material, for base models and overlays
    std::vector<float> positions;  // three per point
    std::vector<float> normals;    // three per point
    std::vector<std::uint32_t> ids;
    std::vector<std::uint32_t> seams;
    std::vector<float> alpha;  // a mask's weights, from its vertex colours
    std::vector<std::uint16_t> indices;  // three per triangle
};
using Part = std::vector<Group>;

// The rest places a part gives skeleton joints (its model's bone_adjust entries), by joint name.
struct JointPlace {
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{0, 0, 0, 1};  // quaternion x, y, z, w
};
using Joints = std::map<std::string, JointPlace>;

// A catalog record's shape. A null mesh has none for this part.
struct Shape {
    const Part* mesh = nullptr;
    const Joints* joints = nullptr;
};

// One sculpt step of the age data (psd0, psd1...). A base shape step pulls the part toward a base
// shape (face archetype) within the current regions, a regions step names those regions, and a
// modifier step moves a slider. ModifierAway moves the same slider, but where it has two sides it
// pushes away from their shapes.
struct Step {
    enum class Kind { BaseShape = 1, ModifierAway = 2, Regions = 3, Modifier = 4 };
    Kind kind = Kind::Modifier;
    std::string target;
    double amount = 0;
};

// What an age record's properties say about the shape: its steps (each psdN, "family:kind:amount") and
// the coat's own shape (coatshapemod), a modifier family for how the fur stands out. Steps that can't
// be read are skipped. At most 4096 are read, as a broken file could claim any number.
struct Sculpt {
    std::vector<Step> steps;
    std::string coatShape;
    double coatAmount = 0;
};
Sculpt readSculpt(const std::map<std::string, std::string>& ageData);

// One record of a modifier family: the side of the slider it covers (validrange 1 negative, 2
// positive, 3 both) and its shape.
struct ModifierRecord {
    int validRange = 3;
    double positiveScale = 1, negativeScale = 1;
    Shape shape;
};

// What a part's steps may use, from the catalog records made for the part.
struct PartShapes {
    // By family. A family with a null mesh has a record for the part but no mesh, and changes
    // nothing. A family missing here has no record for the part, and pulls it toward its base.
    std::map<std::string, Shape> baseShapes;
    std::map<std::string, std::vector<ModifierRecord>> modifiers;
    // By lower-case region name. A null mask is a region of other parts, which weighs nothing here. An empty
    // mask or a missing name is passed over, except "tail", which is the whole tail.
    std::map<std::string, const Part*> regionMasks;
    bool isTail = false;
};

std::string_view jointRegion(std::string_view joint);

// The base part with every step applied. Each base shape step brings the coat's shape along with it, so
// a pet without one has none. Groups without vertex ids stay as the base has them. `joints` start as the
// base model's and move with the part.
Part replaySteps(const Part& base, const Sculpt& sculpt, const PartShapes& shapes, Joints* joints = nullptr);

// Joins parts where they meet: each point with a seam id moves to the mean of every triangle
// corner, over all parts, with that id.
void glueParts(std::span<Part* const> parts);

// Remakes the normals of glued parts from their triangles. Points of a group with the same vertex id
// share one. Points with a seam id take the mean over the parts, which the game leaves shorter than 1.
void remakeNormals(std::span<Part* const> parts);

// Moves an overlay such as fur cards or a beard with the part it lies on, from the part's base to
// its built shape. Eyes, teeth and the tongue don't move it. A point on the part goes where that
// point went, with its normal when `takesNormals` and the two were within 30 degrees. Any other point
// moves by the mean of the nearest three. With a `mask`, only the points where its alpha is over half
// are tied to the part that way, and the rest move by the mean of their five nearest tied points.
Part followPart(const Part& overlay, const Part& base, const Part& built, const Part& mask = {}, bool takesNormals = true);

// Joins overlays where they meet, such as a poodle's puffs: each point with a seam id takes the mean
// place and normal of the points with that id over all of them.
void joinOverlays(std::span<Part* const> overlays);

} // namespace ts2::scene::pet
