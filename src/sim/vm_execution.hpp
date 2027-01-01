// The internals of the SimAntics virtual machine, shared by vm.cpp and the vm_*.cpp files that
// implement its primitives by group. The VM's interface is in vm.hpp.
#pragma once

#include "sim/vm.hpp"
#include "content/animation_lists.hpp"
#include "diag/log.hpp"
#include "sim/advertisement.hpp"
#include "sim/clock.hpp"
#include "sim/find_best_object.hpp"
#include "sim/in_view.hpp"
#include "sim/lua_runtime.hpp"
#include "sim/object_functions.hpp"
#include "sim/simulator_ids.hpp"
#include "sim/motive_update.hpp"
#include "sim/object_reset.hpp"
#include "sim/object_surroundings.hpp"
#include "sim/pie_menu.hpp"
#include "sim/route_goals.hpp"
#include "sim/find_location.hpp"
#include "sim/snap.hpp"
#include "sim/walk_sweep.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace ts2::sim::vm_detail {

// Writes the game clock into a new object's birth date and time (object data 0x2D, 0x2E, 0x2F, 0x18
// and 0x15), as every creation does before the object starts.
void stampBirth(SimObject& created, std::span<const std::int16_t> globals);
// Gives a new object of one tile its price (OBJD field 0x12) as its current value, object data 0x29.
// The game does this once the object has started, so it replaces whatever its Init wrote there.
void giveValue(SimObject& created);
// Makes the parts of a multi-tile master's object out of the world, lead first (see
// CodeSource::multiTileParts), stamped with their birth and in no room. Each part's data 0x13 names
// the lead, and the lead's current value (data 0x29) is the master's price. Not started yet. Empty
// when the master has no parts.
std::vector<SimObject*> makeParts(World& world, CodeSource& code, const ObjectType& master, std::span<const std::int16_t> globals);

constexpr std::uint16_t kSleepOpcode = 0x0000;
constexpr std::uint16_t kGenericSimsCallOpcode = 0x0001;
constexpr std::uint16_t kRandomNumberOpcode = 0x0008;
constexpr std::uint16_t kBreakPointOpcode = 0x000F;
constexpr std::uint16_t kFindLocationForOpcode = 0x0010;
constexpr std::uint16_t kSnapOpcode = 0x002E;
constexpr std::uint16_t kSnapIntoOpcode = 0x0071;
constexpr std::uint16_t kReachPutOpcode = 0x0074;
// Animation list 0x80 names a clip by the Sim's age (see specialAnimationName).
constexpr std::uint8_t kSpecialAnimationList = 0x80;
constexpr std::uint16_t kSetToNextOpcode = 0x001F;
constexpr std::uint16_t kSetMotiveChangeOpcode = 0x001D;
constexpr std::uint16_t kWantSatisfyOpcode = 0x007C;
constexpr std::uint16_t kOnTimerOpcode = 0x007A;
constexpr std::uint16_t kMessageOpcode = 0x0077;
constexpr std::uint16_t kGetDirectionToOpcode = 0x000C;
constexpr std::uint16_t kTurnBodyTowardsOpcode = 0x0016;
constexpr std::uint16_t kGoToRoutingSlotOpcode = 0x002D;
constexpr std::uint16_t kGoToRelativePositionOpcode = 0x001B;
constexpr std::size_t kRouteResultPersonData = 0x3E;
// What a planned route leaves in the Sim's person data: the slot's owner, the slot as named (1000 and
// up for a global slot), and the joint of the slot whose spot was reached (-1 for none).
constexpr std::size_t kRouteOwnerPersonData = 0x28, kRouteSlotPersonData = 0x25, kRouteJointPersonData = 0x26;
// Where a seated Sim's route starts: the number of the spot by the seat (-1 for none), which its Stand
// tree tries first, and the part of the seat it belongs to (0 for none).
constexpr std::size_t kRouteStartSlotPersonData = 0x37, kRouteStartObjectPersonData = 0xB3;
constexpr std::int16_t kPreRouteFailed = 11, kPostRouteFailed = 12;
// Route stretches shorter than this don't turn a walking Sim.
constexpr float kWalkSliver = 0.01f;
// Facings closer than this (radians) need no turn. Route points closer than this (tiles) are one.
constexpr float kSameHeading = 1e-4f;
constexpr float kSamePoint = 1e-4f;
constexpr std::uint16_t kGetDistanceToOpcode = 0x000B;
constexpr std::uint16_t kPushInteractionOpcode = 0x000D;
constexpr std::uint16_t kAlterBudgetOpcode = 0x0019;
constexpr std::uint16_t kIdleForInputOpcode = 0x0011;
constexpr std::uint16_t kNotifyOutOfIdleOpcode = 0x0031;
constexpr std::uint16_t kActionStringOpcode = 0x0032;
constexpr std::uint16_t kManageInventoryOpcode = 0x0033;
constexpr std::uint16_t kLuaScriptOpcode = 0x007E;
constexpr std::uint16_t kAnimateObjectOpcode = 0x0069;
constexpr std::uint16_t kAnimateSimOpcode = 0x006A;
constexpr std::uint16_t kAnimateOverlayOpcode = 0x006B;
constexpr std::uint16_t kAnimateStopOpcode = 0x006C;
constexpr std::uint16_t kLookAtOpcode = 0x006E;
constexpr std::uint16_t kStopAllSoundsOpcode = 0x0030;
constexpr std::uint16_t kAssignLocomotionOpcode = 0x0072;
constexpr std::uint16_t kDebugOpcode = 0x0073;
constexpr std::uint16_t kEffectOpcode = 0x0070;
constexpr std::uint16_t kCinematicOpcode = 0x007B;
constexpr std::uint8_t kCinematicIndexInVariable = 0x10;
constexpr std::uint16_t kChangeLightOpcode = 0x006F;
constexpr std::uint16_t kLightNameTable = 0x8E;
constexpr std::uint16_t kFindBestObjectOpcode = 0x000E;
constexpr std::uint16_t kFindBestInteractionOpcode = 0x0003;
constexpr std::uint16_t kGosubFoundActionOpcode = 0x001E;
constexpr std::uint16_t kRunFunctionalTreeOpcode = 0x0014;
constexpr std::uint16_t kActionStringTable = 0x12E;
constexpr std::size_t kDirectionField = 0x01;
// A placed object takes diagonal facings only with this definition field 0 and object data under 2.
constexpr std::uint16_t kNoDiagonalFacingField = 0x0A;
constexpr std::size_t kFacingRuleField = 0x17;
// Object data whose bit 0x40 Idle for Input sets while interactions are waiting.
constexpr std::size_t kIdleFlagsField = 0x08;
constexpr std::int16_t kInteractionsWaitingBit = 0x40;
// Where Push Interaction reports why it failed (object data "primitive result").
constexpr std::size_t kPrimitiveResultField = 0x34;
constexpr std::size_t kPriorityPersonData = 0x21;
constexpr std::size_t kInteractionAutonomousPersonData = 0xA6;
// 1 while the Sim is on a route.
constexpr std::size_t kOnRoutePersonData = 0x27;
// Scripts set it to hold back interruptions (see interruptPending). Starting an interaction clears it.
constexpr std::size_t kHoldInterruptsPersonData = 0x47;
// The running interaction's link number, or that of the blank one between two.
constexpr std::size_t kCurrentLinkPersonData = 0x6D;
// "Interactions Linked Deleted": 1 once an interaction linked with the running one has ended (see
// dropLinkedInteractions), 0 again when an interaction starts.
constexpr std::size_t kLinkedDeletedPersonData = 0x6E;
// Autonomy's choice: the object (person data) and the interaction number (object data).
constexpr std::size_t kBestActionObjectPersonData = 0x35;
constexpr std::size_t kTreeTableEntryField = 0x14;
// How many interactions and sub-interactions may wait for Push Interaction to add another.
constexpr std::size_t kMaxQueuedInteractions = 7;
constexpr std::size_t kMaxQueuedSubInteractions = 5;
// The Sim's semi-attribute 0x22, "Carry Flags": not 0 while it carries something.
constexpr std::size_t kCarryFlagsSemiAttribute = 0x22;
// Continuations skip the game's limits. A safety limit of ours keeps a pushing loop from
// growing the queue without end.
constexpr std::size_t kMaxQueuedWithContinuations = 64;
// Interaction table line flag: the queue shows the interaction nested.
constexpr std::uint32_t kNestedInteractionFlag = 0x8000;
// Interaction table flag: as a sub-interaction it ends the Sim's motive changes.
constexpr std::uint32_t kEndsMotiveChangesFlag = 0x80000;
// Interaction table line flag: it runs at once instead of waiting in the queue.
constexpr std::uint32_t kRunAtOnceInteractionFlag = 0x4;
// The first waiting interaction, as the game shows it to scripts ("cn: Next Queued Interaction ...").
constexpr std::size_t kNextQueuedIndexPersonData = 0x2D;
constexpr std::size_t kNextQueuedContinuationPersonData = 0x48;
constexpr std::size_t kNextQueuedObjectPersonData = 0x4F;
// The interaction running on my stack ("ci: Current ..."), and the "Running" pair, which names the
// running sub-interaction while there is one (see noteSubQueue).
constexpr std::size_t kCurrentIndexPersonData = 0x15;
constexpr std::size_t kCurrentObjectPersonData = 0x50;
// Whether the line of the interaction that started last is joinable. Its end leaves this as it was.
constexpr std::size_t kCurrentJoinablePersonData = 0xA4;
constexpr std::size_t kRunningIndexPersonData = 0x66;
constexpr std::size_t kRunningObjectPersonData = 0x67;
// The object of the running sub-interaction ("ci: Sub Queue ..."), 0 once it ends.
constexpr std::size_t kSubQueueObjectPersonData = 0x9D;
// The sub-queue as scripts see it (see noteSubQueue).
constexpr std::size_t kSubQueueCountPersonData = 0x1A;
constexpr std::size_t kSubQueueMasterObjectPersonData = 0x4B;
constexpr std::size_t kSubQueueMasterIndexPersonData = 0x4C;
constexpr std::size_t kNextSubIndexPersonData = 0x4D;
constexpr std::size_t kNextSubObjectPersonData = 0x4E;
// Global 0x23: parental control is on.
constexpr std::size_t kParentalControlGlobal = 0x23;
// A level counts as this many tiles in distances.
constexpr float kLevelHeight = 10.0f;
// OBJD field a category want compares with an object's.
constexpr std::size_t kWantCategoryField = 0x2F;
// Set Motive Change rates are per Sim hour. The game keeps them per tick (1,800 ticks an hour).
constexpr float kTicksPerSimHour = 1800.0f;
constexpr std::uint16_t kCreateObjectOpcode = 0x002A;
constexpr std::uint16_t kRunTreeByNameOpcode = 0x001C;
constexpr std::uint16_t kRelationshipOpcode = 0x001A;
constexpr std::uint32_t kTestTokenGuid = 0x4C7CAB2B;
constexpr std::uint16_t kRemoveObjectOpcode = 0x0012;
constexpr std::uint16_t kAlwaysTrueOpcode = 0x000A;
constexpr std::uint16_t kMakeNewCharacterOpcode = 0x0013;
constexpr int kYoungAdultAgeFlag = 0x40;
constexpr std::size_t kNewAgePersonData = 0x3A, kYoungAdultPersonData = 0xAF;
// Make New Character flags (byte 9).
constexpr std::uint8_t kNewCharacterChild = 0x01;         // a child of two parents
constexpr std::uint8_t kNewCharacterParent1Neighbor = 0x02;  // parent 1 is a neighbor id, else an object
constexpr std::uint8_t kNewCharacterParent2Neighbor = 0x04;
constexpr std::uint8_t kNewCharacterTemplateInTemps = 0x08;
constexpr std::uint8_t kNewCharacterTemplateFromToken = 0x10;
constexpr std::uint8_t kNewCharacterOutfit = 0x40;         // clothes from an outfit object
constexpr std::uint8_t kNewCharacterOutfitInTemps = 0x80;  // its GUID in temps 2 and 3, else bytes 10 to 13
constexpr std::uint8_t kRemoveReturnImmediately = 0x01;
constexpr std::uint8_t kRemoveSparesOthers = 0x02;
// Objects the game refuses to remove (a fixed list).
constexpr std::uint32_t kProtectedGuids[] = {
    0xCC7B08F8, 0x6C7B0905, 0xCC203477, 0x865A6812, 0x81E6BEF9, 0xD20C0AEE, 0x39CCF441,
};
constexpr std::uint8_t kTestOriginalGuid = 0x01;
constexpr std::uint8_t kTestNeighborId = 0x02;
constexpr std::size_t kOriginalGuidLow = 0x46;
constexpr std::size_t kOriginalGuidHigh = 0x47;
constexpr std::uint8_t kTestGuidExists = 0x04;
constexpr std::uint8_t kRelationshipFailIfMissing = 0x01;
constexpr std::uint8_t kRelationshipNeighborIds = 0x02;
constexpr std::uint8_t kRelationshipWrite = 0x04;
constexpr std::uint8_t kRelationshipOnlyA = 0x08;
constexpr std::uint16_t kRoomAmbientLight = 0;
constexpr std::uint16_t kRoomOutside = 1;
constexpr std::uint16_t kRoomLevel = 2;
constexpr std::uint16_t kRoomArea = 3;
constexpr std::uint16_t kRoomPool = 4;
constexpr std::uint16_t kRoomWindows = 5;
constexpr std::uint16_t kRoomGreenhouse = 6;
constexpr std::int16_t kWindowCategory = 22;  // object data 0x3B
constexpr std::uint16_t kRoomLayer1 = 7;
constexpr std::uint8_t kRunInMyStack = 0x00;
constexpr std::uint8_t kRunInStackObjectsStack = 0x01;
constexpr std::uint8_t kPushOntoMyStack = 0x02;
constexpr std::uint8_t kRunTypeTreeFromTemps = 0x03;
constexpr std::uint16_t kTreeNameTable = 0x12F;

