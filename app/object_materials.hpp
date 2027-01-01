#pragma once

#include "scene/animation_library.hpp"
#include "scene/assets.hpp"
#include "scene/builder.hpp"
#include "scene/scene.hpp"
#include "scene/sim_builder.hpp"
#include "sim/object_snow.hpp"
#include "sim/world.hpp"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace app {

// Time into an object's clip of `length` ms at `nowMs`: looping clips wrap, the others hold their
// last pose, and so does a looping clip whose counted plays have ended. A stopped one holds the
// pose it was stopped at.
float clipMs(const ts2::sim::PlayingAnimation& playing, double length, double nowMs);

// Shows the materials scripts put on lot objects (Change Material): each changed object's
// materials, one per primitive of its mesh, with materials the lot didn't have added to its scene.
// Also brings in the models of objects scripts create.
class ObjectMaterials {
public:
    explicit ObjectMaterials(ts2::scene::Assets& assets) : assets_(assets), builder_(assets), simRigs_(assets), pictures_(assets) { builder_.setDrawShadows(true); }
    ObjectMaterials(const ObjectMaterials&) = delete;
    ObjectMaterials& operator=(const ObjectMaterials&) = delete;
    ~ObjectMaterials();

    // The scene mesh of a game model (e.g. "puddle_cres"), added with its materials on first use.
    // -1 when it has nothing to draw.
    int model(const std::string& name, ts2::scene::Scene& scene);
    // The same with the given materials on its groups, as a lot object keeps its own through a new model.
    int model(const std::string& name, const std::vector<ts2::scenegraph::MaterialOverride>& overrides, ts2::scene::Scene& scene);
    // The same with some of its joints moved from rest, as a saved object keeps them.
    int posedModel(const std::string& name, const std::vector<ts2::scenegraph::MaterialOverride>& overrides,
                   const std::vector<ts2::cobject::SavedJoint>& joints, ts2::scene::Scene& scene);
    int reflection(const std::string& texture, ts2::scene::Scene& scene) { return envCube(builder_.envCube(texture), scene); }
    // The season the objects wear (see SceneBuilder::setSeason), and names as it shows them.
    void setSeason(const ts2::scene::SeasonLook& season) { builder_.setSeason(season); }
    bool drawsNothing(const std::string& name) { return builder_.drawsNothing(name); }
    std::string seasonModel(const std::string& name, bool sheltered) { return builder_.seasonModel(name, sheltered); }
    std::string snowModel(const std::string& name, bool sheltered) { return builder_.snowModel(name, sheltered); }
    std::vector<ts2::scenegraph::MaterialOverride> seasonMaterials(std::vector<ts2::scenegraph::MaterialOverride> overrides, bool sheltered) {
        return builder_.seasonMaterials(std::move(overrides), sheltered);
    }
    // Where snow reaches while it lies, so that objects under a roof wear the season without it.
    void setSnowReach(std::optional<ts2::sim::SnowReach> reach) { snowReach_ = std::move(reach); }
    bool sheltered(const ts2::sim::SimObject& object) const { return snowReach_ && snowReach_->shelters(object); }
    // An object's mesh with the snow that lies on it, `mesh` itself when none does.
    int withSnow(const std::string& name, int mesh, bool sheltered, ts2::scene::Scene& scene);
    // The scene mesh of a lot object's model with the materials the lot put on it, skinned to the
    // model's joints. -1 when it has nothing to draw or follows no joint.
    int skinnedModel(const std::string& name, const std::vector<ts2::scenegraph::MaterialOverride>& overrides, ts2::scene::Scene& scene);
    // A Sim created during play put into the scene in what it wears (see buildSim), with its meshes and
    // materials. The actor's instances are the scene's new ones, or take the places in `reuse` first
    // (instances drawing nothing, left by removed Sims).
    ts2::scene::Actor sim(const ts2::scene::SimLook& look, const std::string& name, const ts2::scene::Transform& at, int level,
                          const std::string& animation, ts2::scene::Scene& scene, std::vector<std::size_t>& reuse);
    // For a Sim shown only in a picture or a window.
    ts2::scene::Actor pictureSim(const ts2::scene::SimLook& look, const std::string& name, const ts2::scene::Transform& at, int level,
                                 const std::string& animation, ts2::scene::Scene& scene, std::vector<std::size_t>& reuse);
    struct Freed {
        std::vector<std::size_t> meshes;
        std::vector<int> images, cubes;
    };
    // Empty what these brought into the scene and no instance draws any more, once it is a lot. The
    // renderer must have every changed instance first, and then frees what is returned.
    std::optional<Freed> freeUnusedPictures(ts2::scene::Scene& scene) { return freeUnused(pictures_, scene); }
    std::optional<Freed> freeUnusedOutfits(ts2::scene::Scene& scene);
    // A Sim's new outfit to make on the worker. `id` tells it from the Sim's other outfits asked for.
    // `characterFile` stays in use until the Sim is built. Empty for a Sim without one, whose parts are in
    // the object group `characterGroup`.
    struct OutfitJob {
        std::int16_t sim = 0;
        std::uint64_t id = 0;
        std::filesystem::path characterFile;
        std::optional<std::uint32_t> characterGroup;
        std::function<ts2::scene::SimLook()> look;
        std::string name;
        ts2::scene::Transform at;
        int level = 0;
    };
    // An outfit made and the Sim in it. No parts when the look has none or failed, with `error`
    // saying why.
    struct DressedSim {
        std::int16_t sim = 0;
        std::uint64_t id = 0;
        ts2::scene::SimLook look;
        ts2::scene::Actor actor;
        std::string error;
    };
    // Makes outfits on a worker thread. A newer one for the same Sim takes the place of one still waiting, and a Sim
    // being created (sim 0) goes first. `look` may read Assets, which threads share, and must hold copies of all else
    // it uses.
    void dressLater(OutfitJob job);
    // An outfit the worker has made, moved into the scene as sim() moves its parts. Empty while none
    // is ready.
    std::optional<DressedSim> takeDressed(ts2::scene::Scene& scene, std::vector<std::size_t>& reuse);
    // The rig of an object's model, at rest as the lot saved its joints. Empty when the model has none.
    std::shared_ptr<const ts2::scene::Rig> objectRig(const std::string& model, const std::vector<ts2::cobject::SavedJoint>& saved);
    // A model's morphs as its scene record lists their weights (see SceneBuilder::savedMorphNames),
    // read once per model.
    const std::vector<ts2::scenegraph::Mesh::Morph>& savedMorphNames(const std::string& model) {
        auto [found, added] = morphNames_.try_emplace(ts2::scene::lower(model));
        if (added) {
            found->second = builder_.savedMorphNames(model);
        }
        return found->second;
    }
    // The box a model's shapes take, as the game measures it (see SceneBuilder::modelBox).
    std::optional<std::pair<std::array<float, 3>, std::array<float, 3>>> modelBox(const std::string& name) { return builder_.modelBox(name); }
    // Where a named node of a model sits in it, once model() has added it. Null for none.
    const ts2::scene::Transform* bone(const std::string& model, const std::string& node) const { return builder_.bone(model, node); }

