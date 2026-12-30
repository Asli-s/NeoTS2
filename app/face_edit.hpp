#pragma once

#include "scene/face_sliders.hpp"
#include "scene/newborn_face_shape.hpp"
#include "scene/scene.hpp"
#include "scene/sims.hpp"
#include "scene/sim_subdivide.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The last step's weight when it is this preset within these regions, else 0.
float presetWeight(const std::vector<ts2::scene::FaceStep>& steps, const std::string& family, const std::string& regions);

// Adds a preset to a face's steps. A pick blends the rest of the way to it, a nudge a tenth of the way
// more, with the weight kept in hundredths. False when the face is there already.
bool addPresetPick(std::vector<ts2::scene::FaceStep>& steps, const std::string& family, const std::string& regions, bool nudge);

bool showsFarFace(const ts2::scene::Scene& scene, const ts2::scene::Actor& actor);

// A drawn face that follows a slider while it is dragged, without building the Sim again.
class FaceDrag {
public:
    // `start` is the face `actor` shows as the drag begins. None when the actor has no face mesh.
    static std::optional<FaceDrag> begin(const ts2::scene::Scene& scene, const ts2::scene::Actor& actor, ts2::scene::NewbornFaceVertices start);

    std::size_t mesh() const { return mesh_; }
    // Moves the mesh's vertices to `face`. Returns how many of them to send to the renderer, from the
    // first one on, 0 when the face doesn't fit.
    std::uint32_t move(ts2::scene::Scene& scene, const ts2::scene::NewbornFaceVertices& face) const;

private:
    std::size_t mesh_ = 0;
    std::vector<std::vector<float>> positions_, normals_;
    std::vector<std::vector<int>> match_;  // the face's vertex for each drawn vertex, -1 for none
    std::vector<std::shared_ptr<const ts2::scene::SmoothFollow>> follow_;
    std::vector<float> start_;
};

} // namespace app