constexpr std::uint8_t kPlaceInFrontOfMe = 0x00;
constexpr std::uint8_t kPlaceOnTopOfMe = 0x01;
constexpr std::uint8_t kPlaceInMyHand = 0x02;
constexpr std::uint8_t kPlaceInFrontOfStackObject = 0x03;
constexpr std::uint8_t kPlaceInStackObjectSlot = 0x04;
constexpr std::uint8_t kPlaceInSlotOfObjectInTemp0 = 0x0A;
constexpr std::uint8_t kPlaceUnderneathMe = 0x05;
constexpr std::uint8_t kPlaceOutOfWorld = 0x06;
constexpr std::uint8_t kPlaceBesideMe = 0x09;
constexpr std::uint8_t kPlaceBelowObjectInParam0 = 0x07;
constexpr std::uint8_t kPlaceBelowObjectInLocal = 0x08;
constexpr std::uint8_t kCreateDoNotDuplicate = 0x01;
constexpr std::uint8_t kCreatePassObjectIds = 0x02;
constexpr std::uint8_t kCreateFromNeighbor = 0x04;
constexpr std::uint8_t kCreateFailIfTileOccupied = 0x08;
constexpr std::uint8_t kCreatePassTemp0 = 0x10;
constexpr std::uint8_t kCreateFaceLikeStackObject = 0x20;
constexpr std::uint8_t kCreateFromInventoryToken = 0x40;
constexpr std::uint8_t kCreateGuidFromTemps = 0x80;
constexpr std::uint8_t kCreateCopyMaterials = 0x02;
constexpr std::uint16_t kTemplateObjectType = 0x10;
constexpr std::uint16_t kNotCreatableObjectType = 0x11;
constexpr std::uint16_t kTestObjectTypeOpcode = 0x0020;
constexpr std::uint16_t kArrayOperationOpcode = 0x0076;
constexpr std::uint16_t kRefreshOpcode = 0x0007;
constexpr std::uint16_t kFindWorstMotivesOpcode = 0x0021;
constexpr std::uint16_t kTestSimInteractingWithOpcode = 0x0025;
constexpr std::uint16_t kFollowSimOpcode = 0x007D;
constexpr std::uint16_t kChangeMaterialOpcode = 0x006D;
constexpr std::uint16_t kSoundEventOpcode = 0x0017;
constexpr std::uint16_t kRayTraceOpcode = 0x0078;
constexpr std::uint16_t kChangeOutfitOpcode = 0x0079;
constexpr std::uint16_t kAgeOpcode = 0x0075;
constexpr std::uint16_t kDialogOpcode = 0x0024;
constexpr std::uint16_t kCameraControlOpcode = 0x0023;
constexpr std::uint16_t kUiEffectOpcode = 0x0022;
// Dialog types (byte 5).
constexpr std::uint8_t kMessage = 0x00;
constexpr std::uint8_t kYesNo = 0x01;
constexpr std::uint8_t kYesNoCancel = 0x02;
constexpr std::uint8_t kMessageNoTimeout = 0x04;
constexpr std::uint8_t kSitterPicker = 0x05;
constexpr std::uint8_t kPhoneInvite = 0x06;
constexpr std::uint8_t kSimList = 0x07;
constexpr std::uint8_t kTextNotification = 0x08;
constexpr std::uint8_t kStopNotification = 0x09;
constexpr std::uint8_t kModifyNotification = 0x0A;
constexpr std::uint8_t kMagazineRack = 0x0B;
constexpr std::uint8_t kBuyJewelry = 0x0C;
constexpr std::uint8_t kVideoGameRack = 0x0D;
constexpr std::uint8_t kBuyGroceries = 0x0E;
constexpr std::uint8_t kBuyClothes = 0x10;
constexpr std::uint8_t kPlanOutfit = 0x11;
constexpr std::uint8_t kTutorialTasks = 0x12;
constexpr std::uint8_t kTryOn = 0x14;
constexpr std::uint8_t kChangeAppearance = 0x15;
constexpr std::uint8_t kTutorialNext = 0x16;
constexpr std::uint8_t kSetBabyName = 0x17;
constexpr std::uint8_t kChooseAspiration = 0x18;
constexpr std::uint8_t kTutorialNextModal = 0x19;
constexpr std::uint8_t kChangeMajor = 0x1A;
constexpr std::uint8_t kPayReaper = 0x1B;
constexpr std::uint8_t kAppendNotification = 0x1C;
constexpr std::uint8_t kGraveDestinationPicker = 0x1D;
constexpr std::uint8_t kDestinationPicker = 0x1E;
constexpr std::uint8_t kPayMatchmaker = 0x1F;
constexpr std::uint8_t kGroups = 0x20;
constexpr std::uint8_t kPickGroup = 0x21;
constexpr std::uint8_t kChooseTurnOns = 0x22;
constexpr std::uint8_t kProductNaming = 0x23;
constexpr std::uint8_t kHireSims = 0x24;
constexpr std::uint8_t kCommunityLotShop = 0x25;
constexpr std::uint8_t kLotTransfer = 0x26;
constexpr std::uint8_t kOwnLotPicker = 0x27;
constexpr std::uint8_t kSetPrice = 0x28;
constexpr std::uint8_t kBusinessOutfit = 0x29;
constexpr std::uint8_t kBuyShopFood = 0x2A;
constexpr std::uint8_t kShopMagazineRack = 0x2B;
constexpr std::uint8_t kShopForJewelry = 0x2C;
constexpr std::uint8_t kShopVideoGameRack = 0x2D;
constexpr std::uint8_t kShopForClothes = 0x2E;
constexpr std::uint8_t kBusinessInfo = 0x2F;
constexpr std::uint8_t kSetWage = 0x30;
constexpr std::uint8_t kSuggestOutfit = 0x31;
constexpr std::uint8_t kJobOffer = 0x32;
constexpr std::uint8_t kRestaurantMenu = 0x33;
constexpr std::uint8_t kObjectTypePicker = 0x34;
constexpr std::uint8_t kCustomPainting = 0x35;
constexpr std::uint8_t kBuyCollar = 0x36;
constexpr std::uint8_t kGiveUpPet = 0x37;
constexpr std::uint8_t kAdoptPet = 0x38;
constexpr std::uint8_t kHint = 0x39;
constexpr std::uint8_t kMakeShopPet = 0x3A;
constexpr std::uint8_t kPetLook = 0x3B;
constexpr std::uint8_t kChangeBreed = 0x3C;
constexpr std::uint8_t kRegisterBreed = 0x3D;
constexpr std::uint8_t kCagePet = 0x3E;
constexpr std::uint8_t kStockFridge = 0x3F;
constexpr std::uint8_t kGiveGift = 0x40;
constexpr std::uint8_t kStockJuicer = 0x41;
constexpr std::uint8_t kLeftovers = 0x42;
constexpr std::uint8_t kVacationHomeShop = 0x43;
constexpr std::uint8_t kAnyLotPicker = 0x44;
constexpr std::uint8_t kTripPlanner = 0x45;
constexpr std::uint8_t kSimPicker = 0x46;
constexpr std::uint8_t kLodgingPicker = 0x47;
constexpr std::uint8_t kPhotoOrganizer = 0x48;
constexpr std::uint8_t kPhotoAlbum = 0x49;
constexpr std::uint8_t kVacationBenefits = 0x4A;
constexpr std::uint8_t kHoneymoonPlanner = 0x4C;
constexpr std::uint8_t kSewClothes = 0x4D;
constexpr std::uint8_t kSewCustom = 0x4E;
constexpr std::uint8_t kFoodContest = 0x4F;
constexpr std::uint8_t kCustomDraft = 0x50;
constexpr std::uint8_t kBugBox = 0x51;
constexpr std::uint8_t kSong = 0x52;
constexpr std::uint8_t kNovel = 0x53;
constexpr std::uint8_t kNaming = 0x54;
constexpr std::uint8_t kSpellbook = 0x55;
constexpr std::uint8_t kFindRoommate = 0x56;
constexpr std::uint8_t kCloseBox = 0x80;  // byte 7: a close box in place of OK (not shown yet)
// Pickers, which list the stack object's object arrays.
constexpr std::uint8_t kPickerDialogs[] = {0x05, 0x06, 0x07, 0x0B, 0x0C, 0x0D, 0x0F, 0x21, 0x33, 0x34, 0x46};
// The flags of an inventory token.
constexpr std::uint16_t kTokenShown = 0x1;
constexpr std::uint16_t kTokenMemory = 0x2;
constexpr std::uint16_t kTokenDeleted = 0x4;
// Whether an inventory shows the token as an item, so it is no memory and isn't marked for deletion.
inline bool isShownItem(const InventoryToken& token) {
    return (token.flags & (kTokenShown | kTokenMemory | kTokenDeleted)) == kTokenShown;
}
constexpr std::size_t kContainerData = 2;    // object data: the object it is held by
constexpr int kWindowObjectType = 9;          // OBJD type
constexpr std::uint16_t kSoundNameTable = 0x4132;
constexpr std::uint8_t kSoundFromStackObject = 0x02;  // byte 4
constexpr std::uint8_t kSoundStop = 0x40;
constexpr std::uint16_t kMaterialNameTable = 0x88;
constexpr std::uint16_t kMeshGroupNameTable = 0x87;
// Change Material flags (byte 2).
constexpr std::uint8_t kMeshGroupFromSource = 0x01;
constexpr std::uint8_t kMaterialGlobal = 0x02;
constexpr std::uint8_t kMaterialSemiGlobal = 0x04;
constexpr std::uint8_t kMaterialFromSource = 0x08;
constexpr std::uint8_t kMaterialIndexInTemp0 = 0x10;
constexpr std::uint8_t kMeshGroupIndexInTemp1 = 0x20;
constexpr std::uint8_t kMeshGroupGlobal = 0x40;
constexpr std::uint8_t kMeshGroupSemiGlobal = 0x80;
// Byte 13.
constexpr std::uint8_t kMaterialIsTvChannel = 0x01, kMaterialSnapshot = 0x02, kMaterialPortrait = 0x04, kMaterialPainting = 0x08,
                       kMaterialBooth = 0x10, kMaterialFile = 0x20;
// The motives Find 5 Worst Motives sorts, whatever its search type: energy, comfort, hunger, hygiene,
// bladder, environment, social, fun.
constexpr std::array<std::uint8_t, 8> kWorstMotiveCandidates{5, 6, 7, 8, 9, 0x0D, 0x0E, 0x0F};
constexpr std::size_t kWorstMotiveCount = 5;
// Array Operation operations (byte 1). Sorting: 0x0C puts the highest first, 0x0D the lowest first.
constexpr std::uint8_t kArrayClear = 0;
constexpr std::uint8_t kArraySize = 1;
constexpr std::uint8_t kArrayResize = 2;
constexpr std::uint8_t kArrayFill = 3;
constexpr std::uint8_t kArrayInsertFront = 4;
constexpr std::uint8_t kArrayInsertBack = 5;
constexpr std::uint8_t kArrayInsertAtIterator = 6;
constexpr std::uint8_t kArrayRemoveFront = 7;
constexpr std::uint8_t kArrayRemoveBack = 8;
constexpr std::uint8_t kArrayRemoveAtIterator = 9;
constexpr std::uint8_t kArrayFind = 10;
constexpr std::uint8_t kArraySwap = 11;
constexpr std::uint8_t kArraySortDescending = 12;
constexpr std::uint8_t kArraySortAscending = 13;

