#include "content/text_tokens.hpp"
#include "content/ui_text.hpp"
#include "diag/log.hpp"
#include "sim/lua_runtime.hpp"
#include "sim/own_texts.hpp"
#include "sim/vm_execution.hpp"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <string>

namespace ts2::sim::vm_detail {

namespace {

constexpr std::uint16_t kDialogTexts = 0x12D;
constexpr std::uint32_t kBehaviorGroup = 0x7FE59FD0, kAspirationGroup = 0x7F96C284, kWordGroup = 0x7FA7DC7C;
constexpr std::uint16_t kDayTexts = 0x99, kSkillTexts = 0xCB, kPointTexts = 0xCC;
// Notification styles (byte 12). 4 and 5 show a Sim's bubble with more to it.
constexpr std::uint8_t kSystemDialogStyle = 2, kExtraInTempStyle = 4, kNeighborInTempStyle = 5;
// A text a broken script makes grow without end stops here.
constexpr std::size_t kMostTextBytes = 4096;
constexpr int kMostTokenHits = 256;

// The tokens in the order the game expands them. Each is looked for through the whole text before
// the next, so a token one leaves in place can still match a shorter one later, as in the game.
// Tokens the engine can't fill yet are kept as they are.
struct TokenRule {
    std::string_view name;
    bool filled;
    bool numbered = true;
};
constexpr TokenRule kTokens[] = {
    {"$TokenPersonalCountedLocalName", false}, {"$TokenPersonalSingularLocalName", false},
    {"$TokenFamilyCountedLocalName", false},   {"$TokenFamilySingularLocalName", false},
    {"$TokenPersonalCountedLocalDesc", false}, {"$TokenPersonalSingularLocalDesc", false},
    {"$TokenFamilyCountedLocalDesc", false},   {"$TokenFamilySingularLocalDesc", false},
    {"$FamilyAssets", true},                  {"$Family", true, false},
    {"$LastName", true, false},                       {"$NeighborLocal", true},
    {"$NeighborhoodLocal", true},             {"$PrimaryNeighborhood", true, false},
    {"$Neighbor", true, false},                       {"$Me", true, false},
    {"$Object", true, false},                         {"$Local", true},
    {"$Money", true},                          {"$Cash", true},
    {"$TimeLocal", true},                      {"$Attrib", true},
    {"$NameAttrib", true},                     {"$NameLocal", true},
    {"$NameParam", true},                      {"$FullNameLocal", true},
    {"$FullName", true, false},                       {"$TokenNameLocal", false},
    {"$LotNameLocalByLotId", true},           {"$LotNameLocal", true},
    {"$CatalogLocal", true},                  {"$DayLocal", true},
    {"$DayFlags", true},                       {"$JobTitle", true},
    {"$PrivateString", true},                  {"$BehaviorString", true},
    {"$AspirationString", true},               {"$SemiGlobalString", true},
    {"$GlobalString", true},                   {"$SkillName", true},
    {"$WordPoints", true},                     {"$WantDescriptionLocal", true},
    {"$FearDescriptionLocal", true},          {"$WantHelpTextLocal", true},
    {"$FearHelpTextLocal", true},             {"$GroupName", true},
    {"$PropertyPrivateString", false},         {"$PropertySemiGlobalString", false},
    {"$PropertyGlobalString", true},          {"$GUIDCatalogNameLocal", true},
};

} // namespace

// An object type's catalog name (its catalog strings' first line), empty when unknown.
std::string Execution::catalogName(std::uint32_t guid) {
    const ObjectType* type = code_.objectType(guid);
    if (type == nullptr) {
        return {};
    }
    const auto set = static_cast<std::uint16_t>(type->definition.field(objd::field::kCatalogStringsId));
    return code_.catalogString(type->group, set, 0).value_or("");
}

// A type's catalog description (its catalog strings' second line), empty when unknown.
std::string Execution::catalogDescription(std::uint32_t guid) {
    const ObjectType* type = code_.objectType(guid);
    if (type == nullptr) {
        return {};
    }
    const auto set = static_cast<std::uint16_t>(type->definition.field(objd::field::kCatalogStringsId));
    return code_.catalogString(type->group, set, 1).value_or("");
}

std::optional<std::string> Execution::neighborhoodToken(std::string_view token, std::int16_t value) {
    const SavedNeighborhood* hood = world().savedNeighborhood();
    if (hood == nullptr) {
        return std::nullopt;
    }
    auto named = [](const auto& names, auto id) -> std::optional<std::string> {
        const auto it = names.find(id);
        return it != names.end() ? std::optional(it->second) : std::nullopt;
    };
    if (token == "$NeighborhoodLocal") {
        return named(hood->neighborhoodNames, std::int32_t{value});
    }
    if (token == "$PrimaryNeighborhood") {
        return hood->id ? named(hood->neighborhoodNames, *hood->id) : std::nullopt;
    }
    if (token == "$LotNameLocalByLotId") {
        return named(hood->lotNames, std::int32_t{value});
    }
    if (token == "$GroupName") {
        // The group's own token in the neighborhood's inventory has its id and the number of its
        // name, counted from 1.
        constexpr std::uint32_t kGroupToken = 0xAFE3C527;
        constexpr std::size_t kId = 1, kName = 2;
        const Inventory* inventory = world().inventory(InventoryKind::Global, 0);
        if (inventory == nullptr) {
            return std::nullopt;
        }
        for (const auto& t : inventory->singular) {
            if (t->guid == kGroupToken && t->properties.size() > kName && t->properties[kId] == value) {
                const std::int16_t line = t->properties[kName];
                return line >= 1 && static_cast<std::size_t>(line) <= hood->groupNames.size()
                           ? std::optional(hood->groupNames[static_cast<std::size_t>(line - 1)])
                           : std::nullopt;
            }
        }
        return std::nullopt;
    }
    const auto family = static_cast<std::uint32_t>(world().neighborPersonValue(value, kFamilyPersonData));
    if (token == "$LotNameLocal") {
        const auto lots = world().familyLotIds(family);
        return lots ? named(hood->lotNames, lots->home) : std::nullopt;
    }
    return token == "$Family" ? named(hood->familyNames, family) : std::nullopt;
}

// A whole number or text the scripts keep under `name` (nGameState.SetProperty).
static std::optional<std::string> scriptProperty(const LuaRuntime* scripts, const std::string& name) {
    if (scripts == nullptr) {
        return std::nullopt;
    }
    const auto it = scripts->properties.find(name);
    if (it == scripts->properties.end()) {
        return std::nullopt;
    }
    if (const auto* text = std::get_if<std::string>(&it->second)) {
        return *text;
    }
    if (const auto* number = std::get_if<std::int32_t>(&it->second)) {
        return content::groupedNumber(*number);
    }
    if (const auto* number = std::get_if<std::uint32_t>(&it->second)) {
        return content::groupedNumber(*number);
    }
    return std::nullopt;
}

// An object's catalog name (the whole object's for one tile of it), or for a Sim the first name given while
// playing, which a newborn has only there.
std::string Execution::objectName(const SimObject& object) {
    if (object.isPerson()) {
        if (auto given = world().neighborFirstName(world().neighborIdOf(object))) {
            return *given;
        }
    }
    if (auto own = ownName(object); !own.empty()) {
        return own;
    }
    const ObjectType* type = code_.objectType(object.definition.guid());
    const ObjectType* master = type != nullptr ? code_.multiTileMaster(*type) : nullptr;
    return catalogName(master != nullptr ? master->definition.guid() : object.definition.guid());
}

std::optional<std::array<std::string, 2>> neighborNames(const World& world, CodeSource& code, std::int16_t id) {
    const SavedNeighbor* neighbor = world.neighbor(id);
    if (neighbor == nullptr) {
        return std::nullopt;
    }
    std::array<std::string, 2> names;
    if (const ObjectType* type = code.objectType(neighbor->guid)) {
        const auto set = static_cast<std::uint16_t>(type->definition.field(objd::field::kCatalogStringsId));
        names[0] = code.catalogString(type->group, set, 0).value_or("");
        names[1] = code.catalogString(type->group, set, 2).value_or("");
    }
    if (auto given = world.neighborFirstName(id)) {
        names[0] = std::move(*given);
    }
    if (auto taken = world.neighborSurname(id)) {
        names[1] = std::move(*taken);
    }
    return names;
}

std::optional<std::array<std::string, 2>> Execution::neighborNames(std::int16_t id) {
    return vm_detail::neighborNames(world(), code_, id);
}

// One token's text, or none when it fails (the token then stays in the text). `a` and `b` are its
// ":n" numbers, -1 when missing. Locals and params are the running frame's.
std::optional<std::string> Execution::expandToken(std::string_view token, int a, int b, Frame& f, TokenPicture& picture) {
    const std::int16_t stack = stackObject();
    auto local = [&](int i) -> std::optional<std::int16_t> {
        return i >= 0 && static_cast<std::size_t>(i) < f.locals.size() ? std::optional(f.locals[static_cast<std::size_t>(i)]) : std::nullopt;
    };
    auto param = [&](int i) -> std::optional<std::int16_t> {
        return i >= 0 && static_cast<std::size_t>(i) < f.params.size() ? std::optional(f.params[static_cast<std::size_t>(i)]) : std::nullopt;
    };
    auto nameOf = [&](std::optional<std::int16_t> id) -> std::optional<std::string> {
        const SimObject* o = id ? world().find(*id) : nullptr;
        return o != nullptr ? std::optional(objectName(*o)) : std::nullopt;
    };
    auto fullName = [](const std::array<std::string, 2>& n) { return content::fullName(n[0], n[1]); };
    auto line = [&](std::uint32_t group, std::optional<std::int16_t> instance, std::optional<std::int16_t> number) -> std::optional<std::string> {
        if (!instance || !number) {
            return std::nullopt;
        }
        // Lines are numbered from 1, and a missing one reads as empty.
        return *number < 1 ? std::string() : code_.string(group, static_cast<std::uint16_t>(*instance), static_cast<std::size_t>(*number - 1)).value_or("");
    };
    const SimObject* stackObj = world().find(stack);

    if (token == "$Family" || token == "$PrimaryNeighborhood") {
        return neighborhoodToken(token, stack);
    }
    if (token == "$NeighborhoodLocal" || token == "$LotNameLocalByLotId" || token == "$LotNameLocal" || token == "$GroupName") {
        const auto v = local(a);
        return v ? neighborhoodToken(token, *v) : std::nullopt;
    }
    if (token == "$FamilyAssets") {
        const auto family = local(a);
        if (!family || !world().familyFunds(static_cast<std::uint32_t>(*family))) {
            return std::nullopt;
        }
        const auto home = homeValue(static_cast<std::uint32_t>(*family));
        return home ? std::optional(content::groupedNumber(std::int64_t{fundsOf(static_cast<std::uint32_t>(*family))} + *home)) : std::nullopt;
    }
    if (token == "$CatalogLocal") {
        const auto id = local(a);
        const SimObject* o = id ? world().find(*id) : nullptr;
        return o != nullptr ? std::optional(catalogDescription(o->definition.guid())) : std::nullopt;
    }
    if (token == "$PropertyGlobalString") {
        const auto name = line(kGlobalGroup, local(a), local(b));
        return name ? scriptProperty(world().scripts(), *name) : std::nullopt;
    }
    if (token == "$LastName") {
        const auto n = neighborNames(stack);
        return n ? std::optional((*n)[1]) : std::nullopt;
    }
    if (token == "$NeighborLocal") {
        const auto id = local(a);
        const auto n = id ? neighborNames(*id) : std::nullopt;
        return n ? std::optional((*n)[0]) : std::nullopt;
    }
    if (token == "$Neighbor" || token == "$FullName") {
        const auto n = neighborNames(stack);
        if (!n) {
            return std::nullopt;
        }
        picture = {stack, 0, true};
        return token == "$Neighbor" ? (*n)[0] : fullName(*n);
    }
    if (token == "$FullNameLocal") {
        const auto id = local(a);
        if (!id) {
            return std::nullopt;
        }
        auto n = neighborNames(*id);
        n = n ? n : neighborNames(stack);
        return n ? std::optional(fullName(*n)) : std::nullopt;
    }
    if (token == "$Me") {
        return me().isPerson() ? objectName(me()) : catalogName(me().definition.guid());
    }
    if (token == "$Object") {
        if (stackObj == nullptr) {
            return std::nullopt;
        }
        const bool named = picture.named;
        picture = pictureOf(*stackObj);
        picture.named = named;
        return objectName(*stackObj);
    }
    if (token == "$Local") {
        const auto v = local(a);
        return v ? std::optional(content::groupedNumber(*v)) : std::nullopt;
    }
    if (token == "$Money" || token == "$Cash") {
        const auto v = local(a), w = local(a + 1);
        if (!v || !w) {
            return std::nullopt;
        }
        // Money multiplies by the next local when it isn't 0. Cash counts the next local in ten thousands.
        const std::int64_t value = token == "$Money" ? std::int64_t{*v} * (*w != 0 ? *w : 1) : std::int64_t{*v} + std::int64_t{*w} * 10000;
        return content::groupedNumber(value);
    }
    if (token == "$Attrib" || token == "$NameAttrib") {
        if (stackObj == nullptr || a < 0 || static_cast<std::size_t>(a) >= stackObj->attributes.size()) {
            return std::nullopt;
        }
        const std::int16_t v = stackObj->attributes[static_cast<std::size_t>(a)];
        return token == "$Attrib" ? std::optional(content::groupedNumber(v)) : nameOf(v);
    }
    if (token == "$NameLocal") {
        return nameOf(local(a));
    }
    if (token == "$NameParam") {
        return nameOf(param(a));
    }
    if (token == "$DayLocal") {
        const auto v = local(a);
        return v ? line(kAspirationGroup, kDayTexts, static_cast<std::int16_t>(*v + 1)) : std::nullopt;
    }
    if (token == "$TimeLocal") {
        // An hour from 0 to 23 with 0 minutes, in the game's language ("9:00 am" in US English).
        const auto hour = local(a);
        if (!hour || *hour < 0 || *hour > 23) {
            return std::nullopt;
        }
        return content::timeText(*hour, 0);
    }
    if (token == "$JobTitle") {
        // Line local a + 1 of the job titles (string table 0x93) of the career object that local b names.
        constexpr std::int16_t kJobTitles = 0x93;
        const auto title = local(a);
        const auto career = local(b);
        const SimObject* o = career ? world().find(*career) : nullptr;
        return o != nullptr && title ? line(o->group, kJobTitles, static_cast<std::int16_t>(*title + 1)) : std::nullopt;
    }
    if (token == "$DayFlags") {
        // Bits 0 to 5 name lines 2 to 7, bit 6 line 1, joined with commas.
        const auto mask = local(a);
        if (!mask) {
            return std::nullopt;
        }
        std::string out;
        for (int bit = 0; bit < 7; ++bit) {
            if (*mask & (1 << bit)) {
                out += (out.empty() ? "" : ", ") + line(kAspirationGroup, kDayTexts, static_cast<std::int16_t>(bit == 6 ? 1 : bit + 2)).value_or("");
            }
        }
        return out;
    }
    if (token == "$PrivateString" || token == "$SemiGlobalString") {
        if (stackObj == nullptr) {
            return std::nullopt;
        }
        const std::uint32_t group = token == "$PrivateString" ? stackObj->group : code_.semiGlobalGroup(stackObj->group);
        return group == 0 ? std::optional(std::string()) : line(group, local(a), local(b));
    }
    if (token == "$BehaviorString") {
        return line(kBehaviorGroup, local(a), local(b));
    }
    if (token == "$AspirationString") {
        return line(kAspirationGroup, local(a), local(b));
    }
    if (token == "$GlobalString") {
        return line(kGlobalGroup, local(a), local(b));
    }
    if (token == "$SkillName") {
        const auto v = local(a);
        return v && *v > 0 ? line(kAspirationGroup, kSkillTexts, *v) : std::nullopt;
    }
    if (const bool help = token.ends_with("HelpTextLocal"); help || token == "$WantDescriptionLocal" || token == "$FearDescriptionLocal") {
        const auto object = local(a), index = local(b);
        const SimObject* sim = object && index ? world_->find(*object) : nullptr;
        if (sim == nullptr || !sim->isPerson() || !world_->wantTexts()) {
            return std::nullopt;
        }
        const auto wants = world_->wantsNow(world_->neighborIdOf(*sim), token.starts_with("$Fear"));
        if (*index < 0 || static_cast<std::size_t>(*index) >= wants.size()) {
            return std::nullopt;
        }
        const WantText text = world_->wantTexts()(wants[static_cast<std::size_t>(*index)]);
        return help ? text.help : text.name;
    }
    if (token == "$WordPoints") {
        // Line 1 for one point, 3 for five or more, else 2.
        const auto v = local(a);
        return v ? line(kWordGroup, kPointTexts, static_cast<std::int16_t>(*v == 1 ? 1 : *v >= 5 ? 3 : 2)) : std::nullopt;
    }
    if (token == "$GUIDCatalogNameLocal") {
        const auto low = local(a), high = local(b);
        if (!low || !high) {
            return std::nullopt;
        }
        const std::uint32_t guid = static_cast<std::uint16_t>(*low) | static_cast<std::uint32_t>(static_cast<std::uint16_t>(*high)) << 16;
        return code_.objectType(guid) != nullptr ? std::optional(catalogName(guid)) : std::nullopt;
    }
    return std::nullopt;
}

// The picture a notification shows for an object: a Sim's portrait, a multi-tile part's master type,
// or the object's own type.
Execution::TokenPicture Execution::pictureOf(const SimObject& object) {
    if (const std::int16_t neighbor = world().neighborIdOf(object); neighbor != 0) {
        return {neighbor, 0};
    }
    std::uint32_t guid = object.definition.guid();
    if (object.definition.field(objd::field::kMultiTileMasterId) != 0) {
        const ObjectType* type = code_.objectType(guid);
        const ObjectType* master = type != nullptr ? code_.multiTileMaster(*type) : nullptr;
        guid = master != nullptr ? master->definition.guid() : guid;
    }
    return {0, guid};
}

// Puts names, numbers and texts in place of a notification's tokens ($Neighbor, $Local:2 and the
// rest), found without regard to case. Each match resumes the search one letter on, so a token's
// own text is searched again.
std::string Execution::expandTokens(std::string text, Frame& f, TokenPicture& picture) {
    if (text.find('$') == std::string::npos) {
        return text;
    }
    // Tokens the engine can't fill are hidden behind a marker while the others are expanded, so a
    // shorter token can't match inside them. The game would have filled them.
    constexpr char kHidden = '\x01';
    std::vector<std::string> hidden;
    std::string search = content::lowered(text);
    int hits = 0;
    for (const TokenRule& rule : kTokens) {
        const std::string name = content::lowered(rule.name);
        for (std::size_t at = search.find(name); at != std::string::npos && hits < kMostTokenHits; at = search.find(name, at + 1)) {
            ++hits;
            std::size_t end = at + name.size();
            const int a = rule.numbered ? content::readTokenNumber(text, end) : -1;
            const int b = rule.numbered ? content::readTokenNumber(text, end) : -1;
            if (!rule.filled) {
                ts2::diag::warnOnce(std::format("text notification: the {} token isn't filled in yet", rule.name));
                hidden.push_back(text.substr(at, end - at));
                text.replace(at, end - at, std::string(1, kHidden));
                search.replace(at, end - at, std::string(1, kHidden));
                continue;
            }
            if (const auto value = expandToken(rule.name, a, b, f, picture)) {
                text.replace(at, end - at, *value);
                search.replace(at, end - at, content::lowered(*value));
                if (text.size() > kMostTextBytes) {
                    ts2::diag::warnOnce("text notification: a text grew past 4 KB and was cut there");
                    text.resize(kMostTextBytes);
                    search.resize(kMostTextBytes);
                }
            }
        }
    }
    std::size_t next = 0;
    for (std::size_t at = text.find(kHidden); at != std::string::npos && next < hidden.size(); at = text.find(kHidden, at + 1)) {
        text.replace(at, 1, hidden[next]);
        at += hidden[next++].size() - 1;
    }
    return text;
}

// Text notification (type 8), and Modify (0x0A) and Append (0x1C) of a shown one by the id in temp
// n. The text is line bytes 13-14 (or temp 0 + 1 with byte 8 bit 1) of string table 0x12D, from 1,
// with its tokens filled in. Byte 7 bits 1-3 pick the picture: 0 the one the text names, or the
// stack object's own type with the stack object as the extra when it names none, 2 the neighbor whose
// id the stack object holds, and any other value none. Byte 9 is the priority, byte 10 the timeout in
// seconds. False for a style the game has no bubble for, or a Modify of one not shown.
bool Execution::textNotification(const bhav::Instruction& in, Frame& f, std::int16_t& id) {
    const auto& o = in.operands;
    const std::uint32_t owner = f.codeOwner;
    const std::uint32_t textGroup = (o[8] & 0x01) ? code_.semiGlobalGroup(owner) : (o[8] & 0x40) ? kGlobalGroup : ownTexts(f);
    const int number = (o[8] & 0x02) ? thread_.temps[0] + 1 : (o[13] | o[14] << 8);
    std::string text = number < 1 ? std::string() : code_.string(textGroup, kDialogTexts, static_cast<std::size_t>(number - 1)).value_or("");
    TokenPicture picture;
    text = expandTokens(std::move(text), f, picture);
    std::int16_t extra = 0;
    const int pictureKind = (o[7] >> 1) & 0x07;
    if (pictureKind == 0) {
        const SimObject* stack = world().find(stackObject());
        if (picture.neighbor == 0 && picture.objectType == 0 && stack != nullptr) {
            picture = pictureOf(*stack);
            extra = stack->id;
        }
    } else if (pictureKind == 2) {
        if (world().neighbor(stackObject()) == nullptr) {
            throw Stop{Outcome::Error, "neighbor not found", std::to_string(stackObject())};
        }
        picture = {stackObject(), 0};
    } else {
        picture = {};
    }
    std::uint8_t style = o[12];
    if (style == kExtraInTempStyle || style == kNeighborInTempStyle) {
        extra = thread_.temps[1];
        if (style == kNeighborInTempStyle && world().neighbor(thread_.temps[2]) != nullptr) {
            picture = {thread_.temps[2], 0};
        }
        style = 0;
    }
    if (o[5] == kTextNotification) {
        if (style > kSystemDialogStyle) {
            return false;
        }
        id = world().showNotification({0, style, std::move(text), picture.neighbor, picture.objectType, extra, o[9], o[10], 0});
    } else if (!world().modifyNotification(id, std::move(text), picture.neighbor, picture.objectType, extra, o[5] == kAppendNotification)) {
        return false;
    }
    world().setNotificationTiming(id, o[10], o[9]);
    return true;
}

// A script's text notification (nUI.ShowTextNotification). Its text names the picture unless the script
// gives an object type. A style the game has no bubble for shows nothing.
void Execution::scriptNotification(ScriptCall::Text text, Frame& f) {
    TokenPicture picture;
    std::string shown = expandTokens(std::move(text.text), f, picture);
    if (text.style > kSystemDialogStyle) {
        return;
    }
    if (code_.objectType(text.objectType) != nullptr) {
        const std::int16_t neighbor = world().neighborIdWithGuid(text.objectType);
        picture = neighbor != 0 ? TokenPicture{neighbor, 0} : TokenPicture{0, text.objectType};
    }
    world().showNotification({0, static_cast<std::uint8_t>(text.style), std::move(shown), picture.neighbor, picture.objectType, text.extra,
                              text.priority, text.timeout, 0});
}

// UI Effect: acts on a window of the game's UI, for the tutorial and the game tips. Byte 0 is the effect. Only
// 0, which presses the button, is done yet. Bytes 3-4 and 1-2 are entries of STR# 0x96 that give, as text, the
// id of the window and of the top window it is in. Byte 5 picks each entry's table: bits 2 (window) and 0 (top
// window) the global one, bits 3 and 1 the semi-global one, else the tree's own. Effect 8 names no window. It
// is always true.
bool Execution::uiEffect(const bhav::Instruction& in, Frame& f) {
    constexpr std::uint16_t kWindowIds = 0x96;
    constexpr std::uint8_t kPress = 0, kHudEffect = 8;
    const auto& o = in.operands;
    const std::uint8_t effect = o[0];
    if (effect == kHudEffect) {
        ts2::diag::warnOnce("UI Effect: effect 8 isn't done yet");
        return true;
    }
    const std::uint8_t flags = o[5];
    const auto id = [&](std::uint16_t entry, bool global, bool semiGlobal) {
        const std::uint32_t group = global ? kGlobalGroup : semiGlobal ? code_.semiGlobalGroup(f.codeOwner) : ownTexts(f);
        const auto text = code_.dataName(group, kWindowIds, entry);
        if (!text) {
            throw Stop{Outcome::Error, "Bad or empty button or window GUID", hex(entry, 4)};
        }
        return static_cast<std::uint32_t>(std::strtoul(text->c_str(), nullptr, 0));
    };
    const std::uint32_t window = id(static_cast<std::uint16_t>(o[3] | o[4] << 8), (flags & 0x04) != 0, (flags & 0x08) != 0);
    const std::uint32_t top = id(static_cast<std::uint16_t>(o[1] | o[2] << 8), (flags & 0x01) != 0, (flags & 0x02) != 0);
    // Effects 3, 4 and 7 can name no window at all, and then act on every one.
    const bool everyWindow = window == 0 && top == 0 && (effect == 3 || effect == 4 || effect == 7);
    if (!everyWindow && (window == 0 || top == 0)) {
        throw Stop{Outcome::Error, "Bad or empty button or window GUID", hex(top, 8) + " " + hex(window, 8)};
    }
    // The game also stops with an error when its UI has no such window. The simulation can't see
    // the UI, so that isn't checked here.
    if (effect == kPress) {
        world().pressButton({top, window});
    } else {
        ts2::diag::warnOnce("UI Effect: only pressing a button is done, the tutorial's effects aren't yet");
    }
    return true;
}

} // namespace ts2::sim::vm_detail
