#pragma once

#include "formats/anim.hpp"
#include "formats/scenegraph.hpp"
#include "scene/limb_ik.hpp"
#include "scene/scene.hpp"

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <span>
#include <vector>

namespace ts2::scene {

class Assets;

struct HairJoint {
    // Boom and constraint joints turn, and a constraint joint is kept out of the head. A bounce joint
    // moves without turning.
    enum class Kind { Boom = 0, Bounce = 1, Constraint = 2 };
    std::string name;
    Kind kind = Kind::Constraint;
    std::array<float, 3> restPlace{};  // relative to the head
    std::array<float, 4> restTurn{0, 0, 0, 1};
    std::array<float, 3> low{}, high{};  // radians, or tiles for a bounce joint
    int node = -1;
    float arm = 0;  // how far along the joint the hair's weight sits, in tiles
};

struct TargetMorphs {
    std::string joint;  // lowercase
    int skinType = 0;   // 3 a body, 7 a top, 8 a bottom
    std::array<float, 3> place{};
    std::optional<std::array<float, 4>> turn;  // x, y, z, w
    struct Delta {
        std::string morph;  // "_fat" or "_pregnant"
        std::array<float, 3> move{};
    };
    std::vector<Delta> deltas;
};

// A skeleton ready to be posed: its nodes parents first, each with its rest place relative to its
// parent. Joints are the named transform and shape nodes (lowercase names).
struct Rig {
    struct Node {
        std::string name;  // empty for nodes that aren't joints
        int parent = -1;
        std::array<float, 3> translation{};
        std::array<float, 4> rotation{0, 0, 0, 1};
        // The skeleton's extra rotation for the joint (its bone data), put before what an animation
        // gives the joint. Identity for most joints.
        std::array<float, 4> animationTurn{0, 0, 0, 1};
        // The axis (0 x, 1 y, 2 z) a mirrored clip reflects the joint across, from its bone data. X
        // without bone data, -1 when the file's axis is out of range.
        int mirrorAxis = 0;
        // The axis (0 x, 1 y, 2 z) a clip's own heading turns the joint about (see turnedPlace), -1 for
        // none, as for joints without bone data. Only the root and the limb controls have one.
        int turnAxis = -1;
        // How the body stretch sizes the joint's rest translation, from its bone data: one axis
        // (0 x, 1 y, 2 z), kStretchAll or kStretchNone. Y without bone data.
        int stretchAxis = 1;
        // How much of the stretch the joint takes (1 all of it). The neck and head take a quarter.
        float stretchWeight = 1;
        int joint = -1;  // its joint number, -1 for none
    };
    static constexpr int kStretchNone = 3, kStretchAll = 4;
    std::vector<Node> nodes;
    float stretch = 1;  // how much longer its bones are than the skeleton's own (see stretched)
    std::vector<HairJoint> hair;
    int hairHead = -1;
    std::vector<TargetMorphs> targetMorphs;

