#include "scene/pet_coat.hpp"

#include "diag/log.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <optional>
#include <set>
#include <tuple>

namespace ts2::scene::pet {

namespace {

namespace sg = scenegraph;

using Props = std::map<std::string, std::string>;

constexpr std::uint32_t kTextureOverlay = 0x2C1FD8A1, kTxmt = 0x49596978;
constexpr std::uint32_t kFace = 2, kBody = 8, kFlopEars = 0x200, kTails = 0x3D40;
constexpr std::uint32_t kLargeDog = 2, kSmallDog = 4, kCat = 8, kElder = 16;
constexpr std::uint32_t kSmoothCoat = 1;

std::uint32_t number(const Props& p, const std::string& key) {
    const auto it = p.find(key);
    return it == p.end() ? 0 : static_cast<std::uint32_t>(std::strtoul(it->second.c_str(), nullptr, 10));
}

std::string text(const Props& p, const std::string& key) {
    const auto it = p.find(key);
    return it == p.end() ? std::string() : it->second;
}

CoatMaterial readMaterial(std::vector<std::uint8_t> bytes) {
    const sg::Material m = sg::parseMaterial(bytes);
    CoatMaterial out;
    out.name = m.name.substr(m.name.find('!') == std::string::npos ? 0 : m.name.find('!') + 1);
    if (out.name.ends_with("_txmt")) {
        out.name.resize(out.name.size() - 5);
    }
    if (const auto t = m.properties.find("stdMatBaseTextureName"); t != m.properties.end()) {
        out.texture = t->second;
    }
    out.bytes = std::move(bytes);
    return out;
}

// A texture overlay record of one of the pet's families, made for the wearer.
struct Record {
    sg::Link key;
    std::uint32_t parts = 0, coats = 0;
    std::uint32_t material = 0;
    std::optional<std::uint32_t> mask;  // the entry of a record that brings its own mask, as eyes do
};
using Records = std::map<std::string, std::vector<Record>>;

Records loadRecords(Assets& assets, const std::set<std::string>& families, const Wearer& wearer) {
    Records out;
    const auto listed = petRecords(assets, kTextureOverlay);
    for (const auto& [key, p] : *listed) {
        const std::string family = text(p, "family");
        if (!families.contains(family) || !(number(p, "species") & wearer.species) || !(number(p, "age") & wearer.age) ||
            !(number(p, "gender") & wearer.gender)) {
            continue;
        }
        Record r{key, number(p, "parts"), number(p, "petcoats"), number(p, "materialkeyidx"), std::nullopt};
        if (p.contains("maskMaterialkeyidx")) {
            r.mask = number(p, "maskMaterialkeyidx");
        }
        out[family].push_back(r);
    }
    // The game looks through them by resource key, which decides between records that fit as well.
    for (auto& [family, records] : out) {
        std::sort(records.begin(), records.end(), [](const Record& a, const Record& b) {
            return std::tie(a.key.group, a.key.instanceHigh, a.key.instance) < std::tie(b.key.group, b.key.instanceHigh, b.key.instance);
        });
    }
    return out;
}

// The family's record for the part bits: the pet's own coat length, else the smooth one, else the
// first there is.
const Record* pick(const Records& records, const std::string& family, std::uint32_t parts, std::uint32_t coat) {
    const auto it = records.find(family);
    if (it == records.end()) {
        return nullptr;
    }
    const Record* smooth = nullptr;
    const Record* first = nullptr;
    for (const Record& r : it->second) {
        if (!(r.parts & parts)) {
            continue;
        }
        if (r.coats & coat) {
            return &r;
        }
        if (smooth == nullptr && (r.coats & kSmoothCoat)) {
            smooth = &r;
        }
        if (first == nullptr) {
            first = &r;
        }
    }
    return smooth != nullptr ? smooth : first;
}

std::optional<CoatMaterial> linkedMaterial(Assets& assets, const Record& r, std::uint32_t entry) {
    const auto refs = assets.skinResource({reflist::kType, r.key.group, r.key.instance, r.key.instanceHigh});
    if (!refs) {
        return std::nullopt;
    }
    const auto links = reflist::parse(*refs);
    if (entry >= links.size() || links[entry].type != kTxmt) {
        return std::nullopt;
    }
    auto bytes = assets.byKey(links[entry]);
    return bytes ? std::optional(readMaterial(std::move(*bytes))) : std::nullopt;
}

struct Listed {
    std::string color, mask;
    std::uint32_t amount = 255;
};

} // namespace

CoatKind coatKindOf(std::string_view g, bool hasSecondEye) {
    if (g == "eyel" || g == "leyes") {
        return hasSecondEye ? CoatKind::SecondEye : CoatKind::Body;
    }
    if (g == "face" || g.starts_with("facefurcards") || g.starts_with("ear")) {
        return CoatKind::Head;
    }
    if (g == "body" || g == "tail" || g == "eyer" || g == "reyes" || g.starts_with("bodyfurcards") || g.starts_with("teeth") ||
        g.starts_with("tongue")) {
        return CoatKind::Body;
    }
    if (g.starts_with("tailfurcards") || g.starts_with("dutailbrushalpha") || g.starts_with("lutailbrushalpha") ||
        g.starts_with("futaillongbrushalpha")) {
        return CoatKind::Tail;
    }
    return CoatKind::None;
}

bool isSeeThrough(std::string_view g) {
    return g.starts_with("facefurcards") || g.starts_with("bodyfurcards") || coatKindOf(g, false) == CoatKind::Tail;
}

CoatMaterial coatMaterial(Assets& assets, const std::string& name) {
    auto bytes = assets.byName(kTxmt, name + "_txmt");
    return bytes ? readMaterial(std::move(*bytes)) : CoatMaterial{};
}

std::string compositeName(const std::vector<CoatLayer>& layers) {
    std::string name;
    for (const CoatLayer& l : layers) {
        name += "_" + l.color.name + (l.amount < 255 ? "@" + std::to_string(l.amount) : std::string()) + l.mask.name;
    }
    return name + "-diffuse";
}

Coat loadCoat(Assets& assets, const Props& ageData, const Wearer& wearer) {
    constexpr std::uint32_t kMaxListed = 256;  // a broken file could claim any number
    Coat out;
    std::vector<Listed> listed;
    for (std::uint32_t i = 0; i < std::min(number(ageData, "coatlayers"), kMaxListed); ++i) {
        const std::string n = std::to_string(i);
        listed.push_back({text(ageData, "coattex" + n), text(ageData, "coatmask" + n), std::min(number(ageData, "coatmaskamt" + n), 255u)});
    }
    if (wearer.age == kElder) {
        // White hairs through a grizzled mask, one pair for dogs and one for cats.
        if (wearer.species & (kLargeDog | kSmallDog)) {
            listed.push_back({"4d7b1f8e-0d23-4f13-b5d3-343f2dc9f1ee", "89395ce9-c703-4fe1-be71-ca437c86133c"});
        } else if (wearer.species & kCat) {
            listed.push_back({"815e9f4a-2c5f-42eb-950d-5060cbd2567d", "cd25693b-5934-4b17-93b1-18e919861cac"});
        }
    }
    for (const auto& [count, stem] : {std::pair{"numpbd", "pbd"}, std::pair{"numpacc", "pacc"}}) {
        for (std::uint32_t i = 0; i < std::min(number(ageData, count), kMaxListed); ++i) {
            const std::string entry = text(ageData, stem + std::to_string(i));
            out.overlays.push_back(entry.substr(0, entry.find(':')));
        }
    }
    const std::string eye = text(ageData, "eyecolor");
    // A pet bred in play stores both eyes. The second counts only when its colour differs.
    std::string secondEye = text(ageData, "alteyecolor");
    if (secondEye == eye) {
        secondEye.clear();
    }
    if (!eye.empty()) {
        out.overlays.push_back(eye);
    }

    std::set<std::string> families{eye, secondEye};
    for (const Listed& l : listed) {
        families.insert(l.color);
        families.insert(l.mask);
    }
    families.erase("");
    const Records records = loadRecords(assets, families, wearer);
    const std::uint32_t coat = number(ageData, "coatflags");

    // A layer needs its colour, and its mask when it lists one, for the same part.
    const auto layerFor = [&](const Listed& l, std::uint32_t parts) -> std::optional<CoatLayer> {
        const Record* color = pick(records, l.color, parts, coat);
        const Record* mask = l.mask.empty() ? nullptr : pick(records, l.mask, parts, coat);
        if (color == nullptr || (!l.mask.empty() && mask == nullptr)) {
            return std::nullopt;
        }
        auto c = linkedMaterial(assets, *color, color->material);
        auto m = mask != nullptr ? linkedMaterial(assets, *mask, mask->material) : std::optional(CoatMaterial{});
        return c && m ? std::optional(CoatLayer{std::move(*c), std::move(*m), l.amount}) : std::nullopt;
    };
    const std::uint32_t options = bodyOptionBits(assets, ageData);
    const std::uint32_t tail = (options & kTails) != 0 ? options & kTails : kPlainTail;
    for (const Listed& l : listed) {
        std::optional<CoatLayer> head = (options & kFlopEars) != 0 ? layerFor(l, kFlopEars) : std::nullopt;
        if (!head) {
            head = layerFor(l, kFace);
        }
        if (head) {
            out.layers[CoatKind::Head].push_back(std::move(*head));
        }
        if (auto body = layerFor(l, kBody)) {
            out.layers[CoatKind::Body].push_back(std::move(*body));
        }
        if (auto brush = layerFor(l, tail)) {
            out.layers[CoatKind::Tail].push_back(std::move(*brush));
        }
    }
    const auto eyeLayer = [&](const std::string& family) -> std::optional<CoatLayer> {
        const Record* r = pick(records, family, kBody, coat);
        auto c = r != nullptr ? linkedMaterial(assets, *r, r->material) : std::nullopt;
        if (!c) {
            return std::nullopt;
        }
        auto m = r->mask ? linkedMaterial(assets, *r, *r->mask) : std::nullopt;
        return CoatLayer{std::move(*c), std::move(m).value_or(CoatMaterial{}), 255};
    };
    if (auto layer = eyeLayer(eye); layer && out.layers.contains(CoatKind::Body)) {
        out.layers[CoatKind::Body].push_back(std::move(*layer));
    }
    if (auto layer = eyeLayer(secondEye)) {
        layer->mask = {};
        out.layers[CoatKind::SecondEye].push_back(std::move(*layer));
        out.hasSecondEye = true;
    }
    return out;
}

} // namespace ts2::scene::pet
