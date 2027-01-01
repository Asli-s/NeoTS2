#include "formats/effects_script.hpp"

#include "formats/effects_names.hpp"
#include "formats/effects_script_blocks.hpp"
#include "formats/hash.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>
#include <unordered_map>
#include <utility>
#include <variant>

namespace ts2::effects {

namespace {

using namespace script;
using Words = std::span<const std::string>;

// Limits that keep a broken file from taking all the memory. The game's own effects stay far below.
constexpr std::size_t kLargestScript = 8 * 1024 * 1024, kMostBlocks = 32768, kMostCopies = 4096, kMostParts = 1024;
constexpr std::size_t kDeepestBlocks = 16;
constexpr int kDeepestIncludes = 8, kMostIncludes = 256;

enum class Open : std::uint8_t { Particles, ParticlePath, MetaParticles, MetaPath, Decal, Sequence, Shake, Camera, Model, Screen, Water, Light, Effect, Select, Stages, States, Timeline };

template <class Block>
struct Pending {
    std::string name;
    Block block;
    std::size_t textBefore = 0;  // how much text was taken in when it was opened
};

// The orientation turned further about one of its own axes, by parts of a full turn.
void turn(std::array<float, 9>& m, std::size_t axis, float by) {
    const float angle = by * 2 * std::numbers::pi_v<float>, c = std::cos(angle), s = std::sin(angle);
    const std::size_t a = (axis + 1) % 3, b = (axis + 2) % 3;
    for (std::size_t row = 0; row < 9; row += 3) {
        const float x = m[row + a], y = m[row + b];
        m[row + a] = x * c + y * s;
        m[row + b] = y * c - x * s;
    }
}

std::uint32_t hexNumber(std::string_view word) {
    if (word.starts_with("0x") || word.starts_with("0X")) {
        word.remove_prefix(2);
    }
    std::uint32_t value = 0;
    std::from_chars(word.data(), word.data() + std::min<std::size_t>(word.size(), 8), value, 16);
    return value;
}

class Script {
public:
    Script(File& into, ScriptReport& report, const OpenScript& open) : file_(into), report_(report), open_(open) {}

    // Throws at the first line that can't be read, after noting where it is.
    void read(std::string_view text, const std::string& name) {
        if (text.size() > kLargestScript - read_) {
            throw LineError("the script is too large");
        }
        read_ += text.size();
        Comments comments;
        std::size_t number = 0;
        const std::size_t openBefore = stack_.size();
        for (std::size_t at = 0; at < text.size();) {
            const std::size_t end = std::min(text.find_first_of("\r\n", at), text.size());
            ++number;
            try {
                taken_ += end - at;
                Line line(comments.strip(text.substr(at, end - at)));
                if (!line.empty()) {
                    run(line);
                    line.checkAllUsed();
                }
            } catch (const LineError&) {
                note(name, number);
                throw;
            }
            at = end + 1;
            if (at < text.size() && (text[at] == '\r' || text[at] == '\n') && text[at] != text[end]) {
                ++at;
            }
        }
        if (stack_.size() != openBefore) {
            note(name, number);
            throw LineError("an end is missing");
        }
    }

private:
    void note(const std::string& name, std::size_t number) {
        if (report_.line == 0) {
            report_.file = name;
            report_.line = number;
        }
    }

    void run(Line& line) {
        for (std::size_t i = stack_.size(); i-- > 0;) {
            if (blockWord(stack_[i], line)) {
                return;
            }
        }
        topWord(line);
    }

    bool isOpen(Open kind) const { return std::find(stack_.begin(), stack_.end(), kind) != stack_.end(); }

    void push(Open kind) {
        if (isOpen(kind)) {
            throw LineError("this block is already open");
        }
        if (stack_.size() >= kDeepestBlocks) {
            throw LineError("too many blocks in each other");
        }
        stack_.push_back(kind);
    }

