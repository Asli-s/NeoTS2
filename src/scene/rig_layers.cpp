#include "rig_layers.hpp"

#include "scene/limb_ik.hpp"
#include "scene/look_at.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <optional>
#include <string_view>

namespace ts2::scene {

namespace {

// A joint's local place as kept between frames: its translation and its rotation as a quaternion.
HeldJoint heldOf(const Transform& t) { return {{t.m[3], t.m[7], t.m[11]}, turnOf(t)}; }

// `joint`, or the node's rest pose when any part of it isn't finite. A held joint carries into
// the next frame, so one broken limb solve or channel value would otherwise stay for good.
HeldJoint finiteOr(const HeldJoint& joint, const Rig::Node& node) {
    const auto finite = [](float v) { return std::isfinite(v); };
    if (std::all_of(joint.translation.begin(), joint.translation.end(), finite) &&
        std::all_of(joint.rotation.begin(), joint.rotation.end(), finite)) {
        return joint;
    }
    return {node.translation, node.rotation};
}

// Contributions this light are left out, as the game does.
constexpr float kLeastWeight = 0.00075f;
// The mixer layer a head's look turns it on, above every clip's.
constexpr int kLookLayer = 8;

struct Contribution {
    int layer = 0;
    double start = 0;
    float weight = 0;
    std::array<float, 4> value{};
    float share = 1;  // the factor on its weight (channelShare)
    bool turns = true;  // false: it only brings a limb's targets and pole (`floor`)
    LimbFloor floor;
};

float ownWeight(const Contribution& part) { return part.weight * part.share; }

// The factor on the weights of a layer's clips weighing `sum` in all, with `left` of the joint not
// taken by the layers above: what is left, shared by the clips' own weights when they take it all.
float layerScale(float sum, float left) { return sum >= 1 ? left / sum : left; }

void order(std::vector<Contribution>& parts) {
    std::stable_sort(parts.begin(), parts.end(), [](const Contribution& a, const Contribution& b) {
        return a.layer != b.layer ? a.layer > b.layer : a.start > b.start;
    });
}

// Turns mixed as the game does, each taking the ones before it part of the way to its own. With more
// than two the order counts.
class TurnMix {
public:
    void add(const std::array<float, 4>& turn, float weight) {
        turn_ = total_ > 0 ? turnToward(turn_, turn, weight / (total_ + weight)) : turn;
        total_ += weight;
    }
    float total() const { return total_; }
    const std::array<float, 4>& turn() const { return turn_; }

private:
    std::array<float, 4> turn_{0, 0, 0, 1};
    float total_ = 0;
};

template <std::size_t N>
bool mix(std::vector<Contribution>& parts, std::array<float, N>& out) {
    order(parts);
    std::array<float, N> sum{};
    TurnMix turns;
    float total = 0;
    float left = 1;
    for (std::size_t i = 0; i < parts.size() && left > 0;) {
        const int layer = parts[i].layer;
        float layerWeight = 0;
        std::size_t end = i;
        for (; end < parts.size() && parts[end].layer == layer; ++end) {
            layerWeight += ownWeight(parts[end]);
        }
        const float scale = layerScale(layerWeight, left);
        for (; i < end; ++i) {
            const float w = scale * ownWeight(parts[i]);
            if (w > kLeastWeight) {
                if constexpr (N == 4) {
                    turns.add(parts[i].value, w);
                } else {
                    for (std::size_t k = 0; k < N; ++k) {
                        sum[k] += w * parts[i].value[k];
                    }
                }
                total += w;
            }
        }
        left *= 1 - std::min(layerWeight, 1.0f);
    }
    if (total <= 0) {
        return false;
    }
    if constexpr (N == 4) {
        out = turns.turn();
    } else {
        for (std::size_t k = 0; k < N; ++k) {
            out[k] = sum[k] / total;
        }
    }
    return true;
}

// A limb joint's mix: the clips' turns weighed with what the limbs' targets and poles put on the
// joint (weighLimbJoint). Sets `solved` to the solved turn's share in the joint (solvedShare). False
// when no clip turn counts.
bool mixLimbJoint(std::vector<Contribution>& parts, std::array<float, 4>& out, float& solved) {
    order(parts);
    // The layers, top first, each part's weight and layer noted. The lists are kept between calls,
    // as every limb joint of every Sim is mixed each frame.
    thread_local std::vector<LimbJointLayer> layers;
    thread_local std::vector<std::pair<float, std::size_t>> weights;
    thread_local std::vector<float> scales;
    layers.clear();
    weights.assign(parts.size(), {});
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i == 0 || parts[i - 1].layer != parts[i].layer) {
            layers.emplace_back();
        }
        auto& sums = layers.back();
        weights[i] = {parts[i].turns ? ownWeight(parts[i]) : 0.0f, layers.size() - 1};
        sums.turns += weights[i].first;
        sums.targets += parts[i].weight * parts[i].floor.targets;
        sums.pole += parts[i].weight * parts[i].floor.pole;
    }
    scales.assign(layers.size(), 0.0f);
    const float ik = weighLimbJoint(layers, scales);
    TurnMix turns;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (const float w = weights[i].first * scales[weights[i].second]; w > kLeastWeight) {
            turns.add(parts[i].value, w);
        }
    }
    solved = solvedShare(ik, turns.total());
    if (turns.total() <= 0) {
        return false;
    }
    out = turns.turn();
    return true;
}

