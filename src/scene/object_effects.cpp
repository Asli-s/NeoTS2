#include "scene/object_effects.hpp"

#include "scene/ground_decal.hpp"
#include "scene/lot_parts.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::scene {

ObjectEffects::Record* ObjectEffects::find(std::int16_t object, const Key& key) {
    const auto records = objects_.find(object);
    if (records == objects_.end()) {
        return nullptr;
    }
    const auto record = records->second.find(key);
    return record == records->second.end() ? nullptr : &record->second;
}

void ObjectEffects::start(std::int16_t object, const std::string& name, const std::string& bone, int number, Kind kind, bool keep, bool hard, const PlaceOf& placeOf) {
    Key key{name, bone, number};
    Record* record = find(object, key);
    if (!record) {
        const Where where = placeOf(object, bone);
        if (where.state == Where::State::NoBone || where.state == Where::State::Gone) {
            return;
        }
        auto effect = player_.create(name);
        if (!effect) {
            return;
        }
        if (where.state == Where::State::Here) {
            effect->place(where.place);
        }
        effect->setHidden(where.hidden || where.state != Where::State::Here);
        record = &(objects_[object][std::move(key)] = Record{std::move(effect), kind, keep, static_cast<std::uint8_t>(keep ? 1 : 0)});
    }
    record->effect->start(hard);
}

void ObjectEffects::setPicture(std::int16_t object, const std::string& name, const std::string& bone, int number, const std::string& picture, int firstFrame) {
    if (Record* record = find(object, Key{name, bone, number})) {
        record->effect->setPicture(picture);
        record->effect->setFirstFrame(firstFrame);
    }
}

// What is playing outranks anything a script can ask for.
static constexpr int kPlayingPriority = 100000;

bool ObjectEffects::startInTurn(std::int16_t object, Queued& queued, const PlaceOf& placeOf) {
    const auto& [name, bone, number] = queued.key;
    start(object, name, bone, number, QueuedPrimitive, queued.keep, queued.hard, placeOf);
    Record* record = find(object, queued.key);
    if (record == nullptr) {
        return false;
    }
    if (!queued.picture.empty()) {
        setPicture(object, name, bone, number, queued.picture, queued.firstFrame);
    }
    queued.effect = record->effect;
    queued.priority = kPlayingPriority;
    return true;
}

void ObjectEffects::startQueued(std::int16_t object, const std::string& name, const std::string& bone, int number, bool keep, bool hard, int priority, std::uint64_t expires,
                                const std::string& picture, int firstFrame, const PlaceOf& placeOf) {
    auto& queue = queues_[object];
    Queued queued{Key{name, bone, number}, keep, hard, priority, expires, picture, firstFrame, nullptr};
    if (queue.empty() && !startInTurn(object, queued, placeOf)) {
        queues_.erase(object);
        return;
    }
    queue.push_back(std::move(queued));
    std::push_heap(queue.begin(), queue.end());
}

void ObjectEffects::advanceQueues(std::uint64_t now, const PlaceOf& placeOf) {
    for (auto it = queues_.begin(); it != queues_.end();) {
        auto& queue = it->second;
        const auto takeFront = [&queue] {
            std::pop_heap(queue.begin(), queue.end());
            Queued front = std::move(queue.back());
            queue.pop_back();
            return front;
        };
        if (!queue.empty() && (!queue.front().effect || !queue.front().effect->running())) {
            takeFront();
            while (!queue.empty()) {
                Queued next = takeFront();
                if (now <= next.expires && startInTurn(it->first, next, placeOf)) {
                    queue.push_back(std::move(next));
                    std::push_heap(queue.begin(), queue.end());
                    break;
                }
            }
        }
        it = queue.empty() ? queues_.erase(it) : std::next(it);
    }
}

void ObjectEffects::clearQueue(std::int16_t object) { queues_.erase(object); }

void ObjectEffects::startOnce(std::int16_t object, const std::string& name, const std::string& bone, const PlaceOf& placeOf) {
    const Where where = placeOf(object, bone);
    if (where.state != Where::State::Here) {
        return;
    }
    if (const auto effect = player_.create(name)) {
        effect->place(where.place);
        effect->setHidden(where.hidden);
        effect->start(false);
    }
}