    bool blockWord(Open kind, Line& line) {
        switch (kind) {
        case Open::Particles:
            if (line.command() == "path") {
                path_ = openPath(particles_.block, line);
                push(Open::ParticlePath);
                return true;
            }
            return particleWord(particles_.block, line);
        case Open::MetaParticles:
            if (line.command() == "path") {
                path_ = openPath(meta_.block, line);
                push(Open::MetaPath);
                return true;
            }
            return metaParticleWord(meta_.block, line);
        case Open::ParticlePath:
        case Open::MetaPath:
            return pathWord(path_, line);
        case Open::Decal:
            return decalWord(decal_.block, line);
        case Open::Sequence:
            return sequenceWord(sequence_.block, line);
        case Open::Shake:
            return shakeWord(camera_.block, line);
        case Open::Camera:
            return cameraWord(camera_.block, line);
        case Open::Model:
            return modelWord(model_.block, line);
        case Open::Screen:
            return screenWord(screen_.block, line);
        case Open::Water:
            return waterWord(water_.block, line);
        case Open::Effect:
            return effectWord(line);
        case Open::Light:
        case Open::Select:
        case Open::Stages:
        case Open::States:
        case Open::Timeline:
            return false;
        }
        return false;
    }

    void topWord(Line& line) {
        const std::string& word = line.command();
        if (word == "end") {
            (void)line.values(0, 0);
            close();
        } else if (word == "effect") {
            openEffect(line);
        } else if (word == "particles") {
            begin(Open::Particles, particles_, BlockType::Particles, line, defaultParticles(), file_.particles);
        } else if (word == "metaParticles") {
            openMeta(line);
        } else if (word == "decal") {
            begin(Open::Decal, decal_, BlockType::Decal, line, defaultDecal(), file_.decals);
        } else if (word == "sequence") {
            begin(Open::Sequence, sequence_, BlockType::Sequence, line, SequenceBlock{}, file_.sequences);
            sequenceOptions(sequence_.block, line);
        } else if (word == "shake" || word == "camera") {
            if (isOpen(Open::Shake) || isOpen(Open::Camera)) {
                throw LineError("this block is already open");
            }
            CameraBlock start = defaultCamera();
            start.flags = word == "camera" ? CameraBlock::kMoves | CameraBlock::kOwnTurn : 0;
            begin(word == "camera" ? Open::Camera : Open::Shake, camera_, BlockType::Camera, line, std::move(start), file_.cameras);
        } else if (word == "model") {
            begin(Open::Model, model_, BlockType::Model, line, ModelBlock{}, file_.models);
        } else if (word == "screen") {
            begin(Open::Screen, screen_, BlockType::Screen, line, defaultScreen(), file_.screens);
        } else if (word == "water") {
            begin(Open::Water, water_, BlockType::Water, line, defaultWater(), file_.waters);
        } else if (word == "light") {
            light_ = blockNames(line, kLightType).first;
            push(Open::Light);
        } else if (word == "soundID") {
            const Words values = line.values(2, 2);
            soundIds_[lower(values[0])] = hexNumber(values[1]);
        } else if (word == "setPriority") {
            const Words values = line.values(2, 3);
            priorities_.try_emplace(values[0], Priority{static_cast<std::uint16_t>(whole(values[1])), values.size() > 2 ? values[2] : std::string()});
        } else if (word == "timeline") {
            static constexpr Choice kTimes[] = {{"realTime", 0}, {"gameTime", 1}};
            const bool game = choice(line.onlyValue(), kTimes) == 1;
            push(Open::Timeline);
            timeline_ = game ? VisualEffect::kGameTime : VisualEffect::kRealTime;
        } else if (word == "brushID") {
            // A number for a brush of brushEffect, which isn't done yet.
            (void)whole(line.values(2, 2)[1]);
        } else if (word == "version") {
            const std::int32_t version = whole(line.onlyValue());
            if (version < 1 || version > 22) {
                throw LineError("the script is for another version of the game");
            }
        } else if (word == "include" || word == "sinclude") {
            include(line.onlyValue(), word == "include");
        } else {
            throw LineError("the word \"" + word.substr(0, 60) + "\" isn't known here");
        }
    }