    // Names TV stations (see content::Broadcasts). A material name the game has no material for
    // but that names a station becomes the station's screen: a copy of the TV commercial material,
    // unlit, showing the station's own picture.
    void setStations(std::function<bool(const std::string& name)> isStation) { isStation_ = std::move(isStation); }
    // The scene image a station's screen shows, once a script has put the station on a TV.
    std::optional<int> stationImage(const std::string& name) const {
        const auto it = stationImages_.find(name);
        return it == stationImages_.end() ? std::nullopt : std::optional<int>{it->second};
    }
    // Looks for objects whose materials changed since the last update.
    void update(ts2::sim::World& world, ts2::scene::Scene& scene);
    // The next update sends the object's materials again if scripts changed them (its instance got
    // a new mesh).
    void showAgain(std::int16_t object) {
        if (object >= 0 && static_cast<std::size_t>(object) < versions_.size()) {
            versions_[static_cast<std::size_t>(object)] = 0;
        }
    }
    // For an instance the last update doesn't know. Called after it.
    void show(std::size_t instance, std::vector<int> materials) { changed_.emplace_back(instance, std::move(materials)); }
    // What the last update changed: scene instance and its materials (see Renderer::setMaterials).
    const std::vector<std::pair<std::size_t, std::vector<int>>>& changed() const { return changed_; }

    // Where `joint` (lower case) of model `model` sits at `nowMs` as the object's clip moves it, in model
    // space. Joints the clip doesn't move stay as last drawn (`held`, see ScenePose::held), else at rest.
    // Nullopt when no clip plays or the joint is missing. Clips name their own skeleton ("chairdining" for
    // every dining chair) but drive the playing model's joints. `bones` gets every named joint's pose by name hash.
    std::optional<ts2::scene::Transform> jointPose(const ts2::sim::SimObject& object, double nowMs,
                                                   ts2::scene::AnimationLibrary& animations, const std::string& model,
                                                   const std::string& joint,
                                                   std::vector<std::pair<std::uint32_t, ts2::scene::Transform>>* bones = nullptr,
                                                   const std::vector<ts2::scene::HeldJoint>* held = nullptr);
    // The scene's material of that name, added from the game's files on first use. -1 when the
    // game has no such material.
    int material(const std::string& name, ts2::scene::Scene& scene);
    // The material `object` shows now on the first part of its scene mesh, -1 for a mesh with no parts.
    int firstMaterial(const ts2::sim::SimObject& object, int mesh, const std::vector<ts2::scenegraph::MaterialOverride>& saved,
                      ts2::scene::Scene& scene);
    std::vector<int> materialsOf(const ts2::sim::SimObject& object, const ts2::scene::Mesh& mesh,
                                 const std::vector<ts2::scenegraph::MaterialOverride>& saved, ts2::scene::Scene& scene);