// Additive translations: each weighted value added to the mixed one.
void addOffsets(const std::vector<Contribution>& parts, std::array<float, 3>& out) {
    for (const auto& p : parts) {
        if (p.weight > kLeastWeight) {
            for (std::size_t k = 0; k < 3; ++k) {
                out[k] += p.weight * p.value[k];
            }
        }
    }
}

// Additive rotations: each partly by its weight, chained in order, and the chain applied after the
// mixed rotation, in the joint's own frame.
void addTurns(const std::vector<Contribution>& parts, std::array<float, 4>& out) {
    std::array<float, 4> chain{0, 0, 0, 1};
    bool any = false;
    for (const auto& p : parts) {
        if (p.weight <= kLeastWeight) {
            continue;
        }
        chain = turnProduct(chain, partialTurn(p.value, p.weight));
        any = true;
    }
    if (any) {
        out = turnProduct(out, chain);
    }
}

// The head's turns from the clips, kept to mix again with its aim once the neck is placed.
struct HeadMix {
    HeadChain chain;
    std::vector<Contribution> turns, added;
    std::array<float, 4> start{0, 0, 0, 1};  // where no clip turns it
};

// Turns the head where the clips and the look (null for none) aim it: one aim at their mixed point, mixed
// with the clips' turns as a limb joint's solve is. The look's layer is above every clip's.
void turnHead(const Rig& rig, const HeadMix& mix, std::span<const LimbSource> sources, const HeadLook* look, std::vector<Transform>& local,
              std::vector<Transform>& world) {
    thread_local std::vector<Contribution> turns;
    turns = mix.turns;
    LayeredReach extra;
    if (look != nullptr) {
        turns.push_back({kLookLayer, 0, look->weight, {0, 0, 0, 1}, 1, false, LimbFloor{1, 0}});
        extra = {{look->target, look->pole}, kLookLayer, std::min(look->weight, 1.0f)};
    }
    const auto h = static_cast<std::size_t>(mix.chain.head);
    std::array<float, 4> q = mix.start;
    float share = 1;
    if (mixLimbJoint(turns, q, share)) {
        addTurns(mix.added, q);
        q = unitTurn(q, rig.nodes[h].rotation);
    }
    const auto& m = local[h].m;
    local[h] = Transform::of({m[3], m[7], m[11]}, q);
    placeRig(rig, local, world);
    std::array<float, 4> added{0, 0, 0, 1};
    addTurns(mix.added, added);
    const std::array<int, 2> joints{mix.chain.head, mix.chain.grip};
    const auto reach = mixedReach(rig, sources, joints, world, look != nullptr ? &extra : nullptr);
    if (reach && aimHeadPartly(rig, mix.chain, *reach, q, share, mix.added.empty() ? nullptr : &added, local, world)) {
        placeRig(rig, local, world);
    }
}

