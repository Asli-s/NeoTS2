// What every renderer takes from the game: where to look, and what to draw over the scene.
#pragma once

#include "render/math.hpp"
#include "scene/lit_ground.hpp"
#include "scene/object_shadow.hpp"
#include "scene/particle_quads.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstddef>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace ts2::render {

// Where the camera is and what it looks at, in game coordinates (z up).
struct Camera {
    Vec3 eye{10, -10, 10};
    Vec3 target{0, 0, 0};
    float fovY = 0.7f;  // radians
    float fovX = 0;  // radians across the screen, used instead of fovY when set
    // The picture moved sideways without turning the camera, in half screen widths (negative is left).
    float shiftX = 0;
    float shiftY = 0;  // in half screen heights (negative is down)
    float farPlane = 500;  // surfaces wholly beyond it aren't drawn
    float nearPlane = 0;  // 0: a ten-thousandth of farPlane
    Vec3 up{0, 0, 1};
    // With a width, the view is square on instead of in perspective: left, right, bottom and top around
    // the line from the eye to the target, in world units.
    std::array<float, 4> orthographic{};
    // Cuts surfaces at farPlane, so the sky shows behind them. Such a view has no smooth edges or ambient
    // occlusion.
    bool cutsFar = false;
};

// The texture of a sprite that shows the scene's second view (see IRenderer::drawInset).
constexpr int kInsetTexture = -2;

// A textured rectangle drawn over the scene, in screen pixels from the top left. Texture -1 draws
// the plain color.
struct Sprite {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    int texture = -1;
    float color[4] = {1, 1, 1, 1};
    bool moving = false;  // a video's frame, enlarged by following its edges (see ui.frag)
};

// A run of particle corners drawn with one texture and one way of drawing.
struct ParticleBatch {
    int image = -1;               // the scene's image
    std::uint8_t draw = 0;        // see effects::ParticleBlock::Draw
    int layer = 0;                // on the scale of scene::Material::layer
    std::uint32_t firstVertex = 0, vertices = 0;
};

struct ShadowCaster {
    std::vector<std::size_t> instances;
    Vec3 root{};                         // its root joint, in world coordinates (indoors at the height of its feet)
    int level = 0;                       // the storey it stands on, as scene::Instance::level counts them
    // Indoors (not in room 0) the shadow looks straight down and lies on a quad under the Sim (see
    // simshadows::indoorCamera), turned with its model's +y axis.
    bool indoor = false;
    Vec3 forward{0, 1, 0};
    std::optional<std::array<float, 16>> objectCamera;
};

// The projected shadows drawn from the next frame on.
struct Shadows {
    std::vector<ShadowCaster> casters;
    Vec3 toSun{0, 0, 1};                  // the lighting state's sun line, toward the sun
    std::array<float, 3> shade{1, 1, 1};  // what a shadow multiplies the ground by (see simshadows::shade)
    int groundLevel = 0;                  // the level of the lot's terrain
    // Sun Shadows at Realistic: the sun's light in the lot's light maps (see scene::Scene::ShadowLook).
    // The sun's shadows are then drawn from what it sees, in place of the outdoor pictures here.
    std::optional<std::array<float, 3>> sunLight;
    // The ceilings it is drawn with besides the scene, sent again only when they change, and their place.
    std::shared_ptr<const std::vector<std::array<float, 3>>> ceilings;
    scene::Transform ceilingPlace;
    // Lamp Shadows: the lamps lit now, null with it off.
    std::shared_ptr<const std::vector<scene::ShadowLamp>> lamps;
    // The lot objects' shadows from the sun. Their pictures are drawn again only when this changes.
    std::shared_ptr<const scene::objectshadow::Layout> objects;
    // The lot's lit ground for bounce light (not in the original game), sent again only when this changes.
    std::shared_ptr<const scene::LitGround> litGround;
    // The balls the Sims send bounce light from (see scene::litground::simBalls).
    std::vector<std::array<float, 4>> simBalls;
};

} // namespace ts2::render