    void include(const std::string& name, bool needed) {
        if (includeDepth_ >= kDeepestIncludes || ++includes_ > kMostIncludes) {
            throw LineError("too many included files");
        }
        const std::size_t folder = current_.find_last_of("/\\");
        const std::string path = folder == std::string::npos ? name : current_.substr(0, folder + 1) + name;
        const auto text = open_ ? open_(path) : std::nullopt;
        if (!text) {
            if (needed) {
                throw LineError("the included file \"" + name + "\" isn't there");
            }
            return;
        }
        ++includeDepth_;
        const std::string before = std::exchange(current_, path);
        read(*text, path);
        current_ = before;
        --includeDepth_;
    }

    // A block's name and the place of the block it starts as a copy of, or -1 without one.
    std::pair<std::string, std::int32_t> blockNames(Line& line, std::size_t type) {
        const Words values = line.values(1, 3);
        std::int32_t base = -1;
        if (values.size() > 1) {
            if (values[1] != ":" || values.size() < 3) {
                throw LineError("a block's base needs \" : \" before its name");
            }
            base = find(type, values[2]);
            if (base < 0) {
                throw LineError("the script has no \"" + values[2] + "\" to start from");
            }
            if (++copies_ > kMostCopies) {
                throw LineError("too many blocks start from another");
            }
        }
        return {lower(values[0]), base};
    }

    // A copied block counts as the text it was made from, so copies of copies can't take all the memory.
    std::size_t textBefore(BlockType type, std::int32_t base) {
        const std::size_t before = taken_;
        if (base >= 0) {
            taken_ += text_[static_cast<std::size_t>(type) - 1].at(base);
        }
        if (taken_ > kLargestScript * 2) {
            throw LineError("too much is copied from other blocks");
        }
        return before;
    }

    template <class Block>
    void begin(Open kind, Pending<Block>& pending, BlockType type, Line& line, Block start, const std::vector<Block>& made) {
        auto [name, base] = blockNames(line, static_cast<std::size_t>(type));
        push(kind);
        pending = {std::move(name), base >= 0 ? made[static_cast<std::size_t>(base)] : std::move(start), textBefore(type, base)};
    }

    void openMeta(Line& line) {
        auto [name, base] = blockNames(line, static_cast<std::size_t>(BlockType::MetaParticles));
        push(Open::MetaParticles);
        meta_ = {std::move(name), {}, textBefore(BlockType::MetaParticles, base)};
        meta_.block.block = base >= 0 ? file_.metaParticles[static_cast<std::size_t>(base)] : defaultMetaParticles();
        if (!meta_.block.block.path.empty()) {
            meta_.block.tractorTime = meta_.block.block.path.back().time;
        }
    }

    // The place of the script's block of this name, or -1. The game's own blocks have no names.
    std::int32_t find(std::size_t type, std::string_view name) const {
        const auto it = blocks_[type - 1].find(lower(name));
        return it == blocks_[type - 1].end() ? -1 : it->second;
    }

    std::int32_t place(std::size_t type) {
        if (++made_ > kMostBlocks) {
            throw LineError("the script has too many blocks");
        }
        return static_cast<std::int32_t>(file_.blockCounts[type - 1]++);
    }

    // Keeps a finished block. One of a name already there takes its place, also in the effects that use it.
    template <class Block>
    void keep(BlockType type, Pending<Block>& pending, std::vector<Block>& made) {
        const auto t = static_cast<std::size_t>(type);
        if (const std::int32_t old = find(t, pending.name); old >= 0) {
            made[static_cast<std::size_t>(old)] = std::move(pending.block);
            text_[t - 1][old] = taken_ - pending.textBefore;
        } else {
            const std::int32_t at = append(type, std::move(pending.block), made);
            blocks_[t - 1][pending.name] = at;
            text_[t - 1][at] = taken_ - pending.textBefore;
        }
    }

    template <class Block>
    std::int32_t append(BlockType type, Block block, std::vector<Block>& made) {
        (void)place(static_cast<std::size_t>(type));
        made.push_back(std::move(block));
        return static_cast<std::int32_t>(made.size() - 1);
    }

