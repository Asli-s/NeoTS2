#pragma once

#include <cstdint>
#include <string>

namespace ts2::types {

constexpr std::uint32_t kDirectory = 0xE86B1EEF;
constexpr std::uint32_t kBehavior  = 0x42484156;
constexpr std::uint32_t kStringTable = 0x53545223;
constexpr std::uint32_t kSoundName = 0x46574156;  // FWAV: the name of one sound
constexpr std::uint32_t kCatalogString = 0x43545353;  // CTSS: an object's catalog name and description
constexpr std::uint32_t kInteractionStrings = 0x54544173;  // TTAs
constexpr std::uint32_t kObjectDefinition = 0x4F424A44;
constexpr std::uint32_t kObjectTypeTable = 0x6F626A74;
constexpr std::uint32_t kObjectMap = 0x4F626A4D;
constexpr std::uint32_t kSavedObject = 0x584F424A;
constexpr std::uint32_t kSavedObjectWithMaterial = 0x584D544F;
constexpr std::uint32_t kSavedPerson = 0x50455253;
constexpr std::uint32_t kWallGraph = 0x0A284D0B;
constexpr std::uint32_t kWorldDatabase = 0x49FF7D76;  // cWorldDB: the lot's tile and level bounds
constexpr std::uint32_t kArray3D = 0x2A51171B;
constexpr std::uint32_t kArray2D = 0x6B943B43;
constexpr std::uint32_t kLotTexture = 0x4B58975B;
constexpr std::uint32_t kPatternMap = 0xCAC4FC40;
constexpr std::uint32_t kWallLayer = 0x8A84D7B0;
constexpr std::uint32_t kFencePostLayer = 0xAB4BA572;
constexpr std::uint32_t kRoofs = 0xAB9406AA;
// A lot's neighbor id remap tables (instance 2). The game looks for either type.
constexpr std::uint32_t kNeighborRemap = 0x6E9C59CF;
constexpr std::uint32_t kNeighborRemapOther = 0x2DB5C0F4;
// Age data: a Sim's looks in its character file, an outfit object's clothes. A lot's own outfits
// have kLotOutfitInstanceHigh as the high half of their instance and their number as the low.
constexpr std::uint32_t kAgeData = 0xAC598EAC;
constexpr std::uint32_t kLotOutfitInstanceHigh = 0xB0858C5F;
// A lot copied from a template's GUID table (instance 1): its Sims' template GUIDs and their new ones.
constexpr std::uint32_t kGuidTable = 0x47746162;
// The bytes "sig", held by a lot brought in from a neighborhood template (instance 2) or placed
// from the lots bin (instance 1).
constexpr std::uint32_t kImportSignature = 0x45585069;
constexpr std::uint32_t kNameMap = 0x4E6D6150;
constexpr std::uint32_t kSceneObject = 0xFA1C39F7;
constexpr std::uint32_t kSimDescription = 0xAACE2EFB;
constexpr std::uint32_t kSimRelationship = 0xCC364C2A;
constexpr std::uint32_t kFamily = 0x46414D49;
constexpr std::uint32_t kFamilyTies = 0x8C870743;
constexpr std::uint32_t kSlots = 0x534C4F54;
constexpr std::uint32_t kWantsAndFears = 0xCD95548E;
constexpr std::uint32_t kWantDefinition = 0xED7D7B4D;
constexpr std::uint32_t kWantTree = 0x6D814AFE;
constexpr std::uint32_t kInteractionTable = 0x54544142;
constexpr std::uint32_t kLuaModule = 0x9012468A;
constexpr std::uint32_t kLuaScript = 0x9012468B;
constexpr std::uint32_t kNeighborhoodRecord = 0x4E474248;  // NGBH
constexpr std::uint32_t kDataTables = 0x3053CF74;
constexpr std::uint32_t kSimDna = 0xEBFEE33F;  // SDNA
constexpr std::uint32_t kUiScript = 0x00000000;
constexpr std::uint32_t kImage = 0x856DDBAC;  // JPEG, PNG, Targa or bitmap

std::string typeName(std::uint32_t type);

} // namespace ts2::types