// Generic Sims Calls with no effect on simulation state: camera, UI, preloading and 3D sync. 0x3F sets how
// many frames the game still draws behind the loading screen.
constexpr std::uint8_t kNoOpGenericCalls[] = {
    0x01, 0x03, 0x18, 0x1E, 0x1F, 0x33, 0x3F,
};
// Hides the control panel while temp 0 isn't 0.
constexpr std::uint8_t kHideInterfaceGenericCall = 0x2C;
// Both float money over an object. 0x1C: temp 0 times temp 2 (0 counts as 1) over the object in temp 1. 0x48:
// temp 0 x 10000 + temp 1 over the object in temp 2.
constexpr std::uint8_t kShowMoneyTimesGenericCall = 0x1C;
constexpr std::uint8_t kShowMoneyGenericCall = 0x48;
// Draws the stack object's body again after its fitness changed.
constexpr std::uint8_t kNewBodyGenericCall = 0x2A;
// Generic calls not done yet: a werewolf's look (0x4D), 0x0C and 0x4B. No script of the game or known mod runs them.
constexpr std::uint8_t kMissingGenericCalls[] = {0x0C, 0x4B, 0x4D};
// Generic call 0x45 makes me a vampire, or for temp 0 = 0 takes it back (see toggleVampire).
constexpr std::uint8_t kToggleVampireGenericCall = 0x45;
// Generic call 0x1D waits for the character of the neighbor in temp 0 to load (see loadCharacter).
constexpr std::uint8_t kLoadCharacterGenericCall = 0x1D;
// Generic call 0x21 marks the stack object's route footprint as changed. The route world updates
// it before it is next used. True.
constexpr std::uint8_t kUpdateFootprintGenericCall = 0x21;

// Generic call 0x41 starts the global "Init - Object" tree. The game sets the object's default
// data itself and returns true, skipping the tree's own (older) steps (see initObjectDefaults).
constexpr std::uint8_t kInitObjectGenericCall = 0x41;
// Generic call 0x40 sets the clock from temps 0-5 (see setClock). True.
constexpr std::uint8_t kSetClockGenericCall = 0x40;
constexpr std::uint8_t kOkToIdleHereGenericCall = 0x2B;
constexpr std::uint8_t kSetGameSpeedGenericCall = 0x12;
constexpr std::uint8_t kWallInFrontGenericCall = 0x34;
// Generic call 0x2E gives the Sim a hair override (baldness, bad hair) worn in place of its own in
// the outfits that hair is made for. 0x2F takes it off.
constexpr std::uint8_t kSetHairOverrideGenericCall = 0x2E;
constexpr std::uint8_t kClearHairOverrideGenericCall = 0x2F;
// Generic call 0x35 puts a face overlay (a vampire's pale face, a witch's) on the stack object's face
// or takes it off, as the appearance editor would.
constexpr std::uint8_t kSetFaceOverrideGenericCall = 0x35;
// Generic call 0x3C sets a Sim's skin: its own from its DNA for temp 0 = 0, else one a text names
// (alien or zombie skin).
constexpr std::uint8_t kSetSkinGenericCall = 0x3C;
// Generic call 0x47 overrides the interaction table of the object in temp 0 with instance temp 1 of
// the group kind in temp 2 (see overrideTreeTable). False, changing nothing, while a Sim uses the
// object (object data 0x3E above 0) or when the table in use stays the same.
constexpr std::uint8_t kOverrideTreeTableGenericCall = 0x47;
// Generic call 0x49: the object whose id is in temp 0 reads the walls around it again (see
// updateWallAdjacency). Always true.
constexpr std::uint8_t kWallAdjacencyGenericCall = 0x49;
constexpr std::uint8_t kLookToggleGenericCall = 0x4E;
// Generic calls 0x36-0x3A on the want slots of the neighbor in temp 0: 0x36 adds a want slot, 0x37
// a fear slot, 0x38 a hold. 0x39 sets the game's 4 wants, 3 fears and 1 hold. 0x3A reads the three
// counts into temps 1-3.
constexpr std::uint8_t kAddWantSlotGenericCall = 0x36;
constexpr std::uint8_t kReadWantSlotsGenericCall = 0x3A;
constexpr std::uint8_t kAddToFamilyGenericCall = 0x04;
constexpr std::uint8_t kRemoveFromFamilyGenericCall = 0x06;
constexpr std::uint8_t kUnlinkCharacterGenericCall = 0x26;
// Generic calls 0x0A and 0x0B turn Build and Buy mode off and back on for the object running them.
// Always true.
constexpr std::uint8_t kDisableBuildBuyGenericCall = 0x0A;
// Generic call 0x25 asks for the lot to be shown, as its loading is over. True.
constexpr std::uint8_t kShowLotGenericCall = 0x25;
constexpr std::uint8_t kEnableBuildBuyGenericCall = 0x0B;
// Generic call 0x0D "abort interactions": every Sim but the stack object forgets the stack object,
// as when it is deleted, and drops or resets what it was doing with it. Always true.
constexpr std::uint8_t kAbortInteractionsGenericCall = 0x0D;
// Generic call 0x1B "Count Community Lots": temp 0 becomes the number of the neighborhood's lots
// whose description says type 1, a community lot. Always true.
constexpr std::uint8_t kCountCommunityLotsGenericCall = 0x1B;
// Generic calls 0x1A and 0x50 "go to lot": while lot changes are allowed, ask to go to the lot in
// temp 1 of the neighborhood in temp 0 (0 for the current one) and set temp 2 to 1, else temp 2 is
// -1 (see World::requestTravel). The two are the same. Always true.
constexpr std::uint8_t kGoToLotGenericCall = 0x1A;
constexpr std::uint8_t kGoToLotAlsoGenericCall = 0x50;
// Generic call 0x14 "go home": the same for the home lot of the family in temp 0 (1 to 31999).
constexpr std::uint8_t kGoHomeGenericCall = 0x14;
// Generic call 0x28 moves the counts behind "lot changes allowed" and "lot may be saved" up by 1
// when temp 0 is not 0, else down by 1. Always true.
constexpr std::uint8_t kEnableTransitionsGenericCall = 0x28;
// Generic call 0x00 "Exit Lot" leaves the lot for the neighborhood whose id is in temp 0, in the
// shipped scripts the lot's own (see World::requestExitLot). Always true.
constexpr std::uint8_t kExitLotGenericCall = 0x00;
// Generic call 0x51 (the beach collectibles' dig loop) gives the household of the Sim in temp 0 the
// pieces temp 1 and temp 2 (none for -1) of the jewelry found on a beach (see World::beachJewelry).
// Always false.
constexpr std::uint8_t kGiveBeachJewelryGenericCall = 0x51;
constexpr std::uint8_t kFailedSurgeryGenericCall = 0x3B;
// Generic call 0x43 asks the Sim of the neighbor in temp 0 to pause along its route (see
// Execution::pauseOnRoute). True only while that Sim is walking a route.
constexpr std::uint8_t kPauseAlongRouteGenericCall = 0x43;
// Generic call 0x2D "Copy Last Name": the stack object's Sim takes the surname of the Sim in temp 0.
constexpr std::uint8_t kCopyLastNameGenericCall = 0x2D;
// Generic call 0x23 "Get Zoning Type": temp 1 becomes the lot type of the placed lot in temp 0 (0
// residential, 1 community, 2 dorm and so on), or -1 for no such lot. Always true.
constexpr std::uint8_t kZoningTypeGenericCall = 0x23;
// Generic call 0x30 "Get Remapped Neighbor Id": temp 1 becomes what the lot's neighbor id remap
// table maps the neighbor id in temp 0 to (its low 16 bits), or -1. Always true.
constexpr std::uint8_t kRemappedNeighborIdGenericCall = 0x30;
// Generic call 0x31: whether the stack object would still pass the placement test where it stands
// with footprint index (object data 9) temp 0. True when that is already its footprint index. Chairs
// ask it before a sectional changes footprint.
constexpr std::uint8_t kFitsWithFootprintGenericCall = 0x31;
// Generic call 0x20, "Get Outfits Information": temp 1 = 1 when the object in temp 3 has a whole
// outfit in the outfit category in temp 0, else 0. Always true.
constexpr std::uint8_t kOutfitsInformationGenericCall = 0x20;
constexpr std::size_t kFootprintIndexField = 0x09;
// Generic call 0x27 does to a Sim's wants what temp 0 asks: mine for 0-9 with a value in temp 1, or
// those of the neighbor in temp 1 for 10 and up with a value in temp 2 (see recalcWants). Always true.
constexpr std::uint8_t kRecalcWantsGenericCall = 0x27;
// Generic call 0x17 ends the family tie between the neighbors in temps 0 and 1 (a broken engagement
// or a divorce). Each must be a neighbor. Always true.
constexpr std::uint8_t kRemoveFamilyTieGenericCall = 0x17;
// Generic Sims Call 0x15 "Add Child to Family Relationship Array": the neighbor in temp 0 becomes the
// child of the neighbor in temp 1 (World::setFamilyTie). Always true.
constexpr std::uint8_t kAddChildGenericCall = 0x15;
// Generic Sims Call 0x02 makes the stack object the queue icon of my running interaction, as the
// Come And See objects' "Set Icon" shows the thing to come and see (see setIconToStackObject).
constexpr std::uint8_t kSetIconGenericCall = 0x02;
// Generic Sims Call 0x19 "Set Selected Sim" gives control (global 3) to the Sim in temp 0 (see
// setSelectedSim). Always true.
constexpr std::uint8_t kSetSelectedSimGenericCall = 0x19;
// Generic Sims Call 0x22: temp 2 becomes the distance in neighborhood tiles between the lots in temps
// 0 and 1 (see lotDistance). Always true.
constexpr std::uint8_t kLotDistanceGenericCall = 0x22;
// Generic Sims Call 0x3E reads or sets the funds of the family in temp 0, scaled by the percent in
// temp 4 (see familyFunds). Always true.
constexpr std::uint8_t kFamilyFundsGenericCall = 0x3E;
// Generic Sims Call 0x32 gives a share of the funds or worth of the neighbor in temp 1's family in
// temps 3 and 4 (see neighborFamilyShare). Always true.
constexpr std::uint8_t kNeighborFamilyShareGenericCall = 0x32;

// A neighbor's first and last name: its character's catalog strings, lines 0 and 2, or the names
// given while playing. None for an unknown neighbor.
std::optional<std::array<std::string, 2>> neighborNames(const World& world, CodeSource& code, std::int16_t id);

// The first interaction waiting in the Sim's main queue, or null. The game keeps sub-interactions
// (nested) in a queue of their own.
inline const QueuedInteraction* firstMainQueued(const SimObject& sim) {
    const auto it = std::find_if(sim.queue.begin(), sim.queue.end(), [](const QueuedInteraction& q) { return !q.nested; });
    return it != sim.queue.end() ? &*it : nullptr;
}

// Called whenever a Sim's queue changes.
inline void noteNextQueued(SimObject& sim) {
    const QueuedInteraction* next = firstMainQueued(sim);
    sim.personData[kNextQueuedIndexPersonData] = next ? static_cast<std::int16_t>(next->index) : 0;
    sim.personData[kNextQueuedContinuationPersonData] = next && next->continuation ? 1 : 0;
    sim.personData[kNextQueuedObjectPersonData] = next ? next->object : 0;
}