    void close() {
        if (stack_.empty()) {
            throw LineError("an end without a block");
        }
        const Open kind = stack_.back();
        stack_.pop_back();
        switch (kind) {
        case Open::Particles:
            finish(particles_.block);
            keep(BlockType::Particles, particles_, file_.particles);
            break;
        case Open::MetaParticles: {
            finish(meta_.block);
            Pending<MetaParticleBlock> made{meta_.name, std::move(meta_.block.block), meta_.textBefore};
            keep(BlockType::MetaParticles, made, file_.metaParticles);
            break;
        }
        case Open::ParticlePath:
            closePath(particles_.block, path_);
            break;
        case Open::MetaPath:
            closePath(meta_.block, path_);
            break;
        case Open::Decal:
            keep(BlockType::Decal, decal_, file_.decals);
            break;
        case Open::Sequence:
            keep(BlockType::Sequence, sequence_, file_.sequences);
            break;
        case Open::Shake:
        case Open::Camera:
            keep(BlockType::Camera, camera_, file_.cameras);
            break;
        case Open::Model:
            keep(BlockType::Model, model_, file_.models);
            break;
        case Open::Screen:
            if (screen_.block.colours.empty()) {
                screen_.block.colours = {{1, 1, 1}};
            }
            keep(BlockType::Screen, screen_, file_.screens);
            break;
        case Open::Water:
            keep(BlockType::Water, water_, file_.waters);
            break;
        case Open::Light:
            if (find(kLightType, light_) < 0) {
                blocks_[kLightType - 1][light_] = place(kLightType);
            }
            break;
        case Open::Effect:
            keepEffect();
            break;
        case Open::Select:
            closeSelect();
            break;
        case Open::Timeline:
            timeline_ = 0;
            break;
        case Open::Stages:
        case Open::States:
            break;
        }
    }

    void openEffect(Line& line) {
        if (isOpen(Open::Effect)) {
            throw LineError("an effect inside an effect needs visualEffect");
        }
        using Effect = VisualEffect;
        effect_ = {lower(line.onlyValue()), {}};
        Effect& e = effect_.block;
        e.level = 1;
        e.flags = timeline_;
        groups_ = 0;
        Words v;
        if (line.has("priority", 1, 1, v)) {
            const std::int32_t level = whole(v[0]);
            if (level < 1 || level > 5) {
                throw LineError("-priority goes from 1 to 5");
            }
            e.level = static_cast<std::uint16_t>(level);
        }
        struct Flag {
            const char* name;
            std::uint32_t flags;
        };
        static constexpr Flag kFlags[] = {{"viewRelative", Effect::kViewRelative},
                                          {"cameraFacing", Effect::kViewRelative | Effect::kCameraFacing | Effect::kIgnoreOrientation},
                                          {"cameraAttached", Effect::kCameraAttached},
                                          {"noAutoStop", Effect::kNoAutoStop},
                                          {"hardStop", Effect::kHardStop},
                                          {"rigid", Effect::kRigid},
                                          {"noPropagate", Effect::kIgnoreParams},
                                          {"ignoreParams", Effect::kIgnoreParams},
                                          {"applyCursor", Effect::kApplyCursor},
                                          {"ignoreScale", Effect::kIgnoreScale},
                                          {"ignoreOrientation", Effect::kIgnoreOrientation},
                                          {"orientZPole", Effect::kOrientZPole},
                                          {"gameTime", Effect::kGameTime},
                                          {"realTime", Effect::kRealTime},
                                          {"detach", Effect::kDetach}};
        for (const Flag& flag : kFlags) {
            e.flags |= line.flag(flag.name) ? flag.flags : 0;
        }
        // The message and the size limits aren't used yet.
        if (line.has("notify", 1, 2, v)) {
            e.flags |= Effect::kNotifies;
        }
        if (line.has("clampScreenSize", 2, 2, v)) {
            (void)pair(v);
            e.flags |= Effect::kClampScreenSize | (line.flag("noSmoothClamp") ? Effect::kNoSmoothClamp : 0);
        }
        if (const auto it = priorities_.find(line.onlyValue()); it != priorities_.end()) {
            e.level = it->second.level;
            if (!it->second.name.empty()) {
                effect_.name = lower(it->second.name);
            }
        }
        push(Open::Effect);
    }

