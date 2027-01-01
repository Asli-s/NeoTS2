#include "object_materials.hpp"
#include "formats/hash.hpp"
#include "scene/lot_parts.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <type_traits>

namespace app {

namespace {
constexpr std::string_view kStationBase = "tvscreenanimations_screen_simscommercial";

template <typename T>
std::size_t bytesOf(const std::vector<T>& v) {
    return v.size() * sizeof(T);
}

std::size_t bytesOf(const ts2::scene::Image& image) {
    std::size_t bytes = bytesOf(image.rgba);
    for (const auto* levels : {&image.smallerLevels, &image.blockLevels}) {
        for (const auto& level : *levels) {
            bytes += bytesOf(level);
        }
    }
    return bytes;
}

std::size_t bytesOf(const ts2::scene::Mesh& mesh) {
    std::size_t bytes = 0;
    for (const auto& p : mesh.primitives) {
        for (const auto* v : {&p.positions, &p.normals, &p.uvs, &p.tangents, &p.weights, &p.positionDeltas, &p.normalDeltas}) {
            bytes += bytesOf(*v);
        }
        bytes += bytesOf(p.indices);
    }
    return bytes;
}
}

void ObjectMaterials::update(ts2::sim::World& world, ts2::scene::Scene& scene) {
    changed_.clear();
    for (const auto& placed : scene.placedObjects) {
        if (placed.object > static_cast<std::uint32_t>(INT16_MAX) || placed.instance >= scene.instances.size()) {
            continue;
        }
        const auto id = static_cast<std::int16_t>(placed.object);
        const auto* object = world.find(id);
        if (placed.object >= versions_.size()) {
            versions_.resize(std::size_t{placed.object} + 1, 0);
        }
        if (object == nullptr || object->materialVersion == versions_[placed.object]) {
            continue;
        }
        versions_[placed.object] = object->materialVersion;
        const int mesh = scene.instances[placed.instance].mesh;
        // A laid rug is laid again in its new colour instead (see LotLife::relayRug).
        if (mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size() || scene.meshes[static_cast<std::size_t>(mesh)].name.ends_with(" rug")) {
            continue;
        }
        changed_.emplace_back(placed.instance, materialsOf(*object, scene.meshes[static_cast<std::size_t>(mesh)], placed.overrides, scene));
    }
}

int ObjectMaterials::firstMaterial(const ts2::sim::SimObject& object, int mesh, const std::vector<ts2::scenegraph::MaterialOverride>& saved,
                                   ts2::scene::Scene& scene) {
    if (mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size() || scene.meshes[static_cast<std::size_t>(mesh)].primitives.empty()) {
        return -1;
    }
    return materialsOf(object, scene.meshes[static_cast<std::size_t>(mesh)], saved, scene).front();
}

// The mesh's own materials, then each change in order on the primitives of its mesh group (all of
// them for the whole model). A Null material hides them, as it leaves groups out of a model.
std::vector<int> ObjectMaterials::materialsOf(const ts2::sim::SimObject& object, const ts2::scene::Mesh& mesh,
                                              const std::vector<ts2::scenegraph::MaterialOverride>& saved, ts2::scene::Scene& scene) {
    std::vector<int> out;
    out.reserve(mesh.primitives.size());
    for (const auto& p : mesh.primitives) {
        out.push_back(p.material);
    }
    for (const auto& change : object.materialChanges) {
        const std::string group = ts2::scene::lower(change.group);
        const int m = builder_.drawsNothing(change.material) ? ts2::scene::kHiddenMaterial
                                                               : material(builder_.seasonMaterial(ts2::scene::withSavedCutout(change.material, group, saved), sheltered(object)), scene);
        if (m == -1) {
            continue;
        }
        for (std::size_t i = 0; i < mesh.primitives.size(); ++i) {
            if (group.empty() || mesh.primitives[i].group == group) {
                out[i] = m;
            }
        }
    }
    for (const auto& hole : object.holes) {
        const std::string group = ts2::scene::lower(hole.group);
        const std::vector<ts2::scenegraph::MaterialOverride> mask{ts2::scenegraph::MaterialOverride{hole.material, group}};
        for (std::size_t i = 0; i < mesh.primitives.size(); ++i) {
            if (mesh.primitives[i].group != group || out[i] < 0 || static_cast<std::size_t>(out[i]) >= scene.materials.size()) {
                continue;
            }
            const std::string shown = scene.materials[static_cast<std::size_t>(out[i])].name;
            if (const int cut = material(ts2::scene::withSavedCutout(shown, group, mask), scene); cut >= 0) {
                out[i] = cut;
            }
        }
    }
    return out;
}

int ObjectMaterials::material(const std::string& name, ts2::scene::Scene& scene) {
    if (!lotMaterialsKnown_) {
        lotMaterialsKnown_ = true;
        for (std::size_t i = 0; i < scene.materials.size(); ++i) {
            materials_.try_emplace(ts2::scene::lower(scene.materials[i].name), static_cast<int>(i));
        }
    }
    const std::string key = ts2::scene::lower(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    int m = builderMaterial(builder_.material(name), scene);
    // A station is made from the base screen material, so that one is never a station itself.
    if (m < 0 && isStation_ && key != kStationBase && isStation_(key)) {
        m = stationMaterial(key, scene);
    }
    return materials_[key] = m;
}

std::vector<int> ObjectMaterials::readAgain(const std::string& part, ts2::scene::Scene& scene) {
    builder_.forgetMaterials(part);
    std::vector<int> changed;
    for (std::size_t i = 0, count = scene.materials.size(); i < count; ++i) {
        const std::string name = scene.materials[i].name;
        if (ts2::scene::lower(name).find(part) == std::string::npos) {
            continue;
        }
        if (const int fresh = builderMaterial(builder_.material(name), scene); fresh >= 0) {
            const ts2::scene::Material now = scene.materials[static_cast<std::size_t>(fresh)];
            scene.materials[i] = now;
            changed.push_back(static_cast<int>(i));
        }
    }
    return changed;
}

// The game copies tvscreenanimations_screen_simscommercial for a station, with lighting off and
// the station's movie as its base texture. Its picture starts black.
int ObjectMaterials::stationMaterial(const std::string& name, ts2::scene::Scene& scene) {
    constexpr std::uint32_t kStartSide = 128;
    const int base = material(std::string(kStationBase), scene);
    if (base < 0) {
        return -1;
    }
    ts2::scene::Material m = scene.materials[static_cast<std::size_t>(base)];
    m.name = name;
    m.unlit = true;
    m.takesTextureLight = false;
    m.tiles = 0;
    m.tileRows = 1;
    m.tileSpeed = 0;
    m.textureMotion.reset();
    std::vector<std::uint8_t> black(std::size_t{kStartSide} * kStartSide * 4, 0);
    for (std::size_t i = 3; i < black.size(); i += 4) {
        black[i] = 255;
    }
    m.image = static_cast<int>(scene.images.size());
    scene.images.push_back({kStartSide, kStartSide, std::move(black)});
    stationImages_[name] = m.image;
    scene.materials.push_back(std::move(m));
    return static_cast<int>(scene.materials.size() - 1);
}

int ObjectMaterials::builderMaterial(int index, ts2::scene::Scene& scene) {
    auto into = mainTransfer();
    return builderMaterial(into, index, scene);
}

int ObjectMaterials::builderMaterial(Transfer& into, int index, ts2::scene::Scene& scene) {
    if (index < 0 || static_cast<std::size_t>(index) >= into.builder->scene().materials.size()) {
        return -1;
    }
    if (const auto it = into.materials->find(index); it != into.materials->end()) {
        return it->second;
    }
    ts2::scene::Material m = into.builder->scene().materials[static_cast<std::size_t>(index)];
    m.eachImage([&](int& i) { i = image(into, i, scene); });
    m.envCube = envCube(into, m.envCube, scene);
    scene.materials.push_back(std::move(m));
    if (into.brought != nullptr) {
        into.brought->materials.push_back(static_cast<int>(scene.materials.size() - 1));
    }
    return (*into.materials)[index] = static_cast<int>(scene.materials.size() - 1);
}

int ObjectMaterials::model(const std::string& name, ts2::scene::Scene& scene) {
    const std::string key = ts2::scene::lower(name);
    if (const auto it = models_.find(key); it != models_.end()) {
        return it->second;
    }
    const int built = builder_.model(name, {});
    if (built < 0) {
        return models_[key] = -1;
    }
    // Moved out: models_ asks the builder for each model only once.
    ts2::scene::Mesh mesh = std::move(builder_.scene().meshes[static_cast<std::size_t>(built)]);
    for (auto& p : mesh.primitives) {
        p.material = builderMaterial(p.material, scene);
    }
    scene.meshes.push_back(std::move(mesh));
    return models_[key] = static_cast<int>(scene.meshes.size() - 1);
}

int ObjectMaterials::model(const std::string& name, const std::vector<ts2::scenegraph::MaterialOverride>& overrides,
                           ts2::scene::Scene& scene) {
    if (overrides.empty()) {
        return model(name, scene);
    }
    std::string key = ts2::scene::lower(name);
    for (const auto& o : overrides) {
        key += "|" + ts2::scene::lower(o.group) + "=" + ts2::scene::lower(o.material);
    }
    if (const auto it = models_.find(key); it != models_.end()) {
        return it->second;
    }
    const int built = builder_.model(name, overrides);
    if (built < 0) {
        return models_[key] = -1;
    }
    ts2::scene::Mesh mesh = builder_.scene().meshes[static_cast<std::size_t>(built)];
    for (auto& p : mesh.primitives) {
        p.material = builderMaterial(p.material, scene);
    }
    scene.meshes.push_back(std::move(mesh));
    return models_[key] = static_cast<int>(scene.meshes.size() - 1);
}

int ObjectMaterials::withSnow(const std::string& name, int mesh, bool sheltered, ts2::scene::Scene& scene) {
    const std::string over = builder_.snowModel(name, sheltered);
    const int snow = mesh < 0 || over.empty() ? -1 : model(over, scene);
    if (snow < 0) {
        return mesh;
    }
    if (const auto it = snowed_.find(mesh); it != snowed_.end()) {
        return it->second;
    }
    ts2::scene::Mesh both = scene.meshes[static_cast<std::size_t>(mesh)];
    const auto& layer = scene.meshes[static_cast<std::size_t>(snow)].primitives;
    if (!ts2::scene::addStillPrimitives(both, layer)) {
        return snowed_[mesh] = mesh;
    }
    scene.meshes.push_back(std::move(both));
    return snowed_[mesh] = static_cast<int>(scene.meshes.size() - 1);
}

int ObjectMaterials::posedModel(const std::string& name, const std::vector<ts2::scenegraph::MaterialOverride>& overrides,
                                const std::vector<ts2::cobject::SavedJoint>& joints, ts2::scene::Scene& scene) {
    std::string boneKey;
    const int built = builder_.savedPoseModel(name, overrides, joints, boneKey);
    std::string key = "posed|" + boneKey;
    for (const auto& o : overrides) {
        key += "|" + ts2::scene::lower(o.group) + "=" + ts2::scene::lower(o.material);
    }
    if (const auto it = models_.find(key); it != models_.end()) {
        return it->second;
    }
    if (built < 0) {
        return models_[key] = -1;
    }
    ts2::scene::Mesh mesh = builder_.scene().meshes[static_cast<std::size_t>(built)];
    for (auto& p : mesh.primitives) {
        p.material = builderMaterial(p.material, scene);
    }
    scene.meshes.push_back(std::move(mesh));
    return models_[key] = static_cast<int>(scene.meshes.size() - 1);
}

int ObjectMaterials::skinnedModel(const std::string& name, const std::vector<ts2::scenegraph::MaterialOverride>& overrides,
                                  ts2::scene::Scene& scene) {
    std::string key = ts2::scene::lower(name);
    for (const auto& o : overrides) {
        key += "|" + ts2::scene::lower(o.group) + "=" + ts2::scene::lower(o.material);
    }
    if (const auto it = skinnedModels_.find(key); it != skinnedModels_.end()) {
        return it->second;
    }
    const int built = builder_.skinnedModel(name, overrides);
    if (built < 0 || builder_.scene().meshes[static_cast<std::size_t>(built)].skin.empty()) {
        return skinnedModels_[key] = -1;
    }
    ts2::scene::Mesh mesh = builder_.scene().meshes[static_cast<std::size_t>(built)];
    for (auto& p : mesh.primitives) {
        p.material = builderMaterial(p.material, scene);
    }
    scene.meshes.push_back(std::move(mesh));
    return skinnedModels_[key] = static_cast<int>(scene.meshes.size() - 1);
}

ts2::scene::Actor ObjectMaterials::sim(const ts2::scene::SimLook& look, const std::string& name, const ts2::scene::Transform& at,
                                      int level, const std::string& animation, ts2::scene::Scene& scene,
                                      std::vector<std::size_t>& reuse) {
    const std::size_t first = builder_.scene().instances.size();
    std::vector<ts2::scene::Transform> world;
    ts2::scene::Actor actor = ts2::scene::buildSim(builder_, simRigs_, look, at, level, name, animation, world);
    auto into = mainTransfer();
    moveSim(into, first, actor, scene, reuse);
    return actor;
}

ts2::scene::Actor ObjectMaterials::pictureSim(const ts2::scene::SimLook& look, const std::string& name, const ts2::scene::Transform& at,
                                             int level, const std::string& animation, ts2::scene::Scene& scene,
                                             std::vector<std::size_t>& reuse) {
    const std::size_t first = pictures_.builder->scene().instances.size();
    std::vector<ts2::scene::Transform> world;
    ts2::scene::Actor actor = ts2::scene::buildSim(*pictures_.builder, pictures_.rigs, look, at, level, name, animation, world);
    auto into = pictures_.transfer();
    moveSim(into, first, actor, scene, reuse);
    return actor;
}

std::optional<ObjectMaterials::Freed> ObjectMaterials::freeUnusedOutfits(ts2::scene::Scene& scene) {
    if (!dresser_) {
        return std::nullopt;
    }
    const std::lock_guard lock(dresser_->mutex);
    return dresser_->busy || dresser_->done ? std::nullopt : freeUnused(dresser_->shop, scene);
}

std::optional<ObjectMaterials::Freed> ObjectMaterials::freeUnused(Workshop& shop, ts2::scene::Scene& scene) {
    // Below this the parts stay, since the next Sim often wears some of them.
    constexpr std::size_t kEnough = 128u << 20;
    if (shop.brought.bytes < kEnough) {
        return std::nullopt;
    }
    std::vector<bool> meshes(scene.meshes.size()), materials(scene.materials.size()), images(scene.images.size()), cubes(scene.envCubes.size());
    const auto mark = [](std::vector<bool>& used, int i) {
        if (i >= 0 && static_cast<std::size_t>(i) < used.size()) {
            used[static_cast<std::size_t>(i)] = true;
        }
    };
    for (const auto& instance : scene.instances) {
        mark(meshes, instance.mesh);
        mark(meshes, instance.shadowMesh);
    }
    for (const int i : shop.brought.meshes) {
        if (meshes[static_cast<std::size_t>(i)]) {
            for (const auto& p : scene.meshes[static_cast<std::size_t>(i)].primitives) {
                mark(materials, p.material);
            }
        }
    }
    for (const int i : shop.brought.materials) {
        if (materials[static_cast<std::size_t>(i)]) {
            const auto& m = scene.materials[static_cast<std::size_t>(i)];
            m.eachImage([&](const int& image) { mark(images, image); });
            mark(cubes, m.envCube);
        }
    }
    Freed freed;
    const auto empty = [](std::vector<int>& brought, const std::vector<bool>& used, auto& places, auto& out) {
        std::erase_if(brought, [&](int i) {
            if (used[static_cast<std::size_t>(i)]) {
                return false;
            }
            places[static_cast<std::size_t>(i)] = {};
            out.push_back(static_cast<typename std::remove_cvref_t<decltype(out)>::value_type>(i));
            return true;
        });
    };
    std::vector<int> freedMaterials;
    empty(shop.brought.meshes, meshes, scene.meshes, freed.meshes);
    empty(shop.brought.materials, materials, scene.materials, freedMaterials);
    empty(shop.brought.images, images, scene.images, freed.images);
    empty(shop.brought.cubes, cubes, scene.envCubes, freed.cubes);
    std::erase_if(materials_, [&](const auto& known) { return std::ranges::binary_search(freedMaterials, known.second); });
    shop.builder = std::make_unique<ts2::scene::SceneBuilder>(assets_);
    shop.images.clear();
    shop.envCubes.clear();
    shop.materials.clear();
    shop.meshes.clear();
    shop.brought.bytes = 0;
    return freed;
}

// Moves a Sim's instances from `first` on into the scene. Each mesh is copied in once and stays in
// the builder for the next Sim wearing it.
void ObjectMaterials::moveSim(Transfer& into, std::size_t first, ts2::scene::Actor& actor, ts2::scene::Scene& scene,
                              std::vector<std::size_t>& reuse) {
    auto& built = into.builder->scene();
    std::map<std::size_t, std::size_t> moved;
    for (std::size_t i = first; i < built.instances.size(); ++i) {
        ts2::scene::Instance instance = std::move(built.instances[i]);
        auto [mesh, added] = into.meshes->try_emplace(instance.mesh, -1);
        if (added) {
            ts2::scene::Mesh copy = built.meshes[static_cast<std::size_t>(instance.mesh)];
            for (auto& p : copy.primitives) {
                p.material = builderMaterial(into, p.material, scene);
            }
            scene.meshes.push_back(std::move(copy));
            mesh->second = static_cast<int>(scene.meshes.size() - 1);
            if (into.brought != nullptr) {
                into.brought->meshes.push_back(mesh->second);
                into.brought->bytes += bytesOf(scene.meshes.back());
            }
        }
        instance.mesh = mesh->second;
        if (!reuse.empty() && reuse.back() < scene.instances.size()) {
            moved[i] = reuse.back();
            reuse.pop_back();
            scene.instances[moved[i]] = std::move(instance);
        } else {
            moved[i] = scene.instances.size();
            scene.instances.push_back(std::move(instance));
        }
    }
    // Only the meshes stay in the builder, for the next Sim wearing them.
    built.instances.resize(first);
    for (auto& s : actor.skinned) {
        s.instance = moved.at(s.instance);
    }
}

ObjectMaterials::~ObjectMaterials() {
    if (dresser_) {
        {
            const std::lock_guard lock(dresser_->mutex);
            dresser_->stop = true;
        }
        dresser_->wake.notify_all();
        dresser_->thread.join();
    }
}

void ObjectMaterials::dressLater(OutfitJob job) {
    if (!dresser_) {
        dresser_ = std::make_unique<Dresser>(assets_);
        dresser_->thread = std::thread([this] { dressJobs(); });
    }
    {
        const std::lock_guard lock(dresser_->mutex);
        auto& jobs = dresser_->jobs;
        if (const auto waiting = std::ranges::find(jobs, job.sim, &OutfitJob::sim); waiting != jobs.end()) {
            std::swap(*waiting, job);
        } else {
            jobs.insert(job.sim == 0 ? jobs.begin() : jobs.end(), std::move(job));
        }
    }
    dresser_->wake.notify_all();
}

// The worker's loop: one outfit at a time, each waiting in `done` until the game's thread has moved
// its instances out of the worker's builder.
void ObjectMaterials::dressJobs() {
    Dresser& d = *dresser_;
    for (;;) {
        OutfitJob job;
        {
            std::unique_lock lock(d.mutex);
            d.wake.wait(lock, [&] { return d.stop || (!d.jobs.empty() && !d.done); });
            if (d.stop) {
                return;
            }
            job = std::move(d.jobs.front());
            d.jobs.erase(d.jobs.begin());
            d.busy = true;
        }
        Dressed out;
        out.sim = job.sim;
        out.id = job.id;
        out.first = d.shop.builder->scene().instances.size();
        try {
            std::optional<ts2::scene::Assets::CharacterInUse> inUse;
            if (!job.characterFile.empty()) {
                inUse.emplace(assets_, job.characterFile);
            } else if (job.characterGroup) {
                inUse.emplace(assets_, *job.characterGroup);
            }
            out.look = job.look();
            if (!out.look.parts.empty()) {
                std::vector<ts2::scene::Transform> world;
                out.actor = ts2::scene::buildSim(*d.shop.builder, d.shop.rigs, out.look, job.at, job.level, job.name, std::string(), world);
            }
        } catch (const std::exception& ex) {
            d.shop.builder->scene().instances.resize(out.first);
            out.actor = {};
            out.error = ex.what();
        }
        const std::lock_guard lock(d.mutex);
        d.done = std::move(out);
        d.busy = false;
    }
}

std::optional<ObjectMaterials::DressedSim> ObjectMaterials::takeDressed(ts2::scene::Scene& scene, std::vector<std::size_t>& reuse) {
    if (!dresser_) {
        return std::nullopt;
    }
    Dresser& d = *dresser_;
    std::optional<Dressed> done;
    {
        // The worker starts no outfit while one waits in `done`, so its builder is this thread's here.
        const std::lock_guard lock(d.mutex);
        if (!d.done) {
            return std::nullopt;
        }
        auto into = d.shop.transfer();
        moveSim(into, d.done->first, d.done->actor, scene, reuse);
        done = std::move(d.done);
        d.done.reset();
    }
    d.wake.notify_all();
    return DressedSim{done->sim, done->id, std::move(done->look), std::move(done->actor), std::move(done->error)};
}

std::shared_ptr<const ts2::scene::Rig> ObjectMaterials::objectRig(const std::string& model, const std::vector<ts2::cobject::SavedJoint>& saved) {
    auto [it, first] = rigs_.try_emplace(ts2::scene::lower(model));
    if (first) {
        it->second = std::make_shared<ts2::scene::Rig>(ts2::scene::loadRig(assets_, model));
    }
    if (saved.empty() || it->second->nodes.empty()) {
        return it->second;
    }
    auto rig = std::make_shared<ts2::scene::Rig>(*it->second);
    for (const auto& j : saved) {
        const int node = rig->find(ts2::scene::lower(j.name));
        if (node < 0 || !std::ranges::all_of(j.translation, [](float v) { return std::isfinite(v); }) ||
            !std::ranges::all_of(j.rotation, [](float v) { return std::isfinite(v); })) {
            continue;
        }
        rig->nodes[static_cast<std::size_t>(node)].translation = j.translation;
        rig->nodes[static_cast<std::size_t>(node)].rotation = j.rotation;
    }
    return rig;
}

// Images move into the scene: the builder only needs their place in its own list.
int ObjectMaterials::image(int builderImage, ts2::scene::Scene& scene) {
    auto into = mainTransfer();
    return image(into, builderImage, scene);
}

int ObjectMaterials::image(Transfer& into, int builderImage, ts2::scene::Scene& scene) {
    auto& images = into.builder->scene().images;
    if (builderImage < 0 || static_cast<std::size_t>(builderImage) >= images.size()) {
        return -1;
    }
    if (const auto it = into.images->find(builderImage); it != into.images->end()) {
        return it->second;
    }
    scene.images.push_back(std::move(images[static_cast<std::size_t>(builderImage)]));
    if (into.brought != nullptr) {
        into.brought->images.push_back(static_cast<int>(scene.images.size() - 1));
        into.brought->bytes += bytesOf(scene.images.back());
    }
    return (*into.images)[builderImage] = static_cast<int>(scene.images.size() - 1);
}

// Environment cubes move into the scene the same way.
int ObjectMaterials::envCube(int builderCube, ts2::scene::Scene& scene) {
    auto into = mainTransfer();
    return envCube(into, builderCube, scene);
}

int ObjectMaterials::envCube(Transfer& into, int builderCube, ts2::scene::Scene& scene) {
    auto& cubes = into.builder->scene().envCubes;
    if (builderCube < 0 || static_cast<std::size_t>(builderCube) >= cubes.size()) {
        return -1;
    }
    if (const auto it = into.envCubes->find(builderCube); it != into.envCubes->end()) {
        return it->second;
    }
    scene.envCubes.push_back(std::move(cubes[static_cast<std::size_t>(builderCube)]));
    if (into.brought != nullptr) {
        into.brought->cubes.push_back(static_cast<int>(scene.envCubes.size() - 1));
        for (const auto& face : scene.envCubes.back()) {
            into.brought->bytes += bytesOf(face);
        }
    }
    return (*into.envCubes)[builderCube] = static_cast<int>(scene.envCubes.size() - 1);
}

float clipMs(const ts2::sim::PlayingAnimation& playing, double length, double nowMs) {
    const double shown = std::min<double>(nowMs, playing.startMs + playing.lengthMs);
    double ms = std::max(0.0, (shown - playing.clipStartMs()) * playing.speed);
    if (length > 0) {
        const double wrapped = std::fmod(ms, length);
        ms = !playing.loops ? std::min(ms, length) : ms > 0 && wrapped == 0 ? length : wrapped;
    }
    return static_cast<float>(ms);
}

std::optional<ts2::scene::Transform> ObjectMaterials::jointPose(const ts2::sim::SimObject& object, double nowMs,
                                                                ts2::scene::AnimationLibrary& animations, const std::string& model,
                                                                const std::string& joint,
                                                                std::vector<std::pair<std::uint32_t, ts2::scene::Transform>>* bones,
                                                                const std::vector<ts2::scene::HeldJoint>* held) {
    if (!object.animation || object.isPerson()) {
        return std::nullopt;
    }
    const auto& playing = *object.animation;
    auto [it, first] = rigs_.try_emplace(ts2::scene::lower(model));
    if (first) {
        it->second = std::make_shared<ts2::scene::Rig>(ts2::scene::loadRig(assets_, model));
    }
    const int node = it->second->find(joint);
    const auto bound = node >= 0 ? animations.bound(it->second, playing.name, playing.flipped) : nullptr;
    if (!bound || !bound->animation) {
        return std::nullopt;
    }
    ts2::scene::poseRig(*it->second, bound.get(), clipMs(playing, bound->animation->duration, nowMs), poseScratch_, held);
    if (bones != nullptr) {
        bones->clear();
        for (std::size_t i = 0; i < it->second->nodes.size() && i < poseScratch_.size(); ++i) {
            if (!it->second->nodes[i].name.empty()) {
                bones->emplace_back(ts2::hash::crc32(it->second->nodes[i].name), poseScratch_[i]);
            }
        }
    }
    return poseScratch_[static_cast<std::size_t>(node)];
}

} // namespace app
