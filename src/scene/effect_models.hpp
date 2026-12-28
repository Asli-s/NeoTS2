#pragma once

#include "formats/effects.hpp"
#include "scene/builder.hpp"
#include "scene/effect_player.hpp"
#include "scene/model_particles.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ts2::scene {

// The models effects show in the neighborhood: those of model blocks (as the sailboats and buoys) and of
// model particles (particle blocks with kModel, as the carousel and a wind turbine's blades), drawn by
// instances kept in the scene for them: as many of each model as the effects can show at once.
class EffectModels {
public:
    // Keeps instances for the models `effect` of `file` can show, hidden until placed, up to a limit
    // for each model in the scene. Returns how many it added. Instances are mirrored in the
    // neighborhood's water, as the game mirrors effects.
    std::size_t reserve(SceneBuilder& builder, const effects::File& file, const std::string& effect);

    // False, adding nothing, when `scene` has no instance of one of the models to copy.
    bool reserveCopies(Scene& scene, const effects::File& file, const std::string& effect);
    void append(const EffectModels& added, std::size_t first);

    // One instance as it should be drawn now.
    struct Placed {
        std::size_t instance = 0;
        bool shown = false;
        Transform transform;
        std::optional<std::array<float, 4>> shapeColor;  // none for a model drawn as it is
    };

    // Where every kept instance is drawn for the models `player` shows now. Instances left over are
    // hidden, all of them without a player. A model shown more often than it has instances is drawn
    // that many times only.
    void place(const EffectPlayer* player, std::vector<Placed>& out) const;

    bool empty() const { return models_.empty(); }

private:
    struct Kept {
        std::vector<std::size_t> instances;
        ParticleLook takes;
    };
    std::map<std::string, Kept> models_;
};

// The turn of `place` as the game gives a model: its rotation made a unit quaternion (x, y, z, w),
// so a scale in it is dropped.
std::array<float, 4> modelTurn(const EmitterPlace& place);

// The name of a model block's model without its "_cres" ending, as SceneBuilder::model takes it.
std::string modelName(std::string name);

} // namespace ts2::scene