// What the clip's limb or head aim through joint `joint` puts on it, none when it has none there.
std::optional<LimbFloor> reachOf(const RigAnimation& clip, int joint, float ms) {
    for (const auto& limb : clip.limbs) {
        const auto at = std::find(limb.joints.begin(), limb.joints.end(), joint);
        if (at != limb.joints.end() && !isAdditive(*clip.animation, limb)) {
            return limbFloor(*clip.animation, limb, static_cast<std::size_t>(at - limb.joints.begin()), ms);
        }
    }
    for (const auto& head : clip.heads) {
        if (head.joints.front() == joint && !isAdditive(*clip.animation, head)) {
            return limbFloor(*clip.animation, head, 0, ms);
        }
    }
    return std::nullopt;
}

// How a clip that started where the Sim no longer stands moves its root joints (see
// LayeredClip::placeMove): their places by the clip's move seen from root_trans's parent, their
// turns by that move seen from root_trans's own axes, as the game does. Additive channels don't
// move, as they are offsets on top of the other clips.
struct RootMove {
    Transform place;
    std::array<float, 4> turn{0, 0, 0, 1};
};

void rootMovesOf(const Rig& rig, std::span<const LayeredClip> clips, int rootTrans, std::vector<std::optional<RootMove>>& moves) {
    moves.assign(clips.size(), std::nullopt);
    if (rootTrans < 0) {
        return;
    }
    // root_trans's parent at rest, in the rig's space. A node's parent comes before it, which also
    // ends the walk up through a broken file's parents.
    Transform parent;
    for (int i = rig.nodes[static_cast<std::size_t>(rootTrans)].parent, below = rootTrans; i >= 0 && i < below;
         below = i, i = rig.nodes[static_cast<std::size_t>(i)].parent) {
        const auto& node = rig.nodes[static_cast<std::size_t>(i)];
        parent = Transform::of(node.translation, node.rotation) * parent;
    }
    const auto& own = rig.nodes[static_cast<std::size_t>(rootTrans)].rotation;
    const std::array<float, 4> ownBack{-own[0], -own[1], -own[2], own[3]};
    for (std::size_t c = 0; c < clips.size(); ++c) {
        if (clips[c].placeMove) {
            const Transform place = parent.rigidInverse() * *clips[c].placeMove * parent;
            moves[c] = RootMove{place, turnProduct(ownBack, turnProduct(turnOf(place), own))};
        }
    }
}

} // namespace