    // The first node with this (lowercase) name, -1 when there is none.
    int find(const std::string& name) const;
    // The node with this joint number, or else the root joint, number 0. -1 without either.
    int findJoint(int number) const;
};

// A skeleton's rig, from its model (e.g. "auskel"). Empty when the model is missing or unreadable.
// `nameLights` names its light nodes too, for clips that move lights.
Rig loadRig(Assets& assets, const std::string& skeleton, bool nameLights = false);

// The rig sized to a body stretch of `stretch`, rotations kept: how the game sizes a Sim's skeleton
// by its age data's stretch (teens are the adult skeleton at 0.94). Each joint's rest translation is
// scaled on its stretch axis by its weighted share of the change from the rig's present stretch:
// ((stretch - 1) x weight + 1) / ((present - 1) x weight + 1).
Rig stretched(Rig rig, float stretch);

// One entry of a model's "bone_adjust" lists: the rest place a worn part gives a skeleton joint
// (its surface targets, grips or hair joints), each value only when the entry has it.
struct JointAdjust {
    std::string joint;  // the joint's name, matched exactly
    std::optional<std::array<float, 3>> translation;
    std::optional<std::array<float, 4>> rotation;  // quaternion x, y, z, w
};

// The model's bone_adjust entries, in file order. Entries without a joint name or with values that
// aren't finite numbers are left out.
std::vector<JointAdjust> jointAdjusts(const std::vector<scenegraph::DataValue>& dataLists);

// The turns a delta can give aren't read, as the shipped bodies' are all none.
std::vector<TargetMorphs> targetMorphs(const scenegraph::ResourceNode& model);

void wearTargetMorphs(Rig& rig, std::uint32_t part, std::span<const TargetMorphs> morphs);

void moveTargets(Rig& rig, std::span<const cobject::SavedBlend> shapes);

// Sets each entry's values on the first joint of `rig` with its name. Entries naming no joint of
// the rig change nothing. Later entries win, so parts are applied in the order the game attaches
// them.
void adjustJoints(Rig& rig, std::span<const JointAdjust> adjusts);

// Gives the upper arms ("l_upperarm", "r_upperarm") the y stretch axis. The game does this for teen
// humans before stretching, so their arms shorten with the body although the skeleton's bone data
// leaves them unstretched.
void stretchTeenArms(Rig& rig);

// A joint's rest translation when its rig, now at `rig.stretch`, is sized to `stretch` instead.
std::array<float, 3> stretchedPlace(const Rig& rig, const Rig::Node& node, float stretch);

// The same for any place `at` of the joint, from a body stretch of `from` to `to`.
std::array<float, 3> stretchedPlace(const Rig::Node& node, std::array<float, 3> at, float from, float to);

// How a clip made for one body size moves a joint of another skeleton: the game fits each sampled
// translation on the joint's stretch axis by factor = skeleton stretch / ((clip stretch - 1) x weight + 1).
// A value of `height`'s sign moves by (factor - 1) x height, any other is scaled. Only root_trans has a
// height (its clip's root height), so a teen's root stands equally lower all through a climb. Joints
// marked unstretched, or stretched on all three axes, are left as the clip has them.
struct PlaceFit {
    int axis = -1;  // -1: the joint's places are kept
    float factor = 1;
    float height = -1;
    // root_trans only: the clip's weight channel for it (0-1), which takes the fit back as it rises.
    // At 1 the root keeps the clip's place: a seated teen sits as high as the clip has it.
    const anim::Curve* weight = nullptr;
};
std::array<float, 3> fittedPlace(const PlaceFit& fit, std::array<float, 3> t, float ms);

// An animation bound to a rig: per node, the channel that rotates it and the one that moves it
// (-1 for none), and the limbs and head it turns with IK.
// A mirrored animation plays on the other side of the body: each channel of a joint named "l_..."
// moves the "r_..." joint and the other way round, and every value is reflected across the axis of
// the joint it moves (see mirroredTurn). Turns one way are the clips of the other way, mirrored.
struct RigAnimation {
    std::shared_ptr<const anim::Animation> animation;
    std::vector<int> rotation, translation;
    std::vector<PlaceFit> placeFits;  // per node, for its translation channel (see PlaceFit)
    std::vector<LimbChain> limbs;
    std::vector<LimbChain> heads;  // where it aims the head, none or one
    // Per IK chain of the animation (anim::Animation::chains), the scalar channel giving its limb
    // weight (IkChain::extra), -1 for none.
    std::vector<int> chainWeights;
    // How a pet's head keeps its direction while the body turns under it.
    struct Oriented {
        int joint = -1;
        int weight = -1;
        int node = -1;
    };
    std::vector<Oriented> oriented;
    // A few clips turn a joint by more than one channel. Each counts the same.
    struct MoreTurn {
        int joint = -1;
        int channel = -1;
    };
    std::vector<MoreTurn> moreTurns;
    bool mirrored = false;
};
// A rotation channel "X_fk" turns joint X (a pet's "head_fk" its head), and scalar channel and node
// "X_orient" direct it. A constant channel "X" is left out where the skeleton has a node "X_fk".
RigAnimation bindAnimation(const Rig& rig, std::shared_ptr<const anim::Animation> animation, bool mirrored = false);
// The fit of node `node`'s translation channel in `animation`, none when it has no fit for it.
PlaceFit placeFitAt(const RigAnimation& animation, std::size_t node);

// The factor on a clip's weight for one of its joint channels at `ms`. A channel tagged with an IK
// chain (anim::Channel::chain) gives way to the chain's solve: 1 minus the chain's limb weight, or
// negative (the channel isn't used at all) when the chain has no limb weight channel. 1 otherwise.
float channelShare(const RigAnimation& animation, int channel, float ms);

// The joint a channel moves when its clip is played mirrored: "l_" and "r_" at the start of the
// name swapped (case matters), any other name unchanged.
std::string mirroredJointName(const std::string& name);
// A joint's turn as a mirrored clip gives it: the part about the joint's mirror axis kept, the
// other two negated. No axis (-1): unchanged.
std::array<float, 4> mirroredTurn(std::array<float, 4> q, int axis);
// A joint's place as a mirrored clip gives it: negated along the joint's mirror axis.
std::array<float, 3> mirroredPlace(std::array<float, 3> t, int axis);
// A joint's turn and place turned `angle` radians about its turn axis (-1: unchanged): how the game
// sets a locomotion clip's root and limb controls on the heading the clip plays from.
std::array<float, 4> turnedTurn(const std::array<float, 4>& q, int axis, float angle);
std::array<float, 3> turnedPlace(const std::array<float, 3>& t, int axis, float angle);

// The rotation `b` then `a` (the quaternion product a * b, as x, y, z, w).
std::array<float, 4> turnProduct(const std::array<float, 4>& a, const std::array<float, 4>& b);
// The rotation `q` turned only `share` of its angle (the game's weighting of additive turns).
std::array<float, 4> partialTurn(const std::array<float, 4>& q, float share);
// The rotation of Euler angles in degrees, applied x first, then y, then z (q = qz * qy * qx).
std::array<float, 4> eulerRotation(float x, float y, float z);
// The rotation an animation gives a joint from its Euler angles: the joint's animation turn, then
// the angles' rotation (the game multiplies the turn in front).
std::array<float, 4> animatedRotation(const Rig::Node& node, float x, float y, float z);
// A rotation channel's turn at `ms`, as the game samples it: the Euler angles at the 30-a-second frames
// either side, each made a rotation, and the turn slerped between them the short way (the angles
// themselves are never wrapped, so keys crossing 180 degrees don't spin).
std::array<float, 4> channelTurn(const anim::Channel& channel, float ms);
// animatedRotation of a rotation channel at `ms`.
std::array<float, 4> animatedRotation(const Rig::Node& node, const anim::Channel& channel, float ms);

// `local` must have the nodes before it posed already.
std::array<float, 4> channelTurnOf(const Rig& rig, const RigAnimation& animation, std::size_t node, int channel, float ms,
                                   const std::vector<Transform>& local, bool added);

// The places of all of the rig's nodes from their places relative to their parents.
void placeRig(const Rig& rig, const std::vector<Transform>& local, std::vector<Transform>& world);

struct HeldJoint;
// Where each of the rig's nodes is at `ms` into the animation, in the model's space. At rest
// without one. With `held` (one per node), the nodes the animation doesn't move keep those instead.
void poseRig(const Rig& rig, const RigAnimation* animation, float ms, std::vector<Transform>& world,
             const std::vector<HeldJoint>* held = nullptr);

// The joint matrices a skinned mesh is drawn with (see Mesh::skin), for a rig posed by `animation`
// (null: at rest). `nodes` maps each of the mesh's skin entries to a rig node (-1: the entry's joint
// isn't in the rig and stays at rest). A joint the animation doesn't move keeps the mesh's own rest
// place under its posed parent, except the joints of Rig::hair, which are always placed as posed.
void skinMatrices(const Mesh& mesh, const std::vector<int>& nodes, const Rig& rig, const RigAnimation* animation,
                  const std::vector<Transform>& world, std::vector<Transform>& out);
// The same for a rig posed by several animations at once. With `ownRig` (a lot object's rig, made
// from the mesh's own model), every joint is placed as the rig is posed.
void skinMatrices(const Mesh& mesh, const std::vector<int>& nodes, const Rig& rig, std::span<const RigAnimation* const> animations,
                  const std::vector<Transform>& world, std::vector<Transform>& out, bool ownRig = false);
// The joint matrices of a mesh that follows its holder (see SkinJoint::holderJoint), in the holder's space.
// `joints` comes with the mesh's own joints as posed, or empty for the bind pose, and those move with `slot`.
void followHolder(const Mesh& mesh, const std::vector<int>& nodes, const std::vector<Transform>& world, const Transform& slot,
                  std::vector<Transform>& joints);

// False when the mesh's skin is full.
bool addStillPrimitives(Mesh& mesh, const std::vector<Primitive>& primitives);

// Each skin entry of a mesh as a node of the rig (see skinMatrices).
std::vector<int> skinNodes(const Mesh& mesh, const Rig& rig);

// Whether a primitive has four joints and four weights per vertex.
bool isSkinned(const Primitive& p);
// A skinned primitive's positions as `joints` pose them, as the skinned vertex shader does, into
// `out` (all 0 for a primitive that isn't skinned).
void posedPositions(const Primitive& p, const std::vector<Transform>& joints, std::vector<float>& out);

// A joint's local place and turn as last posed.
struct HeldJoint {
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{0, 0, 0, 1};
};

struct HairMotion {
    struct Joint {
        std::array<float, 3> swing{}, speed{};
        std::array<float, 3> shown{};
    };
    bool started = false;
    std::uint32_t start = 0;
    double ms = 0;
    double movedMs = 0;
    Transform head;
    std::array<float, 3> headSpeed{}, headSpin{};
    std::vector<Joint> joints;
};

// Which morph of a mesh each morph channel of a clip weighs (see mixMorphWeights), found once per
// mesh (by its index in the scene) and clip. Each entry holds its clip, so its key stays its own,
// and the mesh's morphs it was found for, so it is found again for another mesh at that index.
struct MorphBindings {
    struct Binding {
        std::uint16_t target = 0, channel = 0;
        std::uint8_t morph = 0;  // an index into Mesh::morphs
    };
    struct Entry {
        std::shared_ptr<const anim::Animation> animation;
        std::vector<MorphName> morphs;
        std::vector<Binding> bound;
    };
    std::map<std::tuple<int, const anim::Animation*, bool>, Entry> entries;
};

// Poses every actor of a scene at `seconds`, each animation looping from its start: the joint
// matrices of each skinned instance and the place of each skinned and held instance, by instance,
// and each Sim actor's rig nodes in its model's space, by actor.

struct ScenePose {
    std::vector<std::pair<std::size_t, std::vector<Transform>>> joints;
    std::vector<std::pair<std::size_t, Transform>> places;
    std::vector<std::pair<std::size_t, std::vector<Transform>>> nodes;
    // Each lot object's actor's joints as last posed, which joints no clip moves keep (see
    // poseRigLayered). Kept between calls.
    std::unordered_map<std::uint32_t, std::vector<HeldJoint>> held;
    // Each lot object's actor's frozen clip (see Actor::Clip::frozen): its start (seconds) and the
    // pose it holds. Kept between calls.
    std::unordered_map<std::uint32_t, std::pair<double, std::vector<HeldJoint>>> frozen;
    // Where the slot's bone each carried Sim hangs at was last posed (see Actor::carrier), by the Sim's object.
    std::unordered_map<std::uint32_t, Transform> carried;
    // Where each Sim was placed and each held object hung as last posed, by object.
    std::unordered_map<std::uint32_t, Transform> drawnAt;
    // Each lot object's actor's rig nodes in its model's space as last posed, by object. Effects
    // on its bones follow them: a plumbob's glow rises with it.
    std::unordered_map<std::uint32_t, std::vector<Transform>> objectNodes;
    // The rig each actor was last posed with and its skeleton's shape, by object. A pose kept from
    // another skeleton is dropped, but a copy of the same skeleton (a Sim dressed again) keeps it.
    std::unordered_map<std::uint32_t, std::pair<std::shared_ptr<const Rig>, std::size_t>> heldRig;
    std::unordered_map<std::uint32_t, HairMotion> hair;
    // Each skinned instance's morph weights (by Mesh::morphs), by instance. Kept between calls, as a
    // morph no clip weighs keeps its weight.
    std::unordered_map<std::size_t, std::vector<float>> morphs;
    // The mesh each instance's morph weights belong to. An instance drawn with another model (food
    // put in the pan) keeps only the weights of morphs the two share by name.
    std::unordered_map<std::size_t, int> morphMeshes;
    // Each instance with eyes' eye values (see mixEyes), by instance, kept the same way.
    std::unordered_map<std::size_t, std::array<float, 4>> eyes;
    MorphBindings morphBindings;  // kept between calls
};
void poseActors(const Scene& scene, double seconds, ScenePose& out);

} // namespace ts2::scene