    // Reads the materials with `part` (lowercase) in their name again, after their file changed. Everything that
    // shows one shows the new one. Gives the changed ones, which the renderer has to be told of.
    std::vector<int> readAgain(const std::string& part, ts2::scene::Scene& scene);

private:
    std::optional<ts2::sim::SnowReach> snowReach_;
    std::map<int, int> snowed_;  // a scene mesh and the same under snow
    std::map<std::string, std::shared_ptr<const ts2::scene::Rig>> rigs_;  // by lower-case model name
    std::vector<ts2::scene::Transform> poseScratch_;

    int stationMaterial(const std::string& name, ts2::scene::Scene& scene);
    struct Brought {
        std::vector<int> meshes, materials, images, cubes;
        std::size_t bytes = 0;  // since the last freeUnused
    };
    // A builder whose contents move into the scene, with maps from its indexes to the scene's.
    struct Transfer {
        ts2::scene::SceneBuilder* builder;
        std::map<int, int>* images;
        std::map<int, int>* envCubes;
        std::map<int, int>* materials;
        std::map<int, int>* meshes;
        Brought* brought = nullptr;  // null for what stays as long as the lot
    };
    Transfer mainTransfer() { return {&builder_, &images_, &envCubes_, &builderMaterials_, &simMeshes_}; }
    // A builder for Sims whose parts can be freed before the lot is left.
    struct Workshop {
        explicit Workshop(ts2::scene::Assets& assets) : builder(std::make_unique<ts2::scene::SceneBuilder>(assets)), rigs(assets) {}
        std::unique_ptr<ts2::scene::SceneBuilder> builder;
        ts2::scene::RigLibrary rigs;
        std::map<int, int> images, envCubes, materials, meshes;
        Brought brought;
        Transfer transfer() { return {builder.get(), &images, &envCubes, &materials, &meshes, &brought}; }
    };
    std::optional<Freed> freeUnused(Workshop& shop, ts2::scene::Scene& scene);
    int image(Transfer& into, int builderImage, ts2::scene::Scene& scene);
    int envCube(Transfer& into, int builderCube, ts2::scene::Scene& scene);
    int builderMaterial(Transfer& into, int index, ts2::scene::Scene& scene);
    void moveSim(Transfer& into, std::size_t first, ts2::scene::Actor& actor, ts2::scene::Scene& scene, std::vector<std::size_t>& reuse);
    int image(int builderImage, ts2::scene::Scene& scene);
    int envCube(int builderCube, ts2::scene::Scene& scene);
    // The scene's copy of one of the builder's materials.
    int builderMaterial(int index, ts2::scene::Scene& scene);

    ts2::scene::Assets& assets_;
    ts2::scene::SceneBuilder builder_;
    std::unordered_map<std::string, std::vector<ts2::scenegraph::Mesh::Morph>> morphNames_;  // by lowercase model
    ts2::scene::RigLibrary simRigs_;
    Workshop pictures_;
    std::map<int, int> simMeshes_;                   // builder mesh -> scene mesh, for Sims
    std::vector<std::uint32_t> versions_;            // by object id, the materialVersion shown
    std::map<std::string, int> materials_;           // lower-case name -> scene material
    bool lotMaterialsKnown_ = false;                 // the lot's own materials are in materials_
    std::map<int, int> images_;                      // builder image -> scene image
    std::map<int, int> envCubes_;                    // builder cube -> scene cube
    std::map<int, int> builderMaterials_;            // builder material -> scene material
    std::map<std::string, int> models_;              // lower-case name -> scene mesh
    std::map<std::string, int> skinnedModels_;       // lower-case name and materials -> scene mesh
    std::vector<std::pair<std::size_t, std::vector<int>>> changed_;
    std::function<bool(const std::string&)> isStation_;
    // The outfit worker: its own builder and rigs, so the game's thread never waits on it.
    struct Dressed {
        std::int16_t sim = 0;
        std::uint64_t id = 0;
        std::size_t first = 0;  // its first instance in the worker's builder
        ts2::scene::SimLook look;
        ts2::scene::Actor actor;
        std::string error;
    };
    struct Dresser {
        explicit Dresser(ts2::scene::Assets& assets) : shop(assets) {}
        Workshop shop;
        std::mutex mutex;
        std::condition_variable wake;
        std::vector<OutfitJob> jobs;
        std::optional<Dressed> done;
        bool busy = false;
        bool stop = false;
        std::thread thread;
    };
    std::unique_ptr<Dresser> dresser_;
    void dressJobs();
    std::map<std::string, int> stationImages_;  // lower-case station name -> scene image
};

} // namespace app