void poseRigLayered(const Rig& rig, std::span<const LayeredClip> clips, std::vector<Transform>& world, std::vector<HeldJoint>* held,
                    const std::function<std::optional<HeadLook>(const HeadPlace&)>* look, const std::function<float()>* bodyTurn) {
    world.resize(rig.nodes.size());
    const bool holding = held != nullptr && held->size() == rig.nodes.size();
    // The working lists are kept between calls, as every Sim is posed each frame.
    thread_local std::vector<Transform> local;
    thread_local std::vector<Contribution> rotations, translations, addedRotations, addedTranslations;
    thread_local std::vector<float> shares;
    thread_local std::vector<bool> limbJoint;
    thread_local std::vector<std::optional<RootMove>> rootMoves;
    thread_local std::vector<LimbSource> sources, headSources;
    thread_local HeadMix headMix;
    local.assign(rig.nodes.size(), Transform{});
    headMix.turns.clear();
    headMix.added.clear();
    // The share of the solved turn in each limb joint, 1 elsewhere.
    shares.assign(rig.nodes.size(), 1.0f);
    const auto frozen = [&](const LayeredClip& clip) { return clip.pose != nullptr && clip.pose->size() == rig.nodes.size(); };
    const auto usable = [&](const LayeredClip& clip) {
        return (frozen(clip) || (clip.animation != nullptr && clip.animation->animation)) && clip.weight > 0 && !(holding && clip.layer < 0);
    };
    // The joints some clip's limb reaches with, and the head it aims, which mix with their solve.
    limbJoint.assign(rig.nodes.size(), false);
    bool aimed = false;
    for (const auto& clip : clips) {
        if (usable(clip) && !frozen(clip) && !clip.keptOnly) {
            for (const auto& limb : clip.animation->limbs) {
                if (!isAdditive(*clip.animation->animation, limb)) {
                    for (const int j : limb.joints) {
                        limbJoint[static_cast<std::size_t>(j)] = true;
                    }
                }
            }
            for (const auto& chain : clip.animation->heads) {
                aimed = true;
                if (!isAdditive(*clip.animation->animation, chain)) {
                    limbJoint[static_cast<std::size_t>(chain.joints.front())] = true;
                }
            }
        }
    }
    const bool looking = look != nullptr && *look;
    headMix.chain = looking || aimed ? headChain(rig) : HeadChain{};
    const HeadChain& head = headMix.chain;
    const SpineChain spine = looking && head.head >= 0 ? spineChain(rig, head) : SpineChain{};
    struct SpineJoint {
        bool mixed = false;
        std::array<float, 4> turn{0, 0, 0, 1};
    };
    std::array<SpineJoint, 4> spineJoints{};
    thread_local std::array<std::vector<Contribution>, 4> spineAddedTurns;
    thread_local std::vector<Contribution> spineTurns;
    const int rootTrans = rig.find("root_trans"), rootRot = rig.find("root_rot");
    rootMovesOf(rig, clips, rootTrans, rootMoves);
    for (std::size_t i = 0; i < rig.nodes.size(); ++i) {
        const bool root = static_cast<int>(i) == rootTrans || static_cast<int>(i) == rootRot;
        rotations.clear();
        translations.clear();
        addedRotations.clear();
        addedTranslations.clear();
        // The clips that only keep a pose come last, after what the others move is known.
        std::size_t moved[4] = {};
        for (std::size_t n = 0; n < 2 * clips.size(); ++n) {
            const bool keptPass = n >= clips.size();
            if (n == clips.size()) {
                moved[0] = translations.size(), moved[1] = rotations.size();
                moved[2] = addedTranslations.size(), moved[3] = addedRotations.size();
            }
            const auto& clip = clips[n % clips.size()];
            const auto& rootMove = rootMoves[n % clips.size()];
            const RootMove* move = root && rootMove ? &*rootMove : nullptr;
            if (clip.keptOnly != keptPass || !usable(clip) || (root && clip.bodyOnly)) {
                continue;
            }
            if (frozen(clip)) {
                // A held pose moves the joint as it was held, its root joints by the clip's place move.
                auto t = (*clip.pose)[i].translation;
                auto q = (*clip.pose)[i].rotation;
                // As a clip's channels move them: root_trans's place and root_rot's turn.
                if (move != nullptr && static_cast<int>(i) == rootTrans) {
                    move->place.apply(t.data(), true);
                }
                if (move != nullptr && static_cast<int>(i) == rootRot) {
                    q = turnProduct(move->turn, q);
                }
                translations.push_back({clip.layer, clip.start, clip.weight, {t[0], t[1], t[2], 0}, 1});
                rotations.push_back({clip.layer, clip.start, clip.weight, q, 1, true, LimbFloor{}});
                continue;
            }
            const auto& channels = clip.animation->animation->channels;
            const auto reach = limbJoint[i] ? reachOf(*clip.animation, static_cast<int>(i), clip.ms) : std::nullopt;
            if (i < clip.animation->translation.size() && !(clip.noRootMove && static_cast<int>(i) == rootTrans)) {
                const int c = clip.animation->translation[i];
                if (const float share = channelShare(*clip.animation, c, clip.ms); c >= 0 && share >= 0) {
                    const auto& channel = channels[static_cast<std::size_t>(c)];
                    const auto& k = channel.components;
                    std::array<float, 3> t = fittedPlace(placeFitAt(*clip.animation, i), {k[0].sample(clip.ms), k[1].sample(clip.ms), k[2].sample(clip.ms)}, clip.ms);
                    if (clip.animation->mirrored) {
                        t = mirroredPlace(t, rig.nodes[i].mirrorAxis);
                    }
                    t = turnedPlace(t, rig.nodes[i].turnAxis, clip.turn);
                    if (move != nullptr && !channel.additive()) {
                        move->place.apply(t.data(), true);
                    }
                    if (channel.additive()) {
                        addedTranslations.push_back({clip.layer, clip.start, clip.weight * share, {t[0], t[1], t[2], 0}});
                    } else {
                        translations.push_back({clip.layer, clip.start, clip.weight, {t[0], t[1], t[2], 0}, share});
                    }
                }
            }
            bool turns = false;
            if (i < clip.animation->rotation.size()) {
                const int c = clip.animation->rotation[i];
                if (const float share = channelShare(*clip.animation, c, clip.ms); c >= 0 && share >= 0) {
                    const auto& channel = channels[static_cast<std::size_t>(c)];
                    // An added turn is the channel's own value: the joint's animation turn and the
                    // turn to the clip's heading only go into averaged turns.
                    if (channel.additive()) {
                        addedRotations.push_back({clip.layer, clip.start, clip.weight * share,
                                                  channelTurnOf(rig, *clip.animation, i, c, clip.ms, local, true)});
                    } else {
                        auto q = channelTurnOf(rig, *clip.animation, i, c, clip.ms, local, false);
                        q = turnedTurn(q, rig.nodes[i].turnAxis, clip.turn);
                        if (rootMove && (root || rig.nodes[i].name.ends_with("_orient"))) {
                            q = turnProduct(rootMove->turn, q);
                        }
                        rotations.push_back({clip.layer, clip.start, clip.weight, q, share, true, reach.value_or(LimbFloor{})});
                        turns = true;
                    }
                }
            }
            if (reach && !turns) {
                rotations.push_back({clip.layer, clip.start, clip.weight, {0, 0, 0, 1}, 1, false, *reach});
            }
        }
        if (moved[0] > 0) {
            translations.resize(moved[0]);
        }
        if (moved[1] > 0) {
            rotations.resize(moved[1]);
        }
        addedTranslations.resize(moved[2]);
        addedRotations.resize(moved[3]);
        const auto& node = rig.nodes[i];
        std::array<float, 3> t = holding ? (*held)[i].translation : node.translation;
        std::array<float, 4> q = holding ? (*held)[i].rotation : node.rotation;
        if (static_cast<int>(i) == head.head) {
            headMix.turns = rotations;
            headMix.added = addedRotations;
            headMix.start = q;
        }
        // Additive channels only count where some other clip moves the joint.
        if (mix(translations, t)) {
            addOffsets(addedTranslations, t);
        }
        const bool mixed = limbJoint[i] ? mixLimbJoint(rotations, q, shares[i]) : mix(rotations, q);
        for (std::size_t k = 0; k < spine.count; ++k) {
            if (spine.joints[k] == static_cast<int>(i)) {
                spineJoints[k] = {mixed, q};
                spineAddedTurns[k] = addedRotations;
            }
        }
        if (mixed) {
            addTurns(addedRotations, q);
            const float length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            q = length > 1e-6f ? std::array<float, 4>{q[0] / length, q[1] / length, q[2] / length, q[3] / length} : node.rotation;
        }
        local[i] = Transform::of(t, q);
        if (held != nullptr) {
            held->resize(rig.nodes.size());
            (*held)[i] = finiteOr({t, q}, node);
        }
    }
    placeRig(rig, local, world);
    // The move for a clip's limbs in the skeleton's space: its placeMove, or for a clip whose root move
    // is left out, from where the clip has its root to where the root is drawn.
    const auto rootMove = [&](const LayeredClip& clip) -> Transform {
        if (clip.placeMove) {
            return *clip.placeMove;
        }
        if (!clip.noRootMove || rootTrans < 0 || rig.nodes[static_cast<std::size_t>(rootTrans)].parent < 0) {
            return {};
        }
        const auto& moves = clip.animation->translation;
        if (static_cast<std::size_t>(rootTrans) >= moves.size() || moves[static_cast<std::size_t>(rootTrans)] < 0) {
            return {};
        }
        const auto& channels = clip.animation->animation->channels;
        // Each root joint as the clip alone has it, up from the skeleton.
        const auto own = [&](int i) {
            const auto& node = rig.nodes[static_cast<std::size_t>(i)];
            std::array<float, 3> t = node.translation;
            std::array<float, 4> q = node.rotation;
            // The clip's own (not additive) channel of the joint in `list`, -1 for none.
            const auto channelOf = [&](const std::vector<int>& list) {
                const auto at = static_cast<std::size_t>(i);
                const int c = at < list.size() ? list[at] : -1;
                return c >= 0 && !channels[static_cast<std::size_t>(c)].additive() ? c : -1;
            };
            if (const int c = channelOf(clip.animation->translation); c >= 0) {
                const auto& k = channels[static_cast<std::size_t>(c)].components;
                t = fittedPlace(placeFitAt(*clip.animation, static_cast<std::size_t>(i)), {k[0].sample(clip.ms), k[1].sample(clip.ms), k[2].sample(clip.ms)}, clip.ms);
                if (clip.animation->mirrored) {
                    t = mirroredPlace(t, node.mirrorAxis);
                }
                t = turnedPlace(t, node.turnAxis, clip.turn);
            }
            if (const int c = channelOf(clip.animation->rotation); c >= 0) {
                q = animatedRotation(node, channels[static_cast<std::size_t>(c)], clip.ms);
                if (clip.animation->mirrored) {
                    q = mirroredTurn(q, node.mirrorAxis);
                }
                q = turnedTurn(q, node.turnAxis, clip.turn);
            }
            return Transform::of(t, q);
        };
        // Walked up to the skeleton, and in a broken rig no more steps than the rig has nodes.
        const int skeleton = rig.nodes[static_cast<std::size_t>(rootTrans)].parent;
        Transform below;
        std::size_t steps = 0;
        for (int i = rootTrans; i >= 0 && i != skeleton && steps < rig.nodes.size(); i = rig.nodes[static_cast<std::size_t>(i)].parent, ++steps) {
            below = own(i) * below;
        }
        const Transform ownWorld = world[static_cast<std::size_t>(skeleton)] * below;
        const auto& drawn = world[static_cast<std::size_t>(rootTrans)];
        // The root keeps the drawn turn, so only the place counts.
        return Transform::of({drawn.m[3] - ownWorld.m[3], drawn.m[7] - ownWorld.m[7], drawn.m[11] - ownWorld.m[11]}, {0, 0, 0, 1});
    };
    // The clips with limbs and head aims, each with its fade and layer: the solves mix their targets as
    // the game does, and the joint mix above has already weighed the limbs' against every clip's turns.
    sources.clear();
    headSources.clear();
    for (const auto& clip : clips) {
        if (!clip.animation || !clip.animation->animation || clip.keptOnly || (holding && clip.layer < 0) || frozen(clip) ||
            !(clip.weight > kLeastWeight)) {
            continue;
        }
        const auto add = [&](const std::vector<LimbChain>& chains, std::vector<LimbSource>& list) {
            if (!chains.empty()) {
                list.push_back({clip.animation->animation.get(), &chains, clip.ms, clip.weight, clip.turn, clip.layer, clip.start,
                                clip.objectFrame, rootMove(clip), clip.objectBone});
            }
        };
        add(clip.animation->limbs, sources);
        add(clip.animation->heads, headSources);
    }
    const auto keep = [&](int joint) {
        const auto j = static_cast<std::size_t>(joint);
        if (held != nullptr && held->size() == rig.nodes.size()) {
            (*held)[j] = finiteOr(heldOf(local[j]), rig.nodes[j]);
        }
    };
    // The look's body turn comes first among the spine's added turns, at full strength as the
    // look's weight is already in it.
    const auto turnSpine = [&](float turn) {
        for (std::size_t k = 0; k < spine.count && std::isfinite(turn); ++k) {
            if (!spineJoints[k].mixed) {
                continue;
            }
            const auto j = static_cast<std::size_t>(spine.joints[k]);
            const float half = 0.5f * turn * kSpineShares[k];
            spineTurns = spineAddedTurns[k];
            std::array<float, 4> added{0, 0, 0, std::cos(half)};
            added[head.pet ? 2 : 1] = std::sin(half);
            spineTurns.insert(spineTurns.begin(), {0, 0, 1, added});
            std::array<float, 4> q = spineJoints[k].turn;
            addTurns(spineTurns, q);
            const float length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            q = length > 1e-6f ? std::array<float, 4>{q[0] / length, q[1] / length, q[2] / length, q[3] / length} : rig.nodes[j].rotation;
            const auto& m = local[j].m;
            local[j] = Transform::of({m[3], m[7], m[11]}, q);
            keep(spine.joints[k]);
        }
    };
    const auto aimHeads = [&](const HeadLook* at) {
        turnHead(rig, headMix, headSources, at, local, world);
        keep(head.head);
    };
    // The look moves on with the body turned as the look last had it and the head where the clips have
    // it. Then the head is aimed again, with the look, under the body as the look now turns it.
    const float bodyWas = spine.count > 0 && bodyTurn != nullptr && *bodyTurn ? (*bodyTurn)() : 0.0f;
    if (bodyWas != 0) {
        turnSpine(bodyWas);
        placeRig(rig, local, world);
    }
    const bool clipsAim = head.head >= 0 && !headSources.empty();
    if (clipsAim) {
        aimHeads(nullptr);
    }
    if (looking && head.head >= 0) {
        const auto place = headPlace(rig, head, world);
        const auto aim = place ? (*look)(*place) : std::nullopt;
        if (aim && aim->weight > kLeastWeight) {
            if (aim->spineTurn != bodyWas) {
                turnSpine(aim->spineTurn);
            }
            aimHeads(&*aim);
        } else if (bodyWas != 0) {
            turnSpine(0);
            placeRig(rig, local, world);
            if (clipsAim) {
                aimHeads(nullptr);
            }
        }
    }
    // The limbs come last, as a hand can reach for the head and the arms hang from the spine.
    if (!sources.empty()) {
        solveLimbs(rig, sources, local, world, &shares);
        // A joint keeps the pose it was drawn in, its limb's reach included.
        for (const auto& s : sources) {
            for (const auto& limb : *s.limbs) {
                for (const int j : limb.joints) {
                    keep(j);
                }
            }
        }
    }
}