    bool effectWord(Line& line) {
        const std::string& word = line.command();
        struct Part {
            std::string_view word;
            BlockType type;
        };
        static constexpr Part kNamed[] = {{"particleEffect", BlockType::Particles}, {"metaParticleEffect", BlockType::MetaParticles},
                                          {"decalEffect", BlockType::Decal},        {"sequenceEffect", BlockType::Sequence},
                                          {"shakeEffect", BlockType::Camera},       {"screenEffect", BlockType::Screen},
                                          {"waterEffect", BlockType::Water}};
        const auto* named = std::find_if(std::begin(kNamed), std::end(kNamed), [&](const Part& p) { return p.word == word; });
        if (named != std::end(kNamed)) {
            addNamed(static_cast<std::size_t>(named->type), line);
        } else if (word == "visualEffect") {
            const std::string name = lower(line.onlyValue());
            if (!file_.names.contains(name)) {
                throw LineError("there is no effect \"" + name + "\" before this line");
            }
            Component c = part(0);
            c.name = name;
            addPart(std::move(c), line);
        } else if (word == "modelEffect" || word == "cameraEffect" || word == "lightEffect") {
            const std::size_t type = word == "modelEffect" ? static_cast<std::size_t>(BlockType::Model) : word == "cameraEffect" ? static_cast<std::size_t>(BlockType::Camera) : kLightType;
            if (!line.values(0, 1).empty()) {
                addNamed(type, line);
            } else if (word == "modelEffect") {
                addModel(line);
            } else if (word == "cameraEffect") {
                CameraBlock block = defaultCamera();
                cameraOptions(block, line);
                block.flags |= CameraBlock::kNoStop;
                addUnnamed(append(BlockType::Camera, std::move(block), file_.cameras), type, true, line);
            } else {
                addUnnamed(place(type), type, false, line);
            }
        } else if (word == "soundEffect") {
            addSound(line);
        } else if (word == "brushEffect") {
            addBrush(line);
        } else if (word == "select") {
            (void)line.values(0, 0);
            push(Open::Select);
            ++groups_;
        } else if (word == "particleSequence") {
            (void)line.values(0, 0);
            push(Open::Stages);
        } else if (word == "states") {
            (void)line.values(0, 0);
            push(Open::States);
        } else {
            return false;
        }
        return true;
    }

    Component part(std::size_t type) const {
        Component c;
        c.type = static_cast<std::uint8_t>(type);
        c.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        c.group = isOpen(Open::Select) ? groups_ : std::uint16_t{0};
        return c;
    }

    void addNamed(std::size_t type, Line& line) {
        Component c = part(type);
        c.name = line.onlyValue();
        c.index = find(type, c.name);
        if (c.index < 0) {
            throw LineError("the script has no block \"" + c.name + "\" before this line");
        }
        c.flags = (isOpen(Open::Stages) ? Component::kStage : 0) | (isOpen(Open::States) ? Component::kStateList : 0);
        addPart(std::move(c), line);
    }

    void addUnnamed(std::int32_t index, std::size_t type, bool ignoresLength, Line& line) {
        Component c = part(type);
        c.index = index;
        c.flags = ignoresLength ? Component::kIgnoreLength : 0;
        addPart(std::move(c), line);
    }

    void addModel(Line& line) {
        ModelBlock block;
        Words v;
        if (!line.has("name", 1, 1, v)) {
            throw LineError("modelEffect needs a block's name or -name");
        }
        block.model = v[0];
        if (line.has("size", 1, 1, v)) {
            block.size = number(v[0]);
        }
        if (line.has("color", 1, 1, v)) {
            block.colour = colour(v[0]);
        }
        if (line.has("alpha", 1, 1, v)) {
            block.alpha = number(v[0]);
        }
        addUnnamed(append(BlockType::Model, std::move(block), file_.models), static_cast<std::size_t>(BlockType::Model), false, line);
    }