// The sub-queue's person data, kept as the game keeps them when a sub-interaction is queued, starts
// or is taken out: 0x1A how many wait, 0x4D/0x4E the index and object of the first, 0x4B/0x4C the
// object and index of the running interaction, and 0x66/0x67 those of the running sub-interaction,
// else of the running interaction. Scripts wait on 0x4E to start a sub-interaction.
inline void noteSubQueue(SimObject& sim) {
    const auto nested = [](const QueuedInteraction& q) { return q.nested; };
    const auto first = std::find_if(sim.queue.begin(), sim.queue.end(), nested);
    auto& pd = sim.personData;
    pd[kSubQueueCountPersonData] = static_cast<std::int16_t>(std::count_if(sim.queue.begin(), sim.queue.end(), nested));
    pd[kNextSubIndexPersonData] = first != sim.queue.end() ? static_cast<std::int16_t>(first->index) : 0;
    pd[kNextSubObjectPersonData] = first != sim.queue.end() ? first->object : 0;
    pd[kSubQueueMasterObjectPersonData] = sim.running ? sim.running->object : 0;
    pd[kSubQueueMasterIndexPersonData] = sim.running ? static_cast<std::int16_t>(sim.running->index) : 0;
    const Boxed<QueuedInteraction>& shown = sim.runningSub ? sim.runningSub : sim.running;
    pd[kRunningIndexPersonData] = shown ? static_cast<std::int16_t>(shown->index) : 0;
    pd[kRunningObjectPersonData] = shown ? shown->object : 0;
}

// Whether something should interrupt what the Sim does: its running interaction or sub-interaction
// was cancelled, or the first one waiting in the main queue has a higher priority than the Sim's
// Priority (person data 0x21). Person data 0x47 set holds everything back.
inline bool interruptPending(const SimObject& sim) {
    if (sim.personData[kHoldInterruptsPersonData] != 0) {
        return false;
    }
    if ((sim.runningSub && sim.runningSub->cancelled) || (sim.running && sim.running->cancelled)) {
        return true;
    }
    const QueuedInteraction* next = firstMainQueued(sim);
    return next != nullptr && sim.personData[kPriorityPersonData] < next->priority;
}

// A Sim shares the urgency of the Sim its interaction is with.
inline bool urgentWaiting(World& world, const SimObject& sim, bool asksPartner = true) {
    constexpr std::int16_t kUsualPriority = 50;
    if (!sim.running) {
        return false;
    }
    if (asksPartner) {
        const SimObject* partner = world.find(sim.running->icon());
        if (partner != nullptr && partner != &sim && partner->isPerson() && urgentWaiting(world, *partner, false)) {
            return true;
        }
    }
    const QueuedInteraction* next = firstMainQueued(sim);
    return next != nullptr ? next->priority > kUsualPriority && sim.running->priority <= kUsualPriority : sim.running->cancelled;
}

// Called when an interaction starts (its index and object) and when it ends (0, 0).
inline void noteCurrentInteraction(SimObject& sim, std::int16_t index, std::int16_t object) {
    sim.personData[kCurrentIndexPersonData] = index;
    sim.personData[kCurrentObjectPersonData] = object;
    sim.personData[kRunningIndexPersonData] = index;
    sim.personData[kRunningObjectPersonData] = object;
}

// The running pair names the interaction again.
inline void endSubInteraction(SimObject& sim) {
    sim.runningSub.reset();
    sim.personData[kSubQueueObjectPersonData] = 0;
    sim.personData[kRunningIndexPersonData] = sim.personData[kCurrentIndexPersonData];
    sim.personData[kRunningObjectPersonData] = sim.personData[kCurrentObjectPersonData];
}

// While an interaction (not a sub-interaction) runs, my "Priority" and "Interaction Autonomous"
// person data hold its priority and whether it is autonomous. Both are 0 once it is over.
inline void notePriority(SimObject& sim, const QueuedInteraction* running) {
    sim.personData[kPriorityPersonData] = running ? running->priority : std::int16_t{0};
    sim.personData[kInteractionAutonomousPersonData] = running && running->markedAutonomous ? 1 : 0;
    if (running) {
        constexpr std::uint32_t kJoinable = 0x2;
        sim.personData[kCurrentJoinablePersonData] = (running->lineFlags & kJoinable) ? 1 : 0;
    }
}

// Makes `interaction` the one the Sim runs, its name and icon the action string and icon. One that
// is not linked takes its link number from the simulator's id counter (`globals`) as it starts,
// and drops only itself. A linked one keeps the numbers its link gave it.
inline void startRunning(SimObject& sim, const QueuedInteraction& interaction, std::span<std::int16_t> globals) {
    sim.leaveInteraction();
    if (interaction.object != 0) {
        sim.personData[kOnRoutePersonData] = 0;
    }
    sim.running = interaction;
    sim.blankId = 0;  // the next blank gets an id of its own
    if (sim.running->linkId == 0) {
        sim.running->linkId = nextSimulatorId(globals);
        sim.running->linkedId = sim.running->linkId;
    }
    sim.personData[kCurrentLinkPersonData] = static_cast<std::int16_t>(sim.running->linkId);
    sim.personData[kHoldInterruptsPersonData] = 0;
    sim.personData[kLinkedDeletedPersonData] = 0;
    sim.actionString = interaction.name;
    sim.actionIconObject = interaction.icon();
    sim.actionIconGuid = interaction.iconGuid;
    sim.actionIconIndex = interaction.iconIndex;
}

// What generic call 0x41 sets on the object running it.
inline void initObjectDefaults(SimObject& me) {
    auto& d = me.data;
    d[0x28] = static_cast<std::int16_t>(d[0x28] | 0x2020);  // flag field 2: flags 6 and 14
    d[0x2A] = static_cast<std::int16_t>(d[0x2A] | 0x0003);  // placement flags 1 and 2
    d[0x2B] = static_cast<std::int16_t>(d[0x2B] | 0x000A);  // movement flags 2 and 4
    d[0x04] = static_cast<std::int16_t>(d[0x04] | 0x0001);  // allowed height flags
    d[0x17] = 2;                                            // rotation notches
    d[0x1E] = 0;                                            // room placement
    d[0x31] = 1;                                            // trash units
    d[0x4E] = 5;                                            // look at score
}

constexpr std::uint8_t kSearchObject = 0x00;
constexpr std::uint8_t kSearchPerson = 0x01;
constexpr std::uint8_t kSearchNonPerson = 0x02;
constexpr std::uint8_t kSearchObjectOfType = 0x04;
constexpr std::uint8_t kVerifyStackObject = 0x1A;
constexpr std::uint8_t kVerifyNeighborInStackObject = 0x1D;
constexpr std::uint8_t kVerifySimInStackObject = 0x1E;
constexpr std::uint8_t kSearchAnySpecies = 0x28;
constexpr std::uint8_t kSearchNonHuman = 0x29;
// Search 0x0C: objects whose category (object data 0x3B) equals temp 0. Search 0x06 does the same with the
// running tree's param 0.
constexpr std::uint8_t kSearchCategoryInTemp0 = 0x0C;
constexpr std::uint8_t kSearchCategoryInParam0 = 0x06;
constexpr std::size_t kCategoryField = 0x3B;
// Search 0x19: objects in the room in temp 0 (object data 0x1D).
constexpr std::uint8_t kSearchObjectInRoomInTemp0 = 0x19;
// Search 0x21 "Hauntable Object": objects whose OBJD field 0x1C is nonzero.
constexpr std::uint8_t kSearchUsesWaterOrPower = 0x1B;
constexpr std::uint8_t kSearchHauntable = 0x21;
// Search 0x25: objects of the want category in temp 0 (OBJD field 0x2F).
constexpr std::uint8_t kSearchWantCategoryInTemp0 = 0x25;
constexpr std::uint8_t kSearchSpecies1Or2 = 0x2A;
constexpr std::uint8_t kSearchSpecies1 = 0x2B;
constexpr std::uint8_t kSearchSpecies2 = 0x2C;
constexpr std::uint8_t kSearchSpecies3 = 0x2D;

// Person data the species searches test (0 = human).
constexpr std::size_t kSpeciesPersonData = 0xBA;
// Searches skip objects with bit 0x1 or 0x4 set in object data 0x38, or with a non-zero object
// data 0x6B. Set to Next flag bits 0 and 2 turn these filters off.
constexpr std::size_t kSearchSkipFlagsField = 0x38;
constexpr std::size_t kSearchSkipField = 0x6B;
// Search 0x08: objects on the same tile. A target on a fence post (bit 0x2000 of object data 0x2A) is
// an error, as it stands on no tile (see standsOnTile).
constexpr std::uint8_t kSearchSameTile = 0x08;
constexpr std::size_t kSameTileRefusedField = 0x2A;
// Search 0x03: the parts of a multi-tile object, which all hold the lead object's id in object
// data 0x13.
constexpr std::uint8_t kSearchMultiTilePart = 0x03;
// Search 0x12: like 0x04, with the GUID in temps 0 (low) and 1 (high).
constexpr std::uint8_t kSearchObjectOfTypeInTemps = 0x12;
// Search 0x09: the objects next to the object in a local, in the same room (object data 0x1D).
constexpr std::uint8_t kSearchAdjacent = 0x09;
// Searches 0x15 parents, 0x16 siblings, 0x17 children and 0x1F spouse of the neighbor in temp 0, from
// the family ties record.
constexpr std::uint8_t kSearchParents = 0x15, kSearchSiblings = 0x16, kSearchChildren = 0x17, kSearchSpouse = 0x1F;
// Search 0x1C: neighbors the neighbor in temp 0 is family to (relationship variable 3).
constexpr std::uint8_t kSearchFamilyTie = 0x1C;
constexpr std::size_t kFamilyTieRelationship = 3;
// Search 0x24: neighbors toward whom the neighbor in temp 0's relationship variable 1 (its flags) has
// any bit of temp 1.
constexpr std::uint8_t kSearchRelationshipFlags = 0x24;
// Search 0x23: neighbors toward whom the neighbor in temp 0's relationship variable 0 (daily) is above
// temp 1.
constexpr std::uint8_t kSearchRelationshipAbove = 0x23;
// Search 0x27: neighbors the Relationships panel of the neighbor in temp 0 wouldn't list (see
// nextUnlistedNeighbor).
constexpr std::uint8_t kSearchUnlistedNeighbor = 0x27;
constexpr std::uint8_t kSearchObjectTypeByFields = 0x26;
// Search 0x10, "vehicle": objects of OBJD type 0x0D or 0x12.
constexpr std::uint8_t kSearchVehicle = 0x10;
// Search 0x20, "Owner of Object": ids toward whom the object in temp 0 holds relationship variable
// 1 of at least temp 1.
constexpr std::uint8_t kSearchObjectOwner = 0x20;
constexpr std::uint8_t kSearchAllRound = 0x22;
// Search 0x0E: the job object of the Sim in the target, whose GUID is person data 0x5A (high) and
// 0x59 (low).
constexpr std::uint8_t kSearchJobObject = 0x0E;
constexpr std::size_t kJobGuidHighPersonData = 0x5A, kJobGuidLowPersonData = 0x59;
// Search 0x0B: the next lot id (see nextLot).
constexpr std::uint8_t kSearchLot = 0x0B;
constexpr std::uint8_t kSearchNearPerson = 0x0D;
constexpr std::uint8_t kSearchNextLinked = 0x13;
constexpr std::uint8_t kSearchPreviousLinked = 0x14;
// Search 0x0F: the job object of the neighbor in the target (see neighborJobObject).
constexpr std::uint8_t kSearchNeighborJobObject = 0x0F;
constexpr std::size_t kRelationshipFlagsVariable = 1;
constexpr std::size_t kRoomDataField = 0x1D;
// Search 0x18: the objects in my view (objectsInView), with my temp 0 as the range. Sims only.
constexpr std::uint8_t kSearchInView = 0x18;
// Searches that walk the neighborhood's neighbor ids instead of objects, by species.
constexpr std::uint8_t kSearchHumanNeighbor = 0x05;
constexpr std::uint8_t kSearchAnyNeighbor = 0x2E;
constexpr std::uint8_t kSearchNonHumanNeighbor = 0x2F;
constexpr std::uint8_t kSearchSpecies1Or2Neighbor = 0x30;
constexpr std::uint8_t kSearchSpecies1Neighbor = 0x31;
constexpr std::uint8_t kSearchSpecies2Neighbor = 0x32;
constexpr std::uint8_t kSearchSpecies3Neighbor = 0x33;
// Search 0x11: neighbors of the family (person data 0x3D) in temp 0.
constexpr std::uint8_t kSearchFamilyNeighbor = 0x11;
// Search 0x07: neighbors whose Sim is of a type (see nextNeighborOfType).
constexpr std::uint8_t kSearchNeighborOfType = 0x07;
constexpr std::size_t kFamilyPersonData = 0x3D;
constexpr std::size_t kLeadTileObjectField = 0x13;
constexpr std::int16_t kSameTileRefusedBit = 0x2000;

struct Stop {
    Outcome outcome;
    std::string reason;
    std::string detail;
};

