#include "game.hpp"

#include "scene/builder.hpp"

#include <algorithm>
#include <cmath>
#include <random>

namespace app {

namespace {

ts2::scene::EmitterPlace slotPlace(const ts2::scene::DecorationPose& pose, const ts2::scene::EffectSlot& slot) {
    const float c = std::cos(pose.turn), s = std::sin(pose.turn);
    ts2::scene::EmitterPlace place;
    place.rotation = {c, -s, 0, s, c, 0, 0, 0, 1};
    place.position = pose.at(slot.offset);
    return place;
}

} // namespace

void Game::playHoodDecorations() {
    playingDecorations_.assign(hood_.stats.effectDecorations.size(), {});
    for (std::size_t i = 0; i < playingDecorations_.size(); ++i) {
        const auto& decoration = hood_.stats.effectDecorations[i];
        auto& playing = playingDecorations_[i];
        playing.shown = true;
        if (decoration.instance && *decoration.instance < hood_.scene.instances.size()) {
            playing.at = hood_.scene.instances[*decoration.instance].transform;
        }
        startDecorationEffects(i);
    }
}

void Game::startDecorationEffects(std::size_t decoration) {
    const auto& played = hood_.stats.effectDecorations[decoration];
    auto& playing = playingDecorations_[decoration];
    playing.effects.clear();
    for (const auto& slot : played.slots) {
        auto effect = hoodEffectPlayer_->create(slot.effect);
        if (effect) {
            effect->place(slotPlace(played.pose, slot));
            effect->start(true);
        }
        playing.effects.push_back(std::move(effect));
    }
}

void Game::dropPlayingDecoration(std::size_t instance) {
    auto& all = hood_.stats.effectDecorations;
    const auto old = std::ranges::find(all, std::optional(instance), &ts2::scene::EffectDecoration::instance);
    if (old == all.end() || playingDecorations_.size() != all.size()) {
        return;
    }
    for (const auto& decal : old->decals) {
        hood_.scene.instances[decal.instance].hidden = true;
    }
    const auto at = old - all.begin();
    for (const auto& effect : playingDecorations_[static_cast<std::size_t>(at)].effects) {
        if (effect) {
            effect->stop(true);
        }
    }
    playingDecorations_.erase(playingDecorations_.begin() + at);
    all.erase(old);
}

void Game::addPlayingDecoration(std::size_t instance, const std::string& model) {
    auto& scene = hood_.scene;
    auto& all = hood_.stats.effectDecorations;
    if (!hoodEffectPlayer_ || !hood_.effects || !scene.terrain || !assets_.valid() || playingDecorations_.size() != all.size()) {
        return;
    }
    if (const auto old = std::ranges::find(all, std::optional(instance), &ts2::scene::EffectDecoration::instance); old != all.end()) {
        if (old->model == model) {
            return;
        }
        dropPlayingDecoration(instance);
    }
    ts2::scene::EffectDecoration added;
    added.model = model;
    added.pose = ts2::scene::DecorationPose::of(scene.instances[instance].transform);
    added.instance = instance;
    added.slots = ts2::scene::effectSlots(*assets_.get(), model);

    ts2::scene::EffectModels models;
    ts2::scene::SceneBuilder builder(*assets_.get());
    builder.setSeason(hood_.stats.season);
    std::mt19937 random{std::random_device{}()};
    const std::uint32_t state = neighborhoodEffectState(hood_.times.atNight, hood_.stats.weather);
    const std::size_t first = scene.instances.size();
    for (const auto& slot : added.slots) {
        const auto* file = hood_.effects->with(slot.effect);
        if (file == nullptr) {
            continue;
        }
        ts2::scene::addGroundDecals(builder, *scene.terrain, *file, slot.effect, slot.offset, added.pose, state, random, added.decals);
        if (!hood_.stats.effectModels.reserveCopies(scene, *file, slot.effect)) {
            models.reserve(builder, *file, slot.effect);
        }
    }
    const std::size_t appended = scene.instances.size();
    const int materials = static_cast<int>(scene.materials.size());
    std::vector<int> images(builder.scene().images.size(), -1);
    for (const auto& decal : added.decals) {
        const auto& material = builder.scene().materials[static_cast<std::size_t>(decal.material)];
        const auto same = std::ranges::find_if(scene.materials, [&](const ts2::scene::Material& m) {
            return m.takesTextureLight && m.unlit && m.name == material.name;
        });
        if (same != scene.materials.end() && material.image >= 0) {
            images[static_cast<std::size_t>(material.image)] = same->image;
        }
    }
    appendScene(scene, std::move(builder.scene()), ts2::scene::Transform{}, &images);
    hood_.stats.effectModels.append(models, appended);
    for (auto& decal : added.decals) {
        decal.instance += appended;
        decal.material += materials;
    }
    renderer_.addMaterials(scene);
    renderer_.addMeshes(scene);
    for (std::size_t i = first; i < scene.instances.size(); ++i) {
        renderer_.setInstance(scene, i);
    }
    all.push_back(std::move(added));
    playingDecorations_.emplace_back();
}

void Game::followEffectCubes() {
    for (const std::size_t cube : hood_.stats.effectCubes.follow(hood_.scene)) {
        renderer_.setPlace(cube, hood_.scene.instances[cube].transform);
        renderer_.setShapeColor(cube, hood_.scene.instances[cube].shapeColor);
        if (cube < decorating_.pickerInstances) {
            decorating_.picker.update(hood_.scene, cube);
        }
    }
    if (const bool open = hoodUi_.decorationsBinOpen(); open != effectCubesShown_) {
        effectCubesShown_ = open;
        showHoodInstances();
    }
}

void Game::followHoodDecorations() {
    auto& scene = hood_.scene;
    auto& all = hood_.stats.effectDecorations;
    if (hoodSceneInUse() || !scene.terrain || playingDecorations_.size() != all.size()) {
        return;
    }
    std::vector<std::size_t> laid;
    for (std::size_t i = 0; i < all.size(); ++i) {
        auto& decoration = all[i];
        auto& playing = playingDecorations_[i];
        if (!decoration.instance || *decoration.instance >= scene.instances.size()) {
            continue;
        }
        const auto& drawn = scene.instances[*decoration.instance];
        const bool shown = !drawn.hidden;
        if (shown == playing.shown && (!shown || drawn.transform.m == playing.at.m)) {
            continue;
        }
        const bool starts = shown && !playing.shown;
        playing.shown = shown;
        playing.at = drawn.transform;
        decoration.pose = ts2::scene::DecorationPose::of(drawn.transform);
        if (starts) {
            startDecorationEffects(i);
        }
        for (std::size_t slot = 0; slot < playing.effects.size(); ++slot) {
            if (auto& effect = playing.effects[slot]) {
                if (shown) {
                    effect->place(slotPlace(decoration.pose, decoration.slots[slot]));
                } else {
                    effect->stop(true);
                }
            }
        }
        if (!shown) {
            playing.effects.clear();
        }
        for (const auto& decal : decoration.decals) {
            auto& instance = scene.instances[decal.instance];
            auto mesh = shown ? ts2::scene::layDecal(*scene.terrain, decal, decoration.pose) : ts2::scene::Primitive{};
            instance.hidden = mesh.indices.empty();
            if (!instance.hidden) {
                const auto at = static_cast<std::size_t>(instance.mesh);
                scene.meshes[at].primitives = {std::move(mesh)};
                laid.push_back(at);
            }
        }
    }
    if (!laid.empty()) {
        renderer_.replaceMeshes(scene, laid);
    }
}

} // namespace app
