#include "formats/effects_script_blocks.hpp"

#include <algorithm>

namespace ts2::effects::script {

namespace {

using Words = std::span<const std::string>;

constexpr std::size_t kMostColours = 256, kMostItems = 1024;

bool coloursWord(std::vector<Vec3>& colours, Line& line) {
    const std::string& word = line.command();
    const bool whole = word == "color255" || word == "colour255";
    if (!whole && word != "color" && word != "colour") {
        return false;
    }
    const Words values = line.values(1, kMostColours);
    colours.clear();
    for (const std::string& value : values) {
        Vec3 c = colour(value);
        for (float& part : c) {
            part *= whole ? 1.0f / 255 : 1;
        }
        colours.push_back(c);
    }
    return true;
}

void vary(float& value, Line& line) {
    if (const Words v = line.option("vary", 1, 1); !v.empty()) {
        value = number(v[0], 0, 1);
    }
}

} // namespace

DecalBlock defaultDecal() {
    DecalBlock b;
    b.life = 5;
    b.size = b.alpha = b.aspect = constant(1);
    b.rotation = constant(0);
    b.colours = {{1, 1, 1}};
    return b;
}

bool decalWord(DecalBlock& block, Line& line) {
    using Block = DecalBlock;
    const std::string& word = line.command();
    if (coloursWord(block.colours, line)) {
    } else if (word == "alpha" || word == "alpha255") {
        block.alpha = curve(line);
        if (word == "alpha255") {
            scale(block.alpha, 1.0f / 255);
        }
        vary(block.alphaVary, line);
    } else if (word == "size") {
        block.size = curve(line);
        vary(block.sizeVary, line);
        block.flags |= line.flag("terrainScale") ? Block::kTerrainSized : 0;
    } else if (word == "rotate") {
        block.rotation = curve(line);
        vary(block.rotationVary, line);
    } else if (word == "aspect") {
        block.aspect = curve(line);
    } else if (word == "life") {
        if (const Words values = line.values(0, kAnyNumber); !values.empty()) {
            block.life = number(values[0]);
        }
        if (line.flag("static")) {
            block.flags |= Block::kStatic;
            block.lifeMode = Block::Life::Loops;
        }
        if (line.flag("loop")) {
            block.lifeMode = Block::Life::Loops;
        }
        if (line.flag("single")) {
            block.lifeMode = Block::Life::Once;
        }
        if (line.flag("sustain")) {
            block.lifeMode = Block::Life::Holds;
        }
    } else if (word == "texture") {
        // A base's texture can't be replaced.
        const std::size_t names = block.texture.empty() ? 1 : 0;
        if (const Words name = line.values(names, names); !name.empty()) {
            block.texture = name[0];
        }
        Words v;
        if (line.has("draw", 1, 1, v)) {
            static constexpr Choice kDraws[] = {{"decal", 0}, {"additive", 1}, {"modulate", 2}, {"decalInvertDepth", 3}, {"decalNoOverlap", 4}};
            block.draw = static_cast<Block::Draw>(choice(v[0], kDraws));
        }
        block.flags |= line.flag("water") ? Block::kOnWater : 0;
        // No use of these two in the game is known.
        (void)line.flag("light");
        (void)line.flag("ring");
        if (line.has("repeat", 1, 1, v)) {
            block.repeat = number(v[0]);
            block.flags |= Block::kRepeats;
        }
        if (line.has("offset", 1, 1, v)) {
            block.textureOffset = vec2(v[0]);
        }
    } else {
        return false;
    }
    return true;
}

void sequenceOptions(SequenceBlock& block, Line& line) {
    using Block = SequenceBlock;
    const auto set = [&](const char* name, std::uint32_t flag) { block.flags |= line.flag(name) ? flag : 0; };
    set("loop", Block::kLoops);
    set("hardStart", Block::kStartsPrewarmed);
    set("noOverlap", Block::kLetFinish);
    set("hardStop", Block::kLetFinish);
    set("noStop", Block::kKeepPlaying);
    set("overlap", Block::kKeepPlaying);
}

bool sequenceWord(SequenceBlock& block, Line& line) {
    const std::string& word = line.command();
    SequenceBlock::Item item;
    if (word == "play") {
        const Words values = line.values(1, 3);
        item.effect = values[0];
        item.range = values.size() > 1 ? pair(values.subspan(1)) : std::array<float, 2>{-1, -1};
    } else if (word == "wait") {
        item.range = pair(line.values(1, 2));
    } else {
        return false;
    }
    if (block.items.size() >= kMostItems) {
        throw LineError("the sequence is too long");
    }
    block.items.push_back(std::move(item));
    return true;
}

CameraBlock defaultCamera() {
    CameraBlock b;
    b.curves.fill(constant(0));
    return b;
}

bool shakeWord(CameraBlock& block, Line& line) {
    const std::string& word = line.command();
    if (word == "length") {
        block.length = number(line.onlyValue());
        // No use of the fade in the game is known.
        if (const Words v = line.option("fade", 1, 1); !v.empty()) {
            (void)number(v[0]);
        }
    } else if (word == "amplitude") {
        block.curves[0] = curve(line);
    } else if (word == "frequency") {
        block.curves[1] = curve(line);
    } else if (word == "shakeAspect") {
        block.shakeAspect = number(line.onlyValue());
    } else if (word == "table") {
        static constexpr Choice kTables[] = {{"random", 0}, {"sineY", 1}};
        block.shake = static_cast<CameraBlock::Shake>(choice(line.onlyValue(), kTables));
    } else {
        return false;
    }
    return true;
}

void cameraOptions(CameraBlock& block, Line& line) {
    using Block = CameraBlock;
    const auto set = [&](const char* name, std::uint32_t flags) { block.flags |= line.flag(name) ? flags : 0; };
    set("slave", Block::kMoves | Block::kOwnTurn);
    set("moveCamera", Block::kMoves);
    set("orientCamera", Block::kOwnTurn);
    set("orientCameraZPole", Block::kHeadingOnly);
    set("suspendController", Block::kSuspendsView);
    set("moveController", Block::kMovesView);
    set("orientController", Block::kTurnsView);
    set("noRestoreController", Block::kKeepsView);
    set("noStop", Block::kNoStop);
    set("snapshot", Block::kHoldsView);
    set("postSnapshot", Block::kHoldsLastView);
    Words v;
    if (line.has("select", 1, 1, v)) {
        block.name = v[0];
        block.flags |= Block::kPicksView;
    }
    // Only the flags of these two are kept so far.
    if (line.has("zoom", 1, 1, v)) {
        (void)whole(v[0]);
        block.flags |= Block::kSetsZoom;
    }
    if (line.has("rotate", 1, 1, v)) {
        (void)whole(v[0]);
        block.flags |= Block::kSetsTurn;
    }
    if (line.has("attachRadius", 1, 1, v)) {
        (void)number(v[0]);
    }
}

bool cameraWord(CameraBlock& block, Line& line) {
    using Block = CameraBlock;
    const std::string& word = line.command();
    if (word == "life") {
        block.length = number(line.onlyValue());
        return true;
    }
    if (word == "control") {
        (void)line.values(0, 0);
        block.flags &= ~(Block::kMoves | Block::kOwnTurn);
        cameraOptions(block, line);
        return true;
    }
    struct Track {
        std::string_view word;
        std::size_t curve;
        std::uint32_t flag;
    };
    static constexpr Track kTracks[] = {{"heading", 2, Block::kTurns}, {"pitch", 3, Block::kTurns},   {"roll", 4, Block::kTurns},  {"orbit", 5, Block::kOrbits},
                                        {"fov", 6, Block::kLens},      {"nearClip", 7, Block::kLens}, {"farClip", 8, Block::kLens}};
    const auto* track = std::find_if(std::begin(kTracks), std::end(kTracks), [&](const Track& t) { return t.word == word; });
    if (track == std::end(kTracks)) {
        return false;
    }
    block.curves[track->curve] = curve(line);
    block.flags |= track->flag;
    return true;
}

bool modelWord(ModelBlock& block, Line& line) {
    if (line.command() != "name") {
        return false;
    }
    block.model = line.onlyValue();
    return true;
}

ScreenBlock defaultScreen() {
    ScreenBlock b;
    b.length = 2;
    b.strength = constant(1);
    return b;
}

bool screenWord(ScreenBlock& block, Line& line) {
    const std::string& word = line.command();
    if (coloursWord(block.colours, line)) {
    } else if (word == "mode") {
        static constexpr Choice kModes[] = {{"additive", 0}, {"blend", 1}, {"tint", 2}, {"brighten", 3}, {"cameraView", 4}, {"skybox", 5}};
        block.mode = choice(line.onlyValue(), kModes);
    } else if (word == "strength") {
        block.strength = curve(line);
    } else if (word == "length") {
        block.length = number(line.onlyValue());
        if (const Words v = line.option("delay", 1, 1); !v.empty()) {
            block.delay = number(v[0]);
        }
        block.flags |= line.flag("loop") ? ScreenBlock::kLoops : 0;
        block.flags |= line.flag("sustain") ? ScreenBlock::kStays : 0;
    } else if (word == "texture") {
        block.texture = line.onlyValue();
    } else {
        return false;
    }
    return true;
}

WaterBlock defaultWater() {
    WaterBlock b;
    b.size = b.strength = 1;
    return b;
}

bool waterWord(WaterBlock& block, Line& line) {
    const std::string& word = line.command();
    if (word == "drop" || word == "control") {
        (void)line.values(0, 0);
        Words size, depth;
        // BUGFIX: the original crashes when one is missing.
        if (!line.has("size", 1, 1, size) || !line.has("depth", 1, 1, depth)) {
            throw LineError(word + " needs both -size and -depth");
        }
        block.size = number(size[0]);
        block.strength = number(depth[0]);
    } else if (word == "surface") {
        // A water surface of its own isn't drawn yet.
        for (const std::string& value : line.values(2, 2)) {
            (void)whole(value);
        }
        static constexpr Choice kStyles[] = {{"pool", 1}, {"normal", 2}, {"hottub", 4}, {"user2", 5}, {"user3", 6}, {"user4", 7}};
        if (const Words v = line.option("style", 1, 1); !v.empty()) {
            (void)choice(v[0], kStyles);
        }
        for (const char* name : {"speed", "damp", "largeWave", "stopResidual", "dropScale"}) {
            if (const Words v = line.option(name, 1, 1); !v.empty()) {
                (void)number(v[0]);
            }
        }
        block.flags |= WaterBlock::kOwnSurface;
    } else {
        return false;
    }
    return true;
}

} // namespace ts2::effects::script