void ObjectEffects::stop(std::int16_t object, const std::string& name, const std::string& bone, int number, bool hard) {
    const Key key{name, bone, number};
    if (Record* record = find(object, key)) {
        record->effect->stop(hard);
        if (hard) {
            objects_[object].erase(key);
        }
    }
}

void ObjectEffects::stopAll(std::int16_t object, Kind kind, bool hard) {
    const auto records = objects_.find(object);
    if (records == objects_.end()) {
        return;
    }
    std::erase_if(records->second, [&](auto& entry) {
        Record& record = entry.second;
        if (record.keep || !record.effect->running() || (kind != AnyKind && record.kind != kind)) {
            return false;
        }
        record.effect->stop(hard);
        return hard;
    });
}

void ObjectEffects::setState(std::int16_t object, int state) {
    const auto records = objects_.find(object);
    if (records == objects_.end()) {
        return;
    }
    for (const auto& [key, record] : records->second) {
        record.effect->setState(state);
    }
}

void ObjectEffects::follow(const PlaceOf& placeOf) {
    for (auto objectIt = objects_.begin(); objectIt != objects_.end();) {
        auto& records = objectIt->second;
        for (auto it = records.begin(); it != records.end();) {
            const PlayingEffect& effect = *it->second.effect;
            // The game keeps a finished effect's record until the next save. Starting it again then makes it anew.
            if (!effect.running()) {
                it = records.erase(it);
                continue;
            }
            const Where where = placeOf(objectIt->first, std::get<1>(it->first));
            if (where.state == Where::State::Gone || where.state == Where::State::NoBone) {
                it->second.effect->stop(true);
                it = records.erase(it);
                continue;
            }
            const bool here = where.state == Where::State::Here;
            it->second.effect->setHidden(where.hidden || !here);
            if (here && !where.hidden) {
                it->second.effect->place(where.place);
            }
            ++it;
        }
        objectIt = records.empty() ? objects_.erase(objectIt) : std::next(objectIt);
    }
}

std::vector<ObjectEffects::Saved> ObjectEffects::saved(std::int16_t object) const {
    std::vector<Saved> out;
    const auto records = objects_.find(object);
    if (records == objects_.end()) {
        return out;
    }
    for (const auto& [key, record] : records->second) {
        if (record.effect && record.effect->running() && !record.effect->stopping()) {
            out.push_back({std::get<0>(key), std::get<1>(key), std::get<2>(key), record.kind, record.keepByte});
        }
    }
    return out;
}

void ObjectEffects::restore(std::int16_t object, const Saved& effect, const PlaceOf& placeOf) {
    start(object, effect.name, effect.bone, effect.number, effect.kind, effect.keep != 0, true, placeOf);
    if (Record* record = find(object, Key{effect.name, effect.bone, effect.number})) {
        record->keepByte = effect.keep;
    }
}

std::size_t ObjectEffects::recordCount() const {
    std::size_t n = 0;
    for (const auto& [object, records] : objects_) {
        n += records.size();
    }
    return n;
}

std::optional<SpriteMaterial> spriteMaterial(SceneBuilder& builder, const std::string& name, const std::function<int(Image)>& keep) {
    const int index = builder.material(name);
    if (index < 0) {
        return std::nullopt;
    }
    const Material& m = builder.scene().materials[static_cast<std::size_t>(index)];
    if (m.image < 0 || builder.scene().images[static_cast<std::size_t>(m.image)].width == 0) {
        return std::nullopt;
    }
    Image image = builder.scene().images[static_cast<std::size_t>(m.image)];
    if (const bool ownColour = m.textureUse == Material::TextureUse::AlphaOnly; ownColour || m.alphaReplicate) {
        for (std::size_t i = 0; i + 3 < image.rgba.size(); i += 4) {
            image.rgba[i] = image.rgba[i + 1] = image.rgba[i + 2] = ownColour ? std::uint8_t{255} : image.rgba[i + 3];
        }
        image.blockLevels.clear();
        image.blockFormat = 0;
        image.smallerLevels.clear();
    }
    SpriteMaterial out{-1, m.color, m.alpha == AlphaMode::Add, m.layer};
    out.image = keep(std::move(image));
    return out;
}