    void addSound(Line& line) {
        (void)line.values(0, 0);
        SoundBlock block;
        Words v;
        if (!line.has("name", 1, 1, v)) {
            throw LineError("soundEffect needs -name");
        }
        const std::string name = lower(v[0]);
        const auto id = soundIds_.find(name);
        block.track = id != soundIds_.end() ? id->second : 0xFF000000u | hash::crc24(name);
        if (line.has("locationUpdateRate", 1, 1, v)) {
            const float rate = number(v[0]);
            block.moveEvery = rate > 0 ? 1 / rate : 0;
        }
        if (line.has("length", 1, 1, v)) {
            block.length = number(v[0]);
        }
        // Neither is kept, as for an effects package.
        if (line.has("volume", 1, 1, v)) {
            (void)number(v[0]);
        }
        (void)line.flag("virtualize");
        const bool endless = block.length == 0;
        addUnnamed(append(BlockType::Sound, block, file_.sounds), static_cast<std::size_t>(BlockType::Sound), endless, line);
    }

    // Brushes of an effect change the ground, which isn't done yet.
    void addBrush(Line& line) {
        (void)line.values(0, 0);
        Words v;
        if (!line.has("name", 1, 1, v)) {
            throw LineError("brushEffect needs -name");
        }
        for (const char* name : {"rate", "apply", "length", "zoom", "level"}) {
            if (line.has(name, 1, 1, v)) {
                (void)number(v[0]);
            }
        }
        for (const char* name : {"strength", "width"}) {
            if (line.has(name, 1, 2, v)) {
                (void)pair(v);
            }
        }
        addUnnamed(place(kBrushType), kBrushType, false, line);
    }

    // The turns add up in the order the game applies them, not in the line's.
    void addPart(Component c, Line& line) {
        Words v;
        if (line.has("offset", 1, 1, v)) {
            c.offset = vec3(v[0]);
        }
        constexpr std::size_t kX = 0, kY = 1, kZ = 2;
        const auto turnBy = [&](const char* name, std::size_t axis) {
            if (line.has(name, 1, 1, v)) {
                turn(c.orientation, axis, number(v[0]));
            }
        };
        turnBy("rotateZ", kZ);
        turnBy("rotateY", kY);
        turnBy("rotateX", kX);
        if (line.has("rotateXYZ", 3, 3, v)) {
            turn(c.orientation, kZ, number(v[2]));
            turn(c.orientation, kY, number(v[1]));
            turn(c.orientation, kX, number(v[0]));
        }
        if (line.has("rotateZXY", 3, 3, v)) {
            turn(c.orientation, kY, number(v[2]));
            turn(c.orientation, kX, number(v[1]));
            turn(c.orientation, kZ, number(v[0]));
        }
        if (line.has("scale", 1, 1, v)) {
            c.scale = number(v[0]);
        }
        const bool range = line.has("lodRange", 2, 2, v);
        if (range || line.has("lod", 1, 1, v)) {
            if (c.group != 0) {
                throw LineError("a part in a select can't have levels of detail");
            }
            c.lowestDetail = static_cast<std::uint8_t>(whole(v.front()));
            c.detailEnd = static_cast<std::uint8_t>(whole(v.back()));
        }
        const auto byDetail = [&](const char* name, std::array<float, 2>& value) {
            if (line.has(name, 1, 2, v)) {
                value = pair(v);
            }
        };
        byDetail("emitScale", c.rateByDetail);
        byDetail("sizeScale", c.sizeByDetail);
        byDetail("alphaScale", c.alphaByDetail);
        if (line.has("prob", 1, 1, v)) {
            if (c.group == 0) {
                throw LineError("-prob only works in a select");
            }
            constexpr float kMost = 65535;
            c.weight = static_cast<std::uint16_t>(static_cast<std::int64_t>(std::nearbyint(number(v[0], -kMost, kMost) * kMost)));
        }
        if (line.has("timeScale", 1, 1, v)) {
            c.timeScale = number(v[0]);
        }
        c.flags |= line.flag("ignoreLength") ? Component::kIgnoreLength : 0;
        c.flags &= line.flag("respectLength") ? ~Component::kIgnoreLength : ~0u;
        c.flags |= line.flag("ignoreParams") ? Component::kIgnoreParams : 0;
        while (line.has("flag", 2, 2, v)) {
            const std::int32_t bit = whole(v[0]);
            if (bit < 0 || bit > 31) {
                throw LineError("-flag goes from 0 to 31");
            }
            c.stateMask |= 1u << bit;
            c.state |= yes(v[1]) ? 1u << bit : 0;
        }
        if (effect_.block.components.size() >= kMostParts) {
            throw LineError("the effect has too many parts");
        }
        effect_.block.stateBits |= c.stateMask;
        effect_.block.components.push_back(std::move(c));
    }

