#pragma once

#include "content/resource_index.hpp"
#include "sim/code_source.hpp"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace ts2::sim {

class IndexCodeSource : public CodeSource {
public:
    explicit IndexCodeSource(content::ResourceIndex& index);

    std::shared_ptr<const bhav::Behavior> behavior(std::uint32_t group,
                                                   std::uint16_t instance) override;
    const std::vector<std::int16_t>* constants(std::uint32_t group,
                                               std::uint16_t instance) override;
    std::uint32_t semiGlobalGroup(std::uint32_t objectGroup) override;
    std::uint32_t ownCodeGroup(std::uint32_t objectGroup) override { return privateCodeGroup(objectGroup); }
    const ObjectType* objectType(std::uint32_t guid) override;
    const ObjectType* multiTileMaster(const ObjectType& part) override;
    std::vector<const ObjectType*> multiTileParts(const ObjectType& master) override;
    const ObjectType* addMadeObjectType(ObjectType type) override;
    bool setDefinitionField(std::uint32_t guid, std::size_t field, std::uint32_t value) override;
    std::optional<std::filesystem::path> customPackage(std::uint32_t guid) override;
    const std::vector<std::uint32_t>& objectTypeGuids() override;
    // Only the definitions read from packages `listed` accepts (numbered as packagePath counts them) are
    // in objectDefinitionGuids. Without it every type is. The list goes by `rank` (lowest first, all 0
    // without one), then from the last package back to the first, as the game puts each new package
    // at the front of its list. Within a package the definitions go in file order. A definition an
    // override replaced goes to the end, in the order the overrides were read.
    void setDefinitionPackages(std::function<bool(std::size_t package)> listed, std::function<int(std::size_t package)> rank = {}) {
        definitionPackages_ = std::move(listed);
        definitionRank_ = std::move(rank);
    }
    // Only the definitions read from packages `listed` accepts are object types. Without it every
    // package's are. Set before the first type is read.
    void setTypePackages(std::function<bool(std::size_t package)> listed) { typePackages_ = std::move(listed); }
    std::vector<std::uint32_t> objectDefinitionGuids() override;
    // The object definitions of packages `overrides` accepts replace, once all others are read, the
    // definition of the same GUID, with the code of their own group, as the game's Overrides folder
    // does. One whose GUID no other package defines is left out.
    void setOverridePackages(std::function<bool(std::size_t package)> overrides) { overridePackages_ = std::move(overrides); }
    const std::map<std::string, std::string>* ageData(std::uint32_t group) override;
    std::optional<std::vector<std::uint8_t>> characterResource(std::uint32_t type, std::uint32_t group) override;
    bool hasResource(const scenegraph::Link& key) override;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> groupResources(std::uint32_t type, std::uint32_t group) override;
    std::vector<std::pair<dbpf::ResourceKey, std::vector<std::uint8_t>>> everyGroupResource(std::uint32_t group) override;
    [[nodiscard]] std::optional<std::string> string(std::uint32_t group, std::uint16_t instance,
                                      std::size_t index) override;
    [[nodiscard]] std::optional<std::string> dataName(std::uint32_t group, std::uint16_t instance, std::size_t index) override;
    [[nodiscard]] std::optional<std::string> stringDescription(std::uint32_t group, std::uint16_t instance, std::size_t index) override;
    [[nodiscard]] std::optional<std::string> soundFile(std::uint32_t group, std::uint16_t instance) override;
    [[nodiscard]] std::optional<std::string> catalogString(std::uint32_t group, std::uint16_t instance, std::size_t index) override;
    [[nodiscard]] std::optional<tga::Pixels> image(std::uint32_t group, std::uint32_t instance, std::uint32_t maxSide) override;
    [[nodiscard]] std::optional<std::string> interactionString(std::uint32_t group, std::uint16_t instance,
                                                 std::size_t index) override;
    [[nodiscard]] std::optional<std::uint16_t> behaviorByName(std::uint32_t group, const std::string& name) override;
    std::shared_ptr<const ttab::InteractionTable> interactionTable(std::uint32_t group,
                                                                  std::uint16_t instance) override;
    const std::vector<objf::Function>* objectFunctions(const ObjectType& type) override;
    const fcns::Tunings* tunings() override;
    const fcns::Tunings* familyTunings() override;
    const std::vector<slot::Entry>& globalSlots() override;

