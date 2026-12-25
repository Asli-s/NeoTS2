#pragma once

#include "formats/tga.hpp"
#include "render/irenderer.hpp"
#include "scene/animation_library.hpp"
#include "scene/cas_picture.hpp"
#include "scene/pie_head.hpp"
#include "scene/portrait.hpp"
#include "scene/scene.hpp"

#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace app {

// Draws a Sim on the lot as the game draws its portrait: alone, in one of its age's UI poses picked
// at random, from in front of its head, over a transparent background (256 pixels square). Nullopt
// when the Sim has no actor on the lot or can't be drawn. The renderer's shown instances and the
// Sim's joints are changed, and the next frame sets them again.
[[nodiscard]] std::optional<ts2::tga::Pixels> drawPortrait(const ts2::scene::Scene& lot, ts2::render::IRenderer& renderer,
                                             ts2::scene::AnimationLibrary& animations, std::uint32_t sim, std::mt19937& random);
// False for an empty portrait, as one drawn before its Sim's models reached the graphics card is.
[[nodiscard]] bool showsSim(const ts2::tga::Pixels& portrait);
// The same for an actor kept out of the lot's actors, such as a Sim's copy in its everyday outfit. With
// `hateLetter` in one of a hate letter's poses.
[[nodiscard]] std::optional<ts2::tga::Pixels> drawPortrait(const ts2::scene::Scene& lot, ts2::render::IRenderer& renderer,
                                             ts2::scene::AnimationLibrary& animations, const ts2::scene::Actor& actor,
                                             std::mt19937& random, bool hateLetter = false);
// The same in the pose given, bound to the actor's rig, which another thread may have read.
[[nodiscard]] std::optional<ts2::tga::Pixels> drawPortrait(const ts2::scene::Scene& lot, ts2::render::IRenderer& renderer,
                                             const ts2::scene::Actor& actor, const ts2::scene::RigAnimation* pose);

// Draws a part picture's Sim (see LotLife::addHairPictureSim) alone in its picture pose with the
// picture's camera and lights, over a transparent background (PictureView::kSize pixels square).
// Nullopt when it can't be drawn. The renderer's shown instances are changed, and the caller shows
// the lot's again.
[[nodiscard]] std::optional<ts2::tga::Pixels> drawPartPicture(const ts2::scene::Scene& lot, ts2::render::IRenderer& renderer,
                                                ts2::scene::AnimationLibrary& animations, const ts2::scene::Actor& actor,
                                                const std::string& pose, const ts2::scene::PictureView& view,
                                                unsigned side = ts2::scene::PictureView::kSize);

// Draws the appearance editor's Sim view: the Sim view's Sim (see LotLife::addSimViewSim) alone in
// `pose`, turned `turn` radians, with the Sim view camera `away` times as far off and the portrait's lights, over a
// transparent background, `width` x `height` pixels. Its hair is moved on to `hair`'s clock. Nullopt when
// it can't be drawn. The renderer's shown instances are changed, and the caller shows the lot's again.
[[nodiscard]] std::optional<ts2::tga::Pixels> drawSimView(const ts2::scene::Scene& lot, ts2::render::IRenderer& renderer,
                                            ts2::scene::AnimationLibrary& animations, const ts2::scene::Actor& actor,
                                            const std::string& pose, unsigned width, unsigned height, float turn,
                                            ts2::scene::ViewHair& hair, float away = 1);

// The same for Plan Outfit's Sim view (see LotLife::addPlanOutfitSim), framed by the outfit view
// camera (see ts2::scene::outfitViewCamera) and lit as the appearance editor's.
[[nodiscard]] std::optional<ts2::tga::Pixels> drawOutfitView(const ts2::scene::Scene& lot, ts2::render::IRenderer& renderer,
                                                             ts2::scene::AnimationLibrary& animations, const ts2::scene::Actor& actor,
                                                             const std::string& pose, unsigned width, unsigned height, float turn,
                                                             ts2::scene::ViewHair& hair, std::optional<float> zoom = std::nullopt,
                                                             const ts2::scene::ViewLens& lens = {});

// The head in the middle of the pie menu, the Sim standing in `pose`.
[[nodiscard]] std::optional<ts2::tga::Pixels> drawPieHead(const ts2::scene::Scene& lot, ts2::render::IRenderer& renderer,
                                                          ts2::scene::AnimationLibrary& animations, const ts2::scene::Actor& actor,
                                                          const std::string& pose, unsigned width, unsigned height,
                                                          const ts2::scene::PieHeadKind& kind, ts2::scene::PieHeadView& view);

// A Sim in the family picture, built at its slot (see LotLife::addFamilyPictureSim).
struct FamilyPictureActor {
    ts2::scene::Actor actor;
    std::string pose;  // the animation's name without "_anim"
};

// Draws a household's family picture: each actor in its pose, with the stage's camera and lights
// and their soft shadow on the floor, over a transparent background (FamilyPictureStage::kSize
// pixels square). Its colour is premultiplied by its alpha. Nullopt when nothing can be drawn.
// The renderer's shown instances are changed, and the caller shows the lot's again.
[[nodiscard]] std::optional<ts2::tga::Pixels> drawFamilyPicture(const ts2::scene::Scene& lot, ts2::render::IRenderer& renderer,
                                                  ts2::scene::AnimationLibrary& animations, const std::vector<FamilyPictureActor>& actors,
                                                  const ts2::scene::FamilyPictureStage& stage);

// One of a photo booth's pictures: each actor in its pose before the backdrop (its instances
// `backdrop`), `size` pixels square, as drawn over black. Nullopt when it can't be drawn. The
// renderer's shown instances are changed, and the caller shows the lot's again.
[[nodiscard]] std::optional<ts2::tga::Pixels> drawBoothPicture(const ts2::scene::Scene& lot, ts2::render::IRenderer& renderer,
                                                               ts2::scene::AnimationLibrary& animations, const std::vector<FamilyPictureActor>& actors,
                                                               const std::vector<std::size_t>& backdrop, const ts2::scene::PictureView& view, unsigned size);

} // namespace app