namespace {

bool sameName(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

// One clip's value for a morph or an eye value.
struct MixPart {
    int layer;
    float weight, value;
};

// The clips' values mixed as on a joint, layer by layer from the top, each counting only above
// 0.00075. None when none counts.
std::optional<float> mixLayered(std::vector<MixPart>& list) {
    constexpr float kLeast = 0.00075f;  // the game's mixer leaves out a smaller share
    std::stable_sort(list.begin(), list.end(), [](const MixPart& x, const MixPart& y) { return x.layer > y.layer; });
    float sum = 0, total = 0, left = 1;
    for (std::size_t i = 0; i < list.size() && left > 0;) {
        const int layer = list[i].layer;
        float layerWeight = 0;
        std::size_t end = i;
        for (; end < list.size() && list[end].layer == layer; ++end) {
            layerWeight += list[end].weight;
        }
        const float scale = layerWeight >= 1 ? left / layerWeight : left;
        for (; i < end; ++i) {
            const float w = scale * list[i].weight;
            if (w > kLeast) {
                sum += w * list[i].value;
                total += w;
            }
        }
        left *= 1 - std::min(layerWeight, 1.0f);
    }
    return total > 0 ? std::optional<float>(sum / total) : std::nullopt;
}

// A channel's value of component `component` at `ms`: a constant channel keeps its first.
float channelValue(const anim::Channel& channel, std::size_t component, float ms) {
    constexpr std::uint32_t kConstant = 0x10000;
    return channel.components[component].sample((channel.flags & kConstant) != 0 ? 0.0f : ms);
}

} // namespace

namespace {

// The morph channels of `a` that weigh a morph of `mesh`, each with that morph.
std::vector<MorphBindings::Binding> bindMorphs(const Mesh& mesh, const anim::Animation& a, bool mirrored) {
    std::vector<MorphBindings::Binding> bound;
    constexpr std::size_t kMost = 0xFFFF;
    for (std::size_t t = 0; t < a.morphTargets.size() && t <= kMost; ++t) {
        const auto& target = a.morphTargets[t];
        if (target.type != anim::kMorphTargetType) {
            continue;
        }
        const bool anyGroup = target.group == "*";
        for (std::size_t c = 0; c < target.channels.size() && c <= kMost; ++c) {
            const auto& channel = target.channels[c];
            if (channel.additive() || channel.components.empty()) {
                continue;
            }
            const std::string name = mirrored ? mirroredJointName(channel.name) : channel.name;
            for (std::size_t m = 0; m < mesh.morphs.size() && m < Primitive::kNoMorph; ++m) {
                if ((anyGroup || sameName(target.group, mesh.morphs[m].group)) && sameName(name, mesh.morphs[m].name)) {
                    bound.push_back({static_cast<std::uint16_t>(t), static_cast<std::uint16_t>(c), static_cast<std::uint8_t>(m)});
                    break;
                }
            }
        }
    }
    return bound;
}

} // namespace

void holdMorphs(const Mesh& mesh, std::span<const cobject::SavedBlend> held, std::vector<float>& weights) {
    for (std::size_t m = 0; m < mesh.morphs.size() && m < weights.size(); ++m) {
        for (const auto& b : held) {
            if (b.group == mesh.morphs[m].group && b.name == mesh.morphs[m].name) {
                weights[m] = b.weight;
            }
        }
    }
}

void mixMorphWeights(const Mesh& mesh, std::span<const LayeredClip> clips, std::vector<float>& weights, MorphBindings* bindings,
                     int meshIndex) {
    weights.resize(mesh.morphs.size(), 0.0f);
    thread_local std::vector<std::vector<MixPart>> parts, kept;
    thread_local std::vector<char> moved;  // by a clip that isn't a pose left below the others
    parts.assign(mesh.morphs.size(), {});
    kept.assign(mesh.morphs.size(), {});
    moved.assign(mesh.morphs.size(), 0);
    std::vector<MorphBindings::Binding> local;
    for (const auto& clip : clips) {
        const auto& shared = clip.animation != nullptr ? clip.animation->animation : nullptr;
        if (!shared || !(clip.weight > 0) || shared->morphTargets.empty()) {
            continue;
        }
        const std::vector<MorphBindings::Binding>* bound = nullptr;
        if (bindings != nullptr && meshIndex >= 0) {
            auto [entry, added] = bindings->entries.try_emplace({meshIndex, shared.get(), clip.animation->mirrored});
            if (added || entry->second.morphs != mesh.morphs) {
                entry->second.animation = shared;
                entry->second.morphs = mesh.morphs;
                entry->second.bound = bindMorphs(mesh, *shared, clip.animation->mirrored);
            }
            bound = &entry->second.bound;
        } else {
            local = bindMorphs(mesh, *shared, clip.animation->mirrored);
            bound = &local;
        }
        for (const auto& b : *bound) {
            if (b.morph >= parts.size() || b.target >= shared->morphTargets.size() || b.channel >= shared->morphTargets[b.target].channels.size()) {
                continue;
            }
            const float v = channelValue(shared->morphTargets[b.target].channels[b.channel], 0, clip.ms);
            if (std::isfinite(v)) {
                (clip.keptOnly ? kept : parts)[b.morph].push_back({clip.layer, clip.weight, v});
                if (!clip.keptOnly && clip.layer >= 0) {
                    moved[b.morph] = 1;
                }
            }
        }
    }
    for (std::size_t m = 0; m < parts.size(); ++m) {
        auto& counted = moved[m] == 0 && !kept[m].empty() ? kept[m] : parts[m];
        if (const auto mixed = counted.empty() ? std::nullopt : mixLayered(counted)) {
            weights[m] = *mixed;
        }
    }
}

void mixEyes(std::span<const LayeredClip> clips, std::array<float, 4>& eyes) {
    std::array<std::vector<MixPart>, 4> parts;
    for (const auto& clip : clips) {
        const anim::Animation* a = clip.animation != nullptr ? clip.animation->animation.get() : nullptr;
        if (a == nullptr || !(clip.weight > 0)) {
            continue;
        }
        for (const auto& target : a->morphTargets) {
            if (target.type != anim::kEyeTargetType) {
                continue;
            }
            for (const auto& channel : target.channels) {
                if (channel.additive() || channel.components.empty()) {
                    continue;
                }
                const bool mirrored = clip.animation->mirrored;
                const std::string name = mirrored ? mirroredJointName(channel.name) : channel.name;
                const auto add = [&](std::size_t at, std::size_t component, bool otherSide = false) {
                    if (component < channel.components.size()) {
                        const float v = channelValue(channel, component, clip.ms);
                        if (std::isfinite(v)) {
                            parts[at].push_back({clip.layer, clip.weight, otherSide ? -v : v});
                        }
                    }
                };
                if (sameName(name, "eyedirection")) {
                    add(0, 0);
                    add(1, 1, mirrored);
                } else if (sameName(name, "l_eyestretch")) {
                    add(2, 0);
                } else if (sameName(name, "r_eyestretch")) {
                    add(3, 0);
                }
            }
        }
    }
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (const auto mixed = parts[i].empty() ? std::nullopt : mixLayered(parts[i])) {
            eyes[i] = *mixed;
        }
    }
}

} // namespace ts2::scene