inline std::string hex(std::uint32_t value, int digits) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%0*X", digits, value);
    return text;
}


template <typename Container>
inline auto& slotAt(Container& values, std::int64_t index, const char* what) {
    if (index < 0 || static_cast<std::size_t>(index) >= values.size()) {
        throw Stop{Outcome::Error, std::string(what) + " index out of range", std::to_string(index)};
    }
    return values[static_cast<std::size_t>(index)];
}

// The bit flag `flag` (1 to 16) names. Flag 0 has no bit, but tests as set on a negative value.
inline std::int16_t flagBit(std::int16_t flag) {
    if (flag < 0 || flag > 16) {
        throw Stop{Outcome::Error, "flag number out of range", std::to_string(flag)};
    }
    return flag < 1 ? std::int16_t{0} : static_cast<std::int16_t>(1 << (flag - 1));
}

inline bool flagSet(std::int16_t value, std::int16_t flag) {
    return flag == 0 ? value < 0 : (value & flagBit(flag)) != 0;
}

class Execution {
public:
    Execution(CodeSource& code, std::array<std::int16_t, kGlobalCount>& globals,
              ThreadState& thread, World* world, SimObject* me, SimRandom& rng)
        : code_(code), globals_(globals), thread_(thread), world_(world), me_(me), rng_(rng) {}

    // False for a want with a Sim list tree, whatever the listed Sims matched.
    bool satisfyWants(const content::WantDefinition& def, std::int16_t neighbor, const swaf::Want& request, std::int16_t value);
    bool satisfyWant(const content::WantDefinition& def, std::int16_t neighbor, swaf::Want request, std::int16_t value);

    // The VM this run belongs to.
    Vm* vm = nullptr;
    // Runs a tree to the end at once on a scratch thread, as `who` with the given stack object
    // (the game runs check trees this way). Set by the VM.
    std::function<RunResult(SimObject& who, std::uint32_t codeGroup, std::uint16_t tree, std::int16_t stackObject,
                            std::span<const std::int16_t> args)>
        runNow;
    // Runs a tree to the end at once on top of my own stack, as me, on my temps, with the given code
    // and stack object (a message handler). Set by the VM.
    std::function<RunResult(std::uint32_t codeGroup, std::uint16_t tree, std::int16_t stackObject, std::span<const std::int16_t> args)>
        runOnMe;
    // Runs a tree to the end at once as `who`, on its temps, with the given code and stack object.
    // Set by the VM.
    std::function<RunResult(SimObject& who, std::uint32_t codeGroup, std::uint16_t tree, std::int16_t stackObject,
                            std::span<const std::int16_t> args)>
        runOnObject;
    std::function<void(std::uint32_t message, const World::MessageValues& values)> sendMessage;
    // Starts a newly created object (see Vm::startCreated). Set by the VM.
    std::function<void(SimObject& created, const ObjectType& type)> startCreated;
    // Starts the parts of a newly created multi-tile object (see Vm::startCreatedParts). Set by the VM.
    std::function<void(std::span<SimObject* const> parts)> startCreatedParts;
    // Starts an object over as if it was just made (see Vm::startOver). Set by the VM.
    std::function<void(std::int16_t object)> startOver;
    // Tells every Sim an object goes away (see Vm::tellSimsObjectGoes). Set by the VM.
    std::function<void(std::int16_t object)> tellSimsObjectGoes;
    // Where Add/Change the Action String puts its lines and icon while a candidate's check tree runs.
    std::vector<OfferedAction>* offered = nullptr;
    InteractionIcon* candidateIcon = nullptr;
    // The copy of the interaction line last tested by a check tree, if any.
    ttab::Interaction* testedLine = nullptr;
    // Runs an interaction's check tree as the pie menu does (see Vm::runCheck). Set by the VM.
    // `changed` receives the line as the tree left it.
    // `icon`: the candidate's queue icon when the tree checks a candidate (see Vm::runCheck), and
    // `offered` (if set) receives the lines it offers then.
    std::function<RunResult(SimObject& who, std::uint32_t codeOwner, std::uint16_t tree, std::int16_t stackObject,
                            std::span<const std::int16_t> args, const ttab::Interaction& line, ttab::Interaction& changed,
                            InteractionIcon* icon, std::vector<OfferedAction>* offered)>
        runCheck;
    const AutonomyTunings* autonomyTunings = nullptr;
    CheckTreeKinds* checkTreeKinds = nullptr;

    // Private and semi-global code and constants come from the frame's code owner.
    // The group a tree's own texts and names are in: its type's, or for a character that of the template
    // whose trees it runs (see CodeSource::ownCodeGroup).
    std::uint32_t ownTexts(const Frame& f) { return code_.ownCodeGroup(f.codeOwner); }
    std::uint32_t groupFor(std::uint16_t id, std::uint32_t codeOwner) {
        if (id < 0x1000) {
            return kGlobalGroup;
        }
        if (id < 0x2000) {
            return codeOwner;
        }
        return code_.semiGlobalGroup(codeOwner);
    }
    // A missing tree run at once is no error in the game, only false.
    bool hasTree(std::uint32_t codeOwner, std::uint16_t id) { return code_.behavior(groupFor(id, codeOwner), id) != nullptr; }

    struct NamedCall {
        std::uint32_t group = 0;
        std::uint16_t instance = 0;
        std::shared_ptr<const bhav::Behavior> code;
        std::uint32_t codeOwner = 0;
        std::vector<std::int16_t> args = std::vector<std::int16_t>(4);
        std::optional<std::int16_t> stackObject;  // the new frame's, when set
        std::optional<std::int16_t> runningOn;    // the object the new frame runs on, when it isn't the caller's
        bool atOnce = false;                      // modes 0 and 1: runs to its end before the caller goes on
        bool onStackObject = false;               // mode 1: runs as the stack object, on its temps
        std::optional<QueuedInteraction> interaction;  // Gosub Found Action: the interaction it starts
    };

    // Where Create Object puts a new object on the lot.
    struct CreateSpot {
        std::int32_t x = 0, y = 0;
        std::int32_t level = 0;
        std::optional<Tile> tile;
    };

    using TokenList = std::vector<std::shared_ptr<InventoryToken>>;

    struct WalkStep {
        enum class Kind { Done, Wait, PreRoute, PostRoute, Stair, Door, GoalCheck, AlongRoute, RouteTree } kind = Kind::Done;
        bool result = false;
        // The tree run on my stack before the instruction runs again: my pre- or post-route tree, a
        // stair's or door's Portal tree (its entry part as stack object), the walking tree's object's goal check
        // (that tree's stack object), my along-route tree (me as stack object), or a blocked or failed
        // route's tree (see RouteBlock).
        std::uint32_t group = 0;
        std::uint16_t instance = 0;
        std::shared_ptr<const bhav::Behavior> code;
        std::array<std::int16_t, 9> args{};
        std::int16_t stackObject = 0;
        std::uint32_t codeOwner = 0;
    };

    struct TurnStep {
        enum class Kind { Done, Wait, PreRoute, PostRoute } kind = Kind::Done;
        bool result = false;
        // For PreRoute and PostRoute: the Sim's pre- or post-route tree, run on its stack before the
        // instruction runs again.
        std::uint32_t group = 0;
        std::uint16_t instance = 0;
        std::shared_ptr<const bhav::Behavior> code;
    };

    // The goal's joint, then the object and slot the walk ends at first: a stair's entry on the way to one,
    // else the route's object and the slot's number (-1 for a global slot).
    static std::array<std::int16_t, 3> firstEnd(const Walking& walk);
    // My pre-route, post-route or along-route tree (OBJf entries 0x25, 0x26 and 0x29), if I have one,
    // and an object's goal check (entry 0x27).
    static constexpr std::size_t kPreRouteEntry = 0x25, kPostRouteEntry = 0x26, kGoalCheckEntry = 0x27, kAlongRouteEntry = 0x29;
    // Person data 0x3E's reasons when a route's own tree returns false: the goal check (the goal isn't
    // available), or a Portal or Along Route tree (interrupted by the tree).
    static constexpr std::int16_t kGoalNotAvailable = 13, kInterruptedByTree = 0x10;

    struct IdleResult {
        enum class Kind { True, Wait, Start } kind = Kind::True;
        QueuedInteraction interaction;
        bool sub = false;  // started at once: the Sim's running sub-interaction
    };

    struct ReachStep {
        enum class Kind { Done, Wait } kind = Kind::Done;
        bool result = false;
    };

    struct FloorSpot {
        float x = 0, y = 0;  // tiles
        std::int16_t facing = 0;  // compass direction
    };

    // Run Tree by Name, the primitive dispatch and call arguments (vm.cpp).
    const SimObject* apartmentResident(std::uint8_t owner, std::uint16_t data, const Frame& f);
    std::optional<NamedCall> namedTree(const bhav::Instruction& in, Frame& f);
    bool primitive(const bhav::Instruction& in, Frame& f);
    std::array<std::int16_t, 8> callArgs(const bhav::Instruction& in, Frame& f,
                                         std::size_t calleeArgCount);

    // Reading and writing operands, Expression, fields, arrays and constants (vm_values.cpp).
    std::int16_t read(std::uint8_t owner, std::uint16_t data, Frame& f);
    std::int16_t roomField(std::int16_t roomId, std::uint16_t field);
    ttab::MotiveEffect& testedAd(std::uint16_t data);
    static std::int16_t personalityType(std::int16_t type);
    std::int16_t hasFunction(const SimObject& object, std::uint16_t data);
    std::int16_t slotValue(SimObject& object, std::uint16_t data);
    std::int16_t& arrayValue(SimObject& object, std::uint16_t data, bool elementAtIterator);
    std::int16_t& arrayElement(SimObject& object, std::uint16_t data, std::int16_t element);
    std::int16_t neighborField(std::int16_t neighborId, std::uint16_t field);
    std::int16_t neighborDefinitionField(std::uint16_t data);
    std::int16_t& temporaryTokenField(SimObject& object, std::uint16_t data);
    std::int16_t neighborhoodData(std::uint16_t data);
    static Stop noSuchOwner(std::uint8_t owner);
    void writeMasterDefinition(std::uint16_t data, std::int16_t value);
    std::int16_t& neighborPersonData(std::uint16_t data);
    void write(std::uint8_t owner, std::uint16_t data, Frame& f, std::int16_t value);
    bool expression(const bhav::Instruction& in, Frame& f);
    float* motiveDestination(std::uint8_t owner, std::uint16_t data);
    bool motiveExpression(const bhav::ExpressionOperands& x, float& level, std::int16_t value);
    void showGraphic(SimObject& object);
    struct ReachEvent {
        std::int16_t number = 0;
        double atMs = 0;
    };
    std::optional<ReachEvent> nextReachEvent(Reaching& reach);
    bool tellReachEvent(SimObject& sim, const Reaching& reach, const ReachEvent& event);
    bool handOver(SimObject& sim, const Reaching& reach, const ReachEvent& event);
    void runReachTree(std::int16_t id, const char* name, const Reaching& reach, const ReachEvent& event);
    void playHandOffClip(const Reaching& reach);
    void resetObjectPose(SimObject& object);
    struct WordPlace {
        std::uint8_t owner;
        std::uint16_t data;
    };
    std::optional<WordPlace> wordPlace(std::uint8_t owner, std::uint16_t data, Frame& f);
    void assign32(const bhav::ExpressionOperands& x, Frame& f);
    bool arrayOperation(const bhav::Instruction& in, Frame& f);