void appendEffectSprites(const EffectPlayer& player, const ParticleView& view, const std::function<int(const std::string&)>& imageOf,
                         const SpriteMaterialOf& materialOf, std::vector<ParticleVertex>& vertices, std::vector<render::ParticleBatch>& batches) {
    using Block = effects::ParticleBlock;
    player.forEachParticleSystem([&](const Block& block, const ParticleEmitter& emitter, const EmitterPlace& parent) {
        if (emitter.particles().empty() || (block.flags & Block::kModel)) {
            return;
        }
        if (block.flags & Block::kMaterial) {
            const auto material = materialOf ? materialOf(emitter.texture()) : std::nullopt;
            if (!material) {
                return;
            }
            render::ParticleBatch batch;
            batch.image = material->image;
            batch.draw = material->added ? Block::Additive : Block::Decal;
            batch.layer = material->layer;
            batch.firstVertex = static_cast<std::uint32_t>(vertices.size());
            appendParticleQuads(block, emitter, parent, view, vertices, true);
            for (std::size_t i = batch.firstVertex; i < vertices.size(); ++i) {
                for (std::size_t c = 0; c < 4; ++c) {
                    vertices[i].colour[c] = static_cast<std::uint8_t>(std::lround(std::clamp(material->color[c], 0.0f, 1.0f) * 255));
                }
            }
            batch.vertices = static_cast<std::uint32_t>(vertices.size()) - batch.firstVertex;
            batches.push_back(batch);
            return;
        }
        const int image = imageOf(emitter.texture());
        if (image < 0) {
            return;
        }
        render::ParticleBatch batch;
        batch.image = image;
        batch.draw = block.blend;
        batch.layer = particleDrawLayer(block);
        batch.firstVertex = static_cast<std::uint32_t>(vertices.size());
        appendParticleQuads(block, emitter, parent, view, vertices);
        batch.vertices = static_cast<std::uint32_t>(vertices.size()) - batch.firstVertex;
        batches.push_back(batch);
    });
    std::stable_sort(batches.begin(), batches.end(), [](const render::ParticleBatch& a, const render::ParticleBatch& b) { return a.layer < b.layer; });
}