    // Shares the chances out among the parts of the select without their own. Each part with its own counts as almost
    // nothing in that sum, as in the original, so together they can go over the whole.
    void closeSelect() {
        auto& parts = effect_.block.components;
        constexpr std::uint32_t kWhole = 0x10000;
        std::uint32_t given = 0, open = 0;
        for (const Component& c : parts) {
            if (c.group == groups_) {
                ++(c.weight != 0 ? given : open);
            }
        }
        // BUGFIX: the original changes the part before an empty select.
        if (given + open == 0) {
            return;
        }
        const std::uint32_t share = open > 0 ? (kWhole - given) / open : 0;
        for (Component& c : parts) {
            if (c.group == groups_ && c.weight == 0) {
                c.weight = static_cast<std::uint16_t>(share);
            }
        }
        parts.back().weight = static_cast<std::uint16_t>(parts.back().weight + kWhole - 1 - (given + share * open));
    }

    void keepEffect() {
        auto& records = file_.names[effect_.name];
        const auto same = std::find_if(records.begin(), records.end(), [&](std::uint32_t i) { return i < file_.effects.size() && file_.effects[i].level == effect_.block.level; });
        if (same != records.end()) {
            file_.effects[*same] = std::move(effect_.block);
        } else {
            if (++made_ > kMostBlocks) {
                throw LineError("the script has too many effects");
            }
            records.push_back(static_cast<std::uint32_t>(file_.effects.size()));
            file_.effects.push_back(std::move(effect_.block));
        }
        ++report_.effects;
    }

    static constexpr std::size_t kBrushType = 4, kLightType = 13;
    struct Priority {
        std::uint16_t level;
        std::string name;
    };

    File& file_;
    ScriptReport& report_;
    const OpenScript& open_;
    std::vector<Open> stack_;
    std::array<std::unordered_map<std::string, std::int32_t>, kBlockTypes> blocks_;
    std::array<std::unordered_map<std::int32_t, std::size_t>, kBlockTypes> text_;
    std::unordered_map<std::string, std::uint32_t> soundIds_;
    std::unordered_map<std::string, Priority> priorities_;
    std::uint32_t timeline_ = 0;
    Pending<ParticleBlock> particles_;
    Pending<MetaParticles> meta_;
    Pending<DecalBlock> decal_;
    Pending<SequenceBlock> sequence_;
    Pending<CameraBlock> camera_;
    Pending<ModelBlock> model_;
    Pending<ScreenBlock> screen_;
    Pending<WaterBlock> water_;
    Pending<VisualEffect> effect_;
    std::string light_;
    PathLines path_;
    std::uint16_t groups_ = 0;
    std::size_t read_ = 0, taken_ = 0, made_ = 0, copies_ = 0;
    std::string current_;  // the included file being read, empty for the first one
    int includeDepth_ = 0, includes_ = 0;
};

} // namespace

ScriptReport addScript(File& into, std::string_view text, const OpenScript& open) {
    ScriptReport report;
    try {
        Script(into, report, open).read(text, {});
    } catch (const LineError& ex) {
        report.error = ex.what();
    }
    return report;
}

} // namespace ts2::effects