    // Generic Sims Calls, family, new characters, relationships, motives and wants (vm_sims.cpp).
    bool genericSimsCall(const bhav::Instruction& in);
    std::optional<bool> addToFamily();
    std::optional<std::uint32_t> makeFamilyFor(std::int16_t neighbor, std::int16_t kind);
    std::int32_t paidForHome(std::int32_t lot, std::uint8_t type);
    bool leaveFamilyToJoin(std::uint32_t family, std::uint32_t guid, bool rejoins);
    bool removeFromFamily();
    bool setSelectedSim();
    bool setIconToStackObject();
    bool lotDistance();
    bool familyFunds();
    bool neighborFamilyShare();
    // The value of a family's home, 0 for a family without one or one in an apartment that isn't being
    // played. Nothing when the lot's saved value or business can't be read.
    std::optional<std::int32_t> homeValue(std::uint32_t family);
    std::optional<std::int32_t> lotWorth(std::int32_t lot, bool played);
    // The family's funds, the Budget's for the household playing the lot.
    std::int32_t fundsOf(std::uint32_t family);
    bool toggleSpecialOutfit();
    bool toggleVampire();
    static void queueLookToggle(SimObject& sim, SimObject::LookToggle toggle);
    std::string stackObjectTableText();
    std::string tableText(const SimObject* source);
    bool setHairOverride();
    bool setFaceOverride();
    void queueFaceOverride(SimObject& sim, std::string family, bool on);
    bool setSkin();
    bool pauseAlongRoute();
    bool clearHairOverride();
    void queueHairOverride(std::optional<std::string> guid);
    bool wantSlotsCall(std::uint8_t call);
    bool unlinkCharacter();
    bool fitsWithFootprint();
    bool fitsWhereItStands(SimObject& object);
    // The Generic Sims Calls of vm_generic_calls.cpp, none for a call it doesn't know.
    std::optional<bool> familyAndClothesCall(std::uint8_t call);
    void giveBeachJewelry();
    bool failedSurgery();
    bool takeBoughtClothes();
    std::uint32_t familyOfNeighbor(std::int16_t neighbor);
    scenegraph::Link outfitInTemps() const;
    bool outfitExists(const scenegraph::Link& outfit);
    void putOutfitInTemps(const scenegraph::Link& outfit);
    bool addFamilyWorthToFunds();
    bool setGameSpeed();
    bool setScaledPersonData();
    bool setZits();
    bool addOutfitObjectToFamily();
    bool workOutfitFits();
    bool outfitsInformation();
    std::uint32_t madeCharacterType(const ObjectType& from, std::uint32_t top);
    std::vector<std::int16_t> wantSimList(const std::string& treeName, std::int16_t sim);
    // What satisfied wants are worth together.
    struct WantScore {
        std::int32_t points = 0, influence = 0;
    };
    template <typename Values>
    void giveInfluence(Values& values, std::int16_t neighbor, std::int32_t influence);
    void giveWantPoints(std::int16_t neighbor, WantScore given);
    void recalcWants();
    void setAspirationScore(SimObject* sim, std::int16_t neighbor, std::int32_t value, bool asLevel);
    void runWantFeedback(const content::WantDefinition& def, std::int16_t neighbor, const swaf::Want& record, bool satisfied, WantScore score,
                         std::int16_t value);
    std::optional<bool> makeNewCharacter(const bhav::Instruction& in, Frame& f);
    // Species 0 is human, gender 1 female, 2 male. Without a template GUID the species' own is used.
    struct NewCharacterKind {
        int species = 0, age = 8, gender = 2, skin = 0;
        std::uint32_t outfit = 0;
        std::optional<std::uint32_t> templateGuid;
    };
    std::optional<std::int16_t> addNewCharacter(const NewCharacterKind& who);
    void nameNewCharacter(std::int16_t id, const ObjectType& type, int species, int gender);
    std::optional<bool> loadCharacter(Frame& f);
    std::optional<bool> makeChildren(const bhav::Instruction& in, Frame& f, SimObject& holder, std::optional<std::uint32_t> templateGuid);
    std::int16_t speciesFlag(std::int16_t neighbor);
    std::optional<std::int16_t> makeChild(std::int16_t parent1, std::int16_t parent2, std::optional<std::uint32_t> templateGuid);
    // A neighbor's surname: the one it took while playing, else its character's (catalog string 2).
    std::string neighborSurname(std::int16_t neighbor);
    std::string typeSurname(const ObjectType* type);
    bool copyLastName();
    bool goToLot(std::int32_t lot, std::int32_t neighborhood);
    bool goHome(std::int16_t family);
    void giveGenes(SavedNeighbor& made, std::int16_t species, std::int16_t parentA, std::int16_t parentB);
    std::optional<Genome> genesOf(std::int16_t neighbor);
    bool relationship(const bhav::Instruction& in, Frame& f);
    bool findWorstMotives(const bhav::Instruction& in);
    bool changeOutfit(const bhav::Instruction& in, Frame& f);
    bool age(const bhav::Instruction& in);
    bool testSimInteractingWith();
    bool followSim();
    bool setMotiveChange(const bhav::Instruction& in, Frame& f);
    bool wantSatisfy(const bhav::Instruction& in, Frame& f);
    std::int16_t toNeighbor(std::int16_t id, bool isNeighborId);
    std::uint32_t objectGuid(std::int16_t id);
    bool wantMatches(const swaf::Want& want, const swaf::Want& request, content::WantOperator op) const;

    // Objects: create and remove, lights, materials, sound, dialogs, timers, messages, Lua (vm_objects.cpp).
    // A Sleep that is over leaves 0 in the param it took its ticks from. "Sync - Lightweight" tells by it
    // that a Sim waited long enough for another.
    void noteAwake(Frame& f);
    std::int32_t sleepTicks(const bhav::Instruction& in, Frame& f);
    bool removeObject(const bhav::Instruction& in);
    bool changeLight(const bhav::Instruction& in, Frame& f);
    std::optional<bool> changeMaterial(const bhav::Instruction& in, Frame& f);
    std::optional<bool> takeSnapshot(const std::string& base, Frame& f);
    std::optional<bool> takePicture(World::SnapshotRequest request, Frame& f);
    std::uint32_t portraitWanted();
    bool soundEvent(const bhav::Instruction& in, Frame& f);
    std::optional<bool> dialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> babyNameDialog(Frame& f);
    std::optional<bool> destinationDialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> phoneBookDialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> typePickerDialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> giveUpPetsDialog(Frame& f);
    std::optional<bool> adoptPetDialog(Frame& f);
    std::optional<bool> roommateDialog(Frame& f);
    std::optional<bool> registerBreedDialog(Frame& f);
    std::optional<bool> petLookDialog(Frame& f);
    std::optional<bool> cagePetDialog(Frame& f);
    std::optional<bool> groupsDialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> photoOrganizerDialog(Frame& f);
    std::optional<bool> photoAlbumDialog(Frame& f);
    std::optional<bool> simPickerDialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> sitterDialog(const bhav::Instruction& in, Frame& f);
    // Entry `number`, from 1, of the dialog texts byte 8 picks, its tokens filled in. Empty for 0.
    std::string dialogText(const bhav::Instruction& in, Frame& f, std::uint32_t number);
    std::optional<bool> tripPlanDialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> vacationBenefitsDialog(Frame& f);
    std::optional<bool> aspirationDialog(Frame& f, bool turnOnsOnly);
    std::optional<bool> priceDialog(Frame& f, bool wage);
    std::optional<bool> majorDialog(Frame& f);
    std::optional<bool> purchaseDialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> restaurantMenuDialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> leftoversDialog(Frame& f, bool contest);
    std::optional<bool> rackDialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> namingDialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> customPictureDialog(Frame& f, bool draft);
    std::optional<bool> novelDialog(Frame& f);
    std::optional<bool> bugBoxDialog(Frame& f);
    std::optional<bool> songDialog(Frame& f);
    std::optional<bool> spellbookDialog(Frame& f);
    std::optional<bool> businessInfoDialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> stockDialog(const bhav::Instruction& in, Frame& f);
    void stockGoods(World::StockRequest::Kind kind, SimObject& container, Inventory& inventory, std::int16_t neighbor,
                    const std::vector<std::int16_t>& numbers);
    std::optional<bool> giftDialog(Frame& f);
    std::optional<bool> hireDialog(Frame& f);
    std::optional<bool> jobOfferDialog(Frame& f);
    std::vector<World::StockRequest::Good> giftsOf(const Inventory& inventory);
    void giveGifts(std::int16_t socialId, Inventory& inventory, std::int16_t from, std::int16_t to, const std::vector<std::int16_t>& numbers);
    // Takes the singular tokens marked deleted (flag 4) out of a neighbor's inventory, with their archives.
    void dropDeletedTokens(Inventory& inventory, std::int16_t neighbor);
    void takeOutGoods(SimObject& container, Inventory& inventory, std::int16_t neighbor, const std::vector<std::int16_t>& ids);
    std::optional<bool> changeAppearanceDialog(Frame& f);
    std::optional<bool> planOutfitDialog(Frame& f);
    std::optional<bool> suggestOutfitDialog(const bhav::Instruction& in, Frame& f);
    std::optional<bool> buyClothesDialog(const bhav::Instruction& in, Frame& f);
    World::BuyClothesRequest buyClothesRequest(const bhav::Instruction& in, const Frame& f);
    bool inPlayersShop(const bhav::Instruction& in, const Frame& f);
    std::optional<bool> sewClothesDialog(Frame& f);
    std::optional<bool> tryOnDialog(Frame& f);
    std::optional<bool> customClothingDialog(Frame& f);
    ClothingChoice rackChoice(const bhav::Instruction& in, const Frame& f, std::size_t tenThousands);
    std::optional<bool> businessOutfitDialog(Frame& f);
    std::optional<bool> messageDialog(const bhav::Instruction& in, Frame& f, std::int16_t& answerTemp);
    bool textNotification(const bhav::Instruction& in, Frame& f, std::int16_t& id);
    bool uiEffect(const bhav::Instruction& in, Frame& f);
    // The picture a notification's text names, a neighbor's Sim or an object type (0 for none).
    struct TokenPicture {
        std::int16_t neighbor = 0;
        std::uint32_t objectType = 0;
    };
    TokenPicture pictureOf(const SimObject& object);
    std::string expandTokens(std::string text, Frame& f, TokenPicture& picture);
    void scriptNotification(ScriptCall::Text text, Frame& f);
    std::optional<std::string> expandToken(std::string_view token, int a, int b, Frame& f, TokenPicture& picture);
    // The text of a token that names a household, lot, neighborhood or outing group by the id in
    // `value`. None when there is no such one.
    std::optional<std::string> neighborhoodToken(std::string_view token, std::int16_t value);
    std::string catalogName(std::uint32_t guid);
    std::string catalogDescription(std::uint32_t guid);
    std::string objectName(const SimObject& object);
    std::optional<std::array<std::string, 2>> neighborNames(std::int16_t id);
    std::optional<bool> cameraControl(const bhav::Instruction& in, Frame& f);
    void setMaterial(SimObject& object, MaterialChange change);
    std::optional<CreateSpot> tileBeside(const SimObject& sim, std::int16_t turn);
    bool onLotTile(std::int32_t level, int x, int y);
    bool tileRefuses(const CreateSpot& spot, std::uint8_t flags, std::uint32_t guid);
    std::optional<CreateSpot> tileInFront(const SimObject* ref, bool sameRoom);
    void checkNeighborOutfits(std::uint32_t guid);
    bool createObject(const bhav::Instruction& in, Frame& f);
    bool createParts(const ObjectType& master, const std::optional<CreateSpot>& spot, std::uint8_t flags);
    std::int16_t restoreArchive(std::uint32_t archiveId, std::span<const std::int16_t> params);
    std::int16_t restoreCopied(const World::PendingArchive& copy, std::span<const std::int16_t> params);
    std::int16_t settleRestored(const std::vector<std::vector<SimObject*>>& objects, std::map<std::int16_t, std::int16_t> newIds,
                                std::span<const std::int16_t> params);
    void tellIdChanges(SimObject& part, const std::map<std::int16_t, std::int16_t>& newIds);
    // The rooms `sim` can reach from its own room (see reachableRooms), the portals' check trees run on it.
    std::set<std::int16_t> accessibleRooms(SimObject& sim);
    // What follows a change of the object's interaction table (see overrideTreeTable): a Sim's
    // running interaction and those in its main queue drop the interactions linked with them, and
    // every other Sim forgets the object at once, as when it is deleted.
    void treeTableChanged(SimObject& object);
    std::int16_t createOutOfWorld(std::uint32_t guid);
    void stampBirth(SimObject& created) const;
    void passToMain(SimObject& created, std::uint8_t flags);
    void copyMaterials(SimObject& created);
    bool leavesWithContainer(const SimObject& object) const;
    void cleanUpAroundSim(SimObject& sim);
    void takeAway(SimObject& object, bool cleanUpAll);
    void leaveWorld(SimObject& object);
    void faceLikeStackObject(SimObject& created, std::uint8_t flags);
    bool breakPoint(const bhav::Instruction& in, Frame& f);
    bool randomNumber(const bhav::Instruction& in, Frame& f);
    bool refresh(const bhav::Instruction& in);
    bool luaScript(const bhav::Instruction& in, Frame& f);
    // A script's RunTree: the tree named `name` in my own trees, then my semi-global ones, then the
    // global ones, run at once as me on my stack. 1 when it ends true, 0 when false or no tree has the
    // name. A tree that fails otherwise is false and leaves me to be reset. What the engine can't run
    // yet is thrown.
    int scriptRunTree(const std::string& name, std::int16_t stackObject, std::span<const std::int16_t> args, std::uint32_t codeGuid);
    bool message(const bhav::Instruction& in, Frame& f);
    bool onTimer(const bhav::Instruction& in, Frame& f);
    bool cinematic(const bhav::Instruction& in, Frame& f);
    // Loads the cutscene `name` with the objects `ids` as its actors, in the scene's order. False when
    // cutscenes are off or one is loaded already.
    bool loadCutscene(const std::string& name, std::span<const std::int16_t> ids, std::uint8_t flags);
    // The actor for entry `id`: that object, its lead part for a multi-tile one, or a new prop.
    Cutscene::Actor cutsceneActor(const cinematic::Actor& wanted, std::int16_t id);
    // Starts the loaded cutscene: props get their models and stand at the origin actor.
    void startCutscene(double nowMs);
    bool notifyOutOfIdle();
    bool testObjectType(const bhav::Instruction& in, Frame& f);