    const std::unordered_map<std::uint32_t, std::uint32_t>& semiGlobalGroups() const {
        return semiGlobals_;
    }
    // Where string tables the object packages lack are looked for next: the game's text packages,
    // whose Live and UI texts scripts' tokens name (the day names, for one). It gives a table's
    // US English lines, none when it has no such table.
    void setTextTables(std::function<std::vector<std::string>(std::uint32_t group, std::uint16_t instance)> lookup) {
        textTables_ = std::move(lookup);
    }

private:
    content::ResourceIndex& index_;
    std::function<std::vector<std::string>(std::uint32_t, std::uint16_t)> textTables_;
    std::unordered_map<std::uint64_t, std::shared_ptr<const bhav::Behavior>> behaviors_;
    std::unordered_map<std::uint64_t, std::shared_ptr<const ttab::InteractionTable>> interactionTables_;
    std::unordered_map<std::uint64_t, std::optional<std::vector<std::int16_t>>> constants_;
    std::unordered_map<std::uint32_t, std::uint32_t> semiGlobals_;
    std::unordered_map<std::uint32_t, ObjectType> objectTypes_;
    std::vector<std::uint32_t> objectTypeGuids_;
    struct DefinitionSource {
        std::uint32_t guid = 0;
        std::size_t package = 0;
        std::uint32_t offset = 0;  // of its data in the package
    };
    std::vector<DefinitionSource> definitionSources_;
    std::vector<std::uint32_t> overriddenGuids_;  // in the order the overrides were read
    std::function<bool(std::size_t)> definitionPackages_;
    std::function<int(std::size_t)> definitionRank_;
    std::function<bool(std::size_t)> typePackages_;
    std::function<bool(std::size_t)> overridePackages_;
    // The type of the definition `r` holds, with its slots, and its place among the multi-tile
    // masters and parts. `replacing` is the type it replaces, whose part entry it takes over.
    ObjectType readType(const content::ResourceIndex::Resource& r, objd::ObjectDefinition definition, const ObjectType* replacing);
    // Gives Sims' types with an older SLOT their template's slots (see objd::takesOriginalSlots).
    void takeOriginalSlots();
    // Multi-tile masters by (group << 16 | multi-tile id): their GUIDs.
    std::unordered_map<std::uint64_t, std::uint32_t> multiTileMasters_;
    // Their parts' GUIDs by the same key, in the order they were read.
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> multiTilePartGuids_;
    std::unordered_map<std::uint64_t, std::optional<std::vector<objf::Function>>> objectFunctions_;
    bool objectTypesLoaded_ = false;
    std::unordered_set<std::uint32_t> groupsWithTrees_;
    // Groups of the Sim types of neighborhoods' character files (packages in a Characters folder), each
    // with the GUID of the template it was made from (OBJD 0x46-0x47).
    std::unordered_map<std::uint32_t, std::uint32_t> simGroups_;
    // The group a type's own trees, constants and object functions are read from: its own, or for a
    // Sim of a character file made from an NPC template (OBJD type 0x10) that template's, as the game
    // does. The trees such a character file carries are copies the game doesn't run, even when they
    // are older than the template's. A pet uses its species template. TemplatePerson stands in when
    // that template has no trees. A character made from an ordinary Sim type (the Magical Assistant),
    // and the Sim types the game's own packages define (Santa, the Genie), keep their own group. So
    // does a Sim whose template is missing, if it has trees.
    std::uint32_t privateCodeGroup(std::uint32_t group);
    // What is read of a string table's entries: the texts in the game's language, the same texts in US
    // English, or their US English descriptions.
    enum class Texts : std::uint8_t { Shown, English, Descriptions };
    const std::vector<std::string>& strings(std::uint32_t type, std::uint32_t group, std::uint16_t instance, Texts texts = Texts::Shown);
    // Each table's texts, by (type, group, instance, which texts).
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint16_t, Texts>, std::vector<std::string>> strings_;
    std::map<std::uint64_t, std::optional<std::string>> soundFiles_;
    std::map<std::uint32_t, std::optional<std::map<std::string, std::string>>> ageData_;
    std::unordered_map<std::uint32_t, std::unordered_map<std::string, std::uint16_t>> behaviorNames_;
    bool behaviorNamesLoaded_ = false;
    const fcns::Tunings* tuningsAt(std::uint32_t instance);
    std::map<std::uint32_t, std::optional<fcns::Tunings>> tunings_;  // by FCNS instance, read once
    std::optional<std::vector<slot::Entry>> globalSlots_;
};

} // namespace ts2::sim