void appendGroundDecals(const EffectPlayer& player, const Scene& lot, const std::function<int(const std::string&)>& imageOf, std::vector<ParticleVertex>& vertices,
                        std::vector<render::ParticleBatch>& batches) {
    const LotGround* ground = lot.lotGround.get();
    if (ground == nullptr || ground->grid < 0 || static_cast<std::size_t>(ground->grid) >= lot.meshes.size() || ground->steps == 0 || ground->columns < 2 ||
        ground->rows < 2) {
        return;
    }
    // The tile grid's points lie on the ground, which itself is drawn slightly lower.
    const auto& mesh = lot.meshes[static_cast<std::size_t>(ground->grid)];
    const auto instance = std::find_if(lot.instances.begin(), lot.instances.end(), [&](const Instance& i) { return i.mesh == ground->grid; });
    if (mesh.primitives.empty() || instance == lot.instances.end() ||
        mesh.primitives.front().positions.size() < static_cast<std::size_t>(ground->columns) * ground->rows * 3) {
        return;
    }
    const auto& points = mesh.primitives.front().positions;
    const Transform toLot = instance->transform.rigidInverse();
    player.forEachDecal([&](const effects::DecalBlock& block, const EmitterPlace& where, float width, const std::array<float, 4>& colour) {
        if (!(width >= kMinGroundDecalWidth) || width > kMaxGroundDecalWidth) {
            return;
        }
        const int image = imageOf(block.texture);
        if (image < 0 || static_cast<std::size_t>(image) >= lot.images.size() || lot.images[static_cast<std::size_t>(image)].width == 0) {
            return;
        }
        const Image& picture = lot.images[static_cast<std::size_t>(image)];
        const float depth = width * (block.aspect.values.empty() ? 1.0f : block.aspect.values.front()) * static_cast<float>(picture.height) /
                            static_cast<float>(picture.width);
        if (!(depth >= kMinGroundDecalWidth) || depth > kMaxGroundDecalWidth) {
            return;
        }
        float centre[3] = {where.position[0], where.position[1], where.position[2]};
        toLot.apply(centre, true);
        constexpr float kFullTurn = 6.28318530717958647692f;
        const float turn = std::atan2(where.rotation[3], where.rotation[0]) + (block.rotation.values.empty() ? 0.0f : block.rotation.values.front()) * kFullTurn;
        float right[3] = {std::cos(turn), std::sin(turn), 0};
        toLot.apply(right, false);
        const float reach = std::hypot(width, depth) / 2;
        if (!std::isfinite(centre[0]) || !std::isfinite(centre[1]) || !std::isfinite(right[0]) || !std::isfinite(right[1])) {
            return;
        }
        // The cells the square may reach, held within the ground.
        const auto cell = [&](float at, std::uint32_t count) {
            return static_cast<std::uint32_t>(std::clamp(std::floor(at * static_cast<float>(ground->steps)), 0.0f, static_cast<float>(count - 1)));
        };
        const std::uint32_t i0 = cell(centre[0] - reach, ground->columns), i1 = cell(centre[0] + reach, ground->columns);
        const std::uint32_t j0 = cell(centre[1] - reach, ground->rows), j1 = cell(centre[1] + reach, ground->rows);
        const auto channel = [](float v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
        const std::array<std::uint8_t, 4> tint{channel(colour[0]), channel(colour[1]), channel(colour[2]), channel(colour[3])};
        render::ParticleBatch batch;
        batch.image = image;
        batch.draw = static_cast<std::uint8_t>(block.draw == effects::DecalBlock::Draw::Behind ? effects::ParticleBlock::Draw::DecalInvertDepth
                                                                                              : effects::ParticleBlock::Draw::Decal);
        batch.layer = 2;  // the layer of the game's overlay materials
        batch.firstVertex = static_cast<std::uint32_t>(vertices.size());
        const auto corner = [&](std::uint32_t i, std::uint32_t j) {
            const float* p = &points[(static_cast<std::size_t>(i) * ground->rows + j) * 3];
            const float dx = p[0] - centre[0], dy = p[1] - centre[1];
            float at[3] = {p[0], p[1], p[2]};
            instance->transform.apply(at, true);
            return ParticleVertex{{at[0], at[1], at[2]}, {(dx * right[0] + dy * right[1]) / width + 0.5f, (dy * right[0] - dx * right[1]) / depth + 0.5f}, tint};
        };
        for (std::uint32_t i = i0; i <= i1 && i + 1 < ground->columns; ++i) {
            for (std::uint32_t j = j0; j <= j1 && j + 1 < ground->rows; ++j) {
                const std::array<ParticleVertex, 4> c{corner(i, j), corner(i + 1, j), corner(i + 1, j + 1), corner(i, j + 1)};
                // A cell wholly past one side of the square shows only the texture's clear edge.
                const auto past = [&](std::size_t axis) {
                    return std::all_of(c.begin(), c.end(), [&](const ParticleVertex& v) { return v.uv[axis] <= 0; }) ||
                           std::all_of(c.begin(), c.end(), [&](const ParticleVertex& v) { return v.uv[axis] >= 1; });
                };
                if (past(0) || past(1)) {
                    continue;
                }
                vertices.insert(vertices.end(), {c[0], c[1], c[2], c[0], c[2], c[3]});
            }
        }
        batch.vertices = static_cast<std::uint32_t>(vertices.size()) - batch.firstVertex;
        if (batch.vertices != 0) {
            batches.push_back(batch);
        }
    });
    std::stable_sort(batches.begin(), batches.end(), [](const render::ParticleBatch& a, const render::ParticleBatch& b) { return a.layer < b.layer; });
}

} // namespace ts2::scene