    // Manage Inventory (vm_inventory.cpp).
    bool manageInventory(const bhav::Instruction& in, Frame& f);
    static std::uint16_t word(const std::array<std::uint8_t, 16>& o, std::size_t at);
    static std::int16_t checkedResult(std::int32_t v);
    void copyToObject(SimObject& self, const InventoryToken& t, int kind, std::int16_t id, bool counted,
                      std::size_t at);
    static std::int16_t property(const InventoryToken& t, std::int16_t i);
    static void setProperty(InventoryToken& t, std::int16_t i, std::int16_t v);
    static std::optional<std::size_t> findToken(const TokenList& tokens, std::optional<std::uint32_t> guid,
                                                std::int16_t start, std::uint16_t value, std::uint16_t mask,
                                                bool backward);
    struct InventoryName {
        InventoryKind kind;
        std::int16_t id;
    };
    template <typename Value>
    std::optional<InventoryName> secondInventory(const std::array<std::uint8_t, 16>& o, bool counted, Value value);
    static bool addCounted(TokenList& tokens, std::uint32_t guid, std::int16_t kind, std::uint16_t flags, std::int16_t count,
                           std::uint16_t category);
    template <typename Index, typename Value, typename Result>
    bool singularTokens(Inventory& inventory, std::uint8_t op, std::uint32_t guid, const std::array<std::uint8_t, 16>& o,
                        Index index, Value value, Result result, Frame& f, int kind, std::int16_t id);
    // Archives an object for an inventory and gives the archive's id, none for a Sim or an object with
    // a part missing. `copied` when the object stays on the lot.
    std::optional<std::uint32_t> archiveObject(const SimObject& object, int kind, std::int16_t id, bool noSlotContents, bool copied);
    template <typename Index, typename Value, typename Result>
    bool countedTokens(Inventory& inventory, std::uint8_t op, std::uint32_t guid, const std::array<std::uint8_t, 16>& o,
                       Index index, Value value, Result result, Frame& f, int kind, std::int16_t id);

    // Set To Next and its searches (vm_set_to_next.cpp).
    bool nextObjectTypeByFields(std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    bool jobObject(std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    bool nextLot(std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    bool neighborJobObject(std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    bool setToNext(const bhav::Instruction& in, Frame& f);
    template <typename Filters>
    bool nextInView(const Filters& passesFilters, std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    bool nextNeighborOfType(std::uint32_t guid, std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    template <typename Filters>
    bool nextNeighbor(std::uint8_t searchType, const Filters& passesFilters, std::uint8_t targetOwner,
                      std::uint16_t targetData, Frame& f);
    template <typename Fits, typename Filters>
    bool nextNeighborWhere(const Fits& fits, const Filters& passesFilters, std::uint8_t targetOwner,
                           std::uint16_t targetData, Frame& f, std::uint8_t searchType);
    bool nextRelative(std::uint8_t searchType, std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    template <typename Filters>
    bool nextUnlistedNeighbor(const Filters& passesFilters, std::uint8_t targetOwner, std::uint16_t targetData,
                              Frame& f);
    bool nextFamilyTie(std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    bool nextWithRelationshipFlags(std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    bool nextWithRelationshipAbove(std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    const SimObject& referenceInLocal(const std::array<std::uint8_t, 16>& o, const Frame& f);
    bool nextAllRound(const std::array<std::uint8_t, 16>& o, std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    bool nextAdjacent(const std::array<std::uint8_t, 16>& o, std::uint8_t targetOwner, std::uint16_t targetData,
                      Frame& f);
    bool nextMultiTilePart(std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    bool nextObjectOwner(std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    bool nextVehicle(std::uint8_t targetOwner, std::uint16_t targetData, Frame& f);
    bool nextOnSameTile(const std::array<std::uint8_t, 16>& o, std::uint8_t targetOwner,
                        std::uint16_t targetData, Frame& f);

    // Find Location For, slots, Snap and Snap Into (vm_placement.cpp).
    bool findLocationFor(const bhav::Instruction& in, Frame& f);
    // Searches, then puts the object there and turns it. False when no place is found.
    bool placeFound(SimObject& placed, const LocationSearch& search, bool levelGround, bool leaveRoom);
    // Places an object by the Sim or object `near` as nWorld.FindLocationForObject does: an empty,
    // level spot in its room and sight, with a tile free all round.
    bool placeNear(SimObject& placed, const SimObject& near);
    std::vector<std::optional<ModelBone>> slotJoints(const SimObject& owner, const slot::Entry& entry, std::uint32_t group);
    static std::optional<int> jointFacing(const SimObject& owner, const slot::Entry& entry,
                                          const std::vector<std::optional<ModelBone>>& joints, float x, float y, float radius);
    bool placeBySlot(const std::array<std::uint8_t, 16>& o, std::int16_t index, SimObject& placed, const SimObject& ref);
    bool snap(const bhav::Instruction& in, Frame& f);
    bool snapBlocked(SimObject& self, const SnapTarget& target, bool ask);
    void leaveContainer(SimObject& object);
    std::optional<ModelBone> slotBone(const SimObject& object, const ObjectType* type, const slot::Entry& entry);
    bool effectStopStart(const bhav::Instruction& in, Frame& f);
    bool snapInto(const bhav::Instruction& in, Frame& f);
    void takeOutOfSlot(SimObject& object);
    // Out of its container's slot and off the lot.
    void takeOutOfWorld(SimObject& object);
    void putInSlot(SimObject& object, SimObject& container, std::int16_t slot);
    // Why `object` can't go into the container's slot: a placement code, none when it can. The test is
    // containerSlotRefusal, then the container's OBJf entry 0x34. The entry runs even after an earlier
    // refusal, unless the slot is missing or `firstOnly` is set, and the first code counts.
    std::optional<std::int16_t> slotRefusal(const SimObject& object, SimObject& container, std::int16_t slot, bool firstOnly);
    std::optional<std::int16_t> containerSlotTestRefusal(SimObject& container, const ObjectType* containerType, const SimObject& object,
                                                         std::int16_t slot);
    // The game's own ways of moving an object, with the object functions they run. A multi-tile
    // object runs none as it leaves its spot, and every part runs Placement once all of them stand.
    // Walls and seats around it are updated before Placement (see settleSurroundings).
    //   leaveSpot   Placement (OBJf 9) first when `turned`, then Pickup (OBJf 10). An object in a
    //               slot leaves it, and its container then runs Placement.
    //   putAtSpot   leaves its spot turned, moves to `target` and runs Placement.
    //   putIntoSlot leaves its spot turned, goes into the slot and runs Placement, then its container
    //               runs Placement.
    //   turnTo      takes `facing` and runs Placement.
    // Each Placement may be followed by Room Changed (see runPlacement).
    void runObjectFunction(SimObject& object, std::uint16_t entry, std::int16_t stackObject = 0, std::span<const std::int16_t> args = {});
    void runPlacement(SimObject& object);
    void leaveSpot(SimObject& object, bool turned);
    void putAtSpot(SimObject& object, const SnapTarget& target);
    void putIntoSlot(SimObject& object, SimObject& container, std::int16_t slot);
    void turnTo(SimObject& object, std::int16_t facing);
    FunctionRunner functionRunner();

    // Animate Sim, Animate Overlay, Animate Stop and Reach/Put (vm_animation.cpp).
    std::optional<std::string> animationEntry(const Frame& f, std::uint16_t list, std::uint16_t entry, bool orMissing = false,
                                              std::uint8_t* category = nullptr);
    std::string objectAnimationText(std::uint32_t owner, const SimObject* sim, std::uint16_t entry);
    const SimObject& personInTemp5();
    std::string handOffClipText(std::uint32_t owner, const SimObject* sim, std::uint16_t entry);
    std::optional<std::string> socialAnimation(const Frame& f, const SimObject& sim, std::uint16_t entry);
    std::optional<bool> animateSim(const bhav::Instruction& in, Frame& f);
    std::uint8_t entryCategory(const std::string& name, std::uint8_t category);
    std::optional<std::string> specialAnimationName(const SimObject& sim, std::uint16_t entry, std::uint8_t* category = nullptr);
    bool animateOverlay(const bhav::Instruction& in, Frame& f);
    void layOverlay(SimObject& sim, PlayingOverlay overlay);
    bool animateStop(const bhav::Instruction& in, Frame& f);
    void endRunAtOnce(SimObject& object, const RunResult& r, const std::string& what) const;
    void tellKilled(std::int16_t objectId, const PlayingOverlay& overlay, double now);
    bool animateObject(const bhav::Instruction& in, Frame& f);
    bool lookAt(const bhav::Instruction& in, Frame& f);
    bool assignLocomotion(const bhav::Instruction& in, const Frame& f);
    std::optional<World::SlotBonePlace> slotBoneNow(const SimObject* container, std::int16_t slot);
    ReachStep reachPut(const bhav::Instruction& in, Frame& f);
    std::string clipForAge(const SimObject& sim, std::string_view clip) const;
    void playReachStages(SimObject& sim, const SimObject& object, bool grab, bool flipped, std::uint16_t entry, float length,
                         float event, bool namedClip, double now);
    static FloorSpot floorSpot(const SimObject& sim, const SimObject& object);
    bool reachTransfer(SimObject& sim, const Reaching& reach);

    // Routing, walking and turning, distances, directions and Ray Trace (vm_routing.cpp).
    bool rayTrace(const bhav::Instruction& in, Frame& f);
    WalkStep goToRoutingSlot(const bhav::Instruction& in, Frame& f, const slot::Entry* relative = nullptr);
    // Go To Routing Slot's steps, in the order a route runs them.
    struct SlotPlan {
        SlotRoute route;
        std::int16_t owner = 0, named = 0, value = 0;  // the slot's owner, the slot as named and its number
        bool global = false;
        bool feedback = true;  // the route runs the failure feedback tree when it fails
    };
    // The instruction a route runs for, with the stack frame it waits in.
    struct SlotRouteCall {
        const bhav::Instruction& in;
        Frame& f;
        const slot::Entry* relative;
        std::size_t frame;
        std::optional<bool> noRoute;  // set when the last plan found no route: the route's failure feedback flag
        std::int16_t blocker = 0;  // and what was in its way, if the planner found something
    };
    std::optional<WalkStep> postRouteReturned(SimObject& sim, const Frame& f, std::size_t frame);
    std::optional<SlotPlan> planSlotRoute(SimObject& sim, SlotRouteCall& call, const Walking* again);
    WalkStep slotRouteMissing(SimObject& sim, Walking& walk, const SlotRouteCall& call);
    std::optional<WalkStep> startSlotRoute(SimObject& sim, SlotRouteCall& call, bool nested, bool inPortal);
    WalkStep setOffOnRoute(SimObject& sim, SlotRouteCall& call);
    WalkStep setOffAgain(SimObject& sim, Walking& walk, double now);
    void startWalk(SimObject& sim, Walking& walk, double now);
    WalkStep planRouteAgain(SimObject& sim, Walking& walk, SlotRouteCall& call, double now);
    std::optional<WalkStep> afterStair(SimObject& sim, Walking& walk, SlotRouteCall& call, double now);
    std::optional<WalkStep> walkRouteStep(SimObject& sim, Walking& walk, SlotRouteCall& call, double now);
    static PostRouteWait routeEnd(const Walking& walk, bool reached, std::int16_t reason);
    WalkStep endRoute(SimObject& sim, const Walking& walk, bool reached, std::int16_t reason);
    WalkStep finishRoute(SimObject& sim, PostRouteWait over);
    std::optional<WalkStep> failureFeedback(SimObject& sim, PostRouteWait over, std::int16_t object);
    WalkStep climbStair(SimObject& sim, Walking& walk);
    std::optional<WalkStep> doorPortal(const StairCrossing& door);
    bool leadInDue(const Walking& walk, const SlotRouteCall& call, double now) const;
    void runLeadIn(const SlotRouteCall& call);
    WalkStep goToRelativePosition(const bhav::Instruction& in, Frame& f);
    bool walkTo(SimObject& sim, Walking& walk, double now, std::int16_t& blocker);
    // A blocked walk's next move (vm_route_blocked.cpp): a step to return, or a plan again from where
    // the Sim stands.
    struct BlockedStep {
        bool planAgain = false;
        WalkStep step;
    };
    BlockedStep routeBlocked(SimObject& sim, Walking& walk, std::int16_t blocker, int depth = 0);
    BlockedStep blockedTreeReturned(SimObject& sim, Walking& walk);
    BlockedStep blockedAnimation(SimObject& sim, Walking& walk);
    BlockedStep askToMove(SimObject& sim, Walking& walk, int depth);
    BlockedStep lastResort(SimObject& sim, Walking& walk);
    // A blocked walk's next move for Go To Routing Slot: the step, or the route planned again.
    WalkStep nextAfterBlock(SimObject& sim, Walking& walk, SlotRouteCall& call, BlockedStep step, double now);
    BlockedStep routeFailed(SimObject& sim, Walking& walk, std::int16_t reason, std::int16_t object);
    // A route that ends while it waits on a Sim it asked to move cancels the interaction it gave
    // that Sim, as the game's router does whenever it drops a route. dropWalk ends my walk, and the
    // route it was started inside of goes on. endAside ends a step-aside, its route below going on.
    void releaseWait(RouteBlock& block);
    void releaseWalk(Walking& walk);
    void dropWalk(SimObject& sim);
    void noteRoute(SimObject& sim);
    // Ends my walk or turn where I am. With `fades` the walk's clips fade out.
    void leaveRoute(SimObject& sim, bool fades);
    void endAside(Walking& walk);
    bool stepAside(SimObject& sim, Walking& walk, const SimObject& other);
    bool askedToMove(SimObject& sim, Walking& walk, SimObject& other);
    bool moveAwayFromHere(SimObject& sim, const SimObject& asker, std::int16_t priority);
    bool queueMove(SimObject& sim, SimObject& made, std::int16_t priority);
    SimObject* makeDestination(SimObject& mover, const SimObject& other, int mode);
    std::optional<SlotRoute> stepAsideRoute(SimObject& sim, const Walking& walk);
    void rememberSims(Walking& walk);
    void routeEnded(const SimObject& sim);
    SweepPlace sweepPlace(const SimObject& who, double ms);
    std::int16_t sweepBlocker(SimObject& sim, Walking& walk, double now);
    std::optional<WalkStep> treeOnRoute(std::uint32_t group, std::uint16_t tree, std::int16_t stackObject, std::span<const std::int16_t> args);
    std::optional<WalkStep> blockedTree(Walking& walk, RouteBlock::Step kind, std::uint32_t group, std::uint16_t tree,
                                        std::int16_t stackObject, std::span<const std::int16_t> args);
    bool turnOnTheSpot(SimObject& sim, Walking& walk, double now);
    std::optional<LocoClip> locoClip(const std::string& name);
    const WalkSet* walkSetFor(const SimObject& sim);
    std::vector<LocoClip> pushedWalkSet(const SimObject& sim);
    std::vector<LocoClip> ownStyleOverlays(const SimObject& sim);
    std::optional<TurnClip> turnClipFor(const SimObject& sim, float start, float end);
    std::string walkPoseFor(const SimObject& sim);
    std::optional<LocoPair> locoPair(const std::optional<WalkTurnClips>& names);
    void planWalkFor(const SimObject& sim, Walking& walk);
    void followWalk(SimObject& sim, Walking& walk, float walked, double now);
    void endWalk(SimObject& sim, const Walking& walk, double now);
    void standAfterWalk(SimObject& sim, double now);
    void stopWalk(SimObject& sim, Walking& walk, double now);
    void interruptWalk(SimObject& sim, Walking& walk, double now);
    void stopWalkSoon(SimObject& sim, Walking& walk, double now);
    WalkStep pauseOnRoute(SimObject& sim, Walking& walk);
    WalkStep routeInterrupted(SimObject& sim);
    WalkStep endCutShort(SimObject& sim, Walking& walk, SlotRouteCall& call, double now);
    bool settleAfterStop(SimObject& sim, Walking& walk, double now);
    TurnStep turnBodyTowards(const bhav::Instruction& in, Frame& f);
    static void faceHeading(SimObject& sim, float heading);
    std::optional<float> turnTarget(const bhav::Instruction& in, Frame& f, const SimObject& sim, float current,
                                    std::int16_t direction);
    std::optional<float> slotTurnTarget(const bhav::Instruction& in, Frame& f, const SimObject& sim);
    std::optional<TurnStep> routeTree(const SimObject& sim, std::size_t entry);
    std::optional<WalkStep> goalCheck(SimObject& sim, const Frame& f, float remaining);
    // A route started inside another one's failure feedback goes on whatever its goal check says.
    static bool goalRefused(const SimObject& sim, const Walking& walk) { return !inRouteFeedback(sim) && !walk.goalCheck.value_or(true); }
    static bool inRouteFeedback(const SimObject& sim) { return sim.postRoute && sim.postRoute->runs == PostRouteWait::Runs::Feedback && !sim.postRoute->result; }
    static void refuseRouteInCallback(const SimObject& sim, const std::vector<Frame>& frames, std::size_t frame);
    // The goal check and my Along Route tree as I walk, and the object my eyes follow
    // (vm_along_route.cpp).
    std::optional<WalkStep> routeChecks(SimObject& sim, Walking& walk, SlotRouteCall& call, double now);
    std::optional<WalkStep> alongRoute(SimObject& sim, Walking& walk, float walked);
    void placeEyeAttractor(SimObject& sim, Walking& walk, float walked);
    bool getDistanceTo(const bhav::Instruction& in, Frame& f);
    bool getDirectionTo(const bhav::Instruction& in, Frame& f);

    // Interactions: action strings, Find Best Object/Interaction, Idle for Input, Push Interaction
    // (vm_interactions.cpp).
    void offerAction(const std::string& name, std::uint16_t flags, const Frame& f);
    void offerAction(const std::string& name, const std::array<std::int16_t, 4>& params);
    void pushOffered(OfferedAction line);
    bool actionString(const bhav::Instruction& in, Frame& f);
    void setActionIcon(SimObject& self, std::uint16_t flags, std::int16_t object, std::uint32_t guid, std::uint32_t index);
    std::optional<NamedCall> functionalTree(const bhav::Instruction& in, const Frame& f);
    bool foundActionStays(const bhav::Instruction& in);
    std::optional<NamedCall> foundAction(const bhav::Instruction& in);
    bool findBestObject(const bhav::Instruction& in, Frame& f);
    bool findBestInteraction(const bhav::Instruction& in);
    IdleResult idleForInput(const bhav::Instruction& in, Frame& f);
    enum class LineTest { Start, Push, PushWithTree };
    bool passesLineTest(SimObject& sim, const SimObject& object, QueuedInteraction& waiting, LineTest when);
    void queueSkipped(const SimObject& sim, SimObject& object);
    // dropLinkedInteractions, with each dropped waiting interaction's Queue Skipped function run.
    void dropLinked(QueuedInteraction& ended, const SimObject* skip);
    // Cancels as a click on the queue icon does. False when the Sim has no interaction with this id. A
    // running one is only marked, and Priority (person data 0x21) drops to 0, which tells its scripts to
    // finish.
    bool cancelInteraction(SimObject& sim, std::uint32_t id);
    void queueCancelLine(SimObject& sim);
    void noteOwnership(const SimObject& sim, const QueuedInteraction& started);
    void dropLessUrgent(SimObject& sim, bool nested, std::int16_t priority);
    void queueLast(SimObject& sim, const QueuedInteraction& interaction);
    bool alterBudget(const bhav::Instruction& in, Frame& f);
    bool pushInteraction(const bhav::Instruction& in, Frame& f);
    // Runs a pushed interaction whose line has flag 0x4 to its end now.
    void runPushedAtOnce(SimObject& sim, const SimObject& object, const QueuedInteraction& pushed);

private:
    // Reading and writing operands, Expression, fields, arrays and constants (vm_values.cpp).
    std::int16_t constant(std::uint16_t data, std::uint32_t codeOwner);
    std::int16_t constantByTemp(std::uint16_t data, std::uint32_t codeOwner);
    const std::vector<std::int16_t>& constantTable(std::uint32_t id, std::uint32_t rangeSize,
                                                   std::uint32_t codeOwner);

    // Each frame has its own stack object. Operands read the current frame's.
    // An object without a Main that started itself over has no frames left as its primitive ends.
    std::int16_t& stackObject() { return thread_.frames.empty() ? thread_.stackObjectId : thread_.frames.back().stackObjectId; }

    SimObject& me() {
        if (me_ == nullptr) {
            throw Stop{Outcome::Unsupported, "run has no 'me' object", ""};
        }
        return *me_;
    }

    World& world() {
        if (world_ == nullptr) {
            throw Stop{Outcome::Unsupported, "run has no world", ""};
        }
        return *world_;
    }

    static std::uint32_t readGuid(const std::array<std::uint8_t, 16>& o) {
        return static_cast<std::uint32_t>(o[0]) | static_cast<std::uint32_t>(o[1]) << 8 |
               static_cast<std::uint32_t>(o[2]) << 16 | static_cast<std::uint32_t>(o[3]) << 24;
    }

    std::int16_t tempValue(std::uint16_t tempIndex) {
        return slotAt(thread_.temps, tempIndex, "temp");
    }

    // Motives are floats in the game, clamped to -100..100 on every write.
    static float& motive(SimObject& object, std::int64_t index) {
        if (!object.isPerson()) {
            throw Stop{Outcome::Error, "motives on an object that is not a person",
                       std::to_string(object.id)};
        }
        if (index < 0 || static_cast<std::size_t>(index) >= kMotiveCount) {
            throw Stop{Outcome::Error, "motive number out of range", std::to_string(index)};
        }
        return object.motives[static_cast<std::size_t>(index)];
    }

    static void setMotive(SimObject& object, std::int64_t index, std::int16_t value) {
        motive(object, index) = std::clamp(static_cast<float>(value), kMotiveMin, kMotiveMax);
    }

    static std::int16_t& personData(SimObject& object, std::int64_t index) {
        if (!object.isPerson()) {
            throw Stop{Outcome::Error, "person data on an object that is not a person",
                       std::to_string(object.id)};
        }
        return slotAt(object.personData, index, "person data");
    }

    // The stack object, also one a script removed this tick, as the game still finds those by id.
    SimObject& stackData() {
        SimObject* object = world().findIncludingRemoved(stackObject());
        if (object == nullptr) {
            throw Stop{Outcome::Error, "stack object does not exist", std::to_string(stackObject())};
        }
        return *object;
    }

    // The stack object's temp [index] (data owner 0x0D). When I am my own stack object these are my
    // running temps.
    std::int16_t& stackTemp(std::uint16_t index) {
        SimObject& object = stackData();
        auto& temps = &object == &me() ? thread_.temps : object.thread.temps;
        return slotAt(temps, index, "temp");
    }

    // The definition data owner 0x33 reads: the master type's for a multi-tile object, else the
    // stack object's own.
    const objd::ObjectDefinition& stackMasterDefinition() {
        const SimObject& object = stackData();
        if (object.definition.field(objd::field::kMultiTileMasterId) == 0) {
            return object.definition;
        }
        const ObjectType* type = code_.objectType(object.definition.guid());
        const ObjectType* master = type != nullptr ? code_.multiTileMaster(*type) : nullptr;
        if (master == nullptr) {
            throw Stop{Outcome::Error, "multi-tile object without a master", hex(object.definition.guid(), 8)};
        }
        return master->definition;
    }

    CodeSource& code_;
    std::array<std::int16_t, kGlobalCount>& globals_;
    ThreadState& thread_;
    World* world_;
    SimObject* me_;
    SimRandom& rng_;
};

} // namespace ts2::sim::vm_detail
