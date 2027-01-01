// Load Where Saved 1.4.2 - a VISE plugin for GTA VI 1.0.2.1 (Xbox Series build).
//
// With "Exact load" on, loading a story save puts the player back exactly as they were when the
// save was made: same spot and facing, no respawn anim scene, same health, boosts, weapon in hand, time
// and weather; the player's vehicles stand where they were left, in the state they were in.
// Each of these has its own switch in the ini (see Config). With "Exact load" off the game loads exactly
// as it does without the mod.
//
// Saves stay the game's own. The extra state lives in a separate named blob of the save container
// (VISE save data); the game reads only its own blobs and keeps others untouched, so a save loads
// normally without this mod or without VISE.
//
// How the in-place spawn works (story scripts decompiled with openrage):
//   story000 func_033530 case 2: the spawn request is the saved position
//            (PLAYER::_SAVE_GET_PLAYER_RESPAWN_COORDS); the script puts the player there first.
//   shared type_37A367B404D78A91: the spawn provider asks MISC::_FIND_SPAWN_POSITION_FOR_PED for a
//            prepared spawn point near the save, then near home; if all fail its result is empty.
//   shared type_64F63F3786BDB864.func_8CDDE6: an empty result is retried once, then accepted;
//            func_234936 then spawns at the player's current coords, and story000 Method_12
//            picks a respawn anim scene only for a result that names a scene type.
// So during the load placement every _FIND_SPAWN_POSITION_FOR_PED for the player answers "none".
//
// How the vehicles come back (gamemodes.story000 type_2C8CD7BD1508EAF5, its save data type_71811ED271AA55BA):
//   every story save already holds the exact place and state of each personal vehicle and of the last
//   vehicles the player used (AmbientVehicleSaveData). After the save is read the engine runs the scripts'
//   save callbacks with the kind of the load: 1 and 2 = restart from a checkpoint, 4 = a story save.
//   For 1 and 2 the vehicle script puts everything back as saved; for 4 it repairs the personal vehicles,
//   parks them at home (or, with no home, near the player) and drops the others.
//   So that one callback is told "2" instead of "4". Kind 1 would do the same but reads another inventory.
//   Personal and stolen vehicles have a switch each:
//   - both on: the callback is told "2";
//   - personal only: it is told "4" first (drops the stolen ones from what was read) and then "2";
//   - stolen only: the game is left alone ("4") and the mod puts the last stolen vehicle back itself.
//   The damage comes back with the vehicle. With its switch off the mod repairs each vehicle once, when the
//   game first creates it after the load; the script stamps its id on it then (DECOR_SET_INT).
//
// How the partner comes back (the other story character, when they go along with the player):
//   the game never writes that to a save. It is a mode of a script object (gamemodes.story000
//   type_0CD268DA607DA296); its start is what the "come along" prompt next to the partner calls
//   (func_43FF72 -> func_37C2CF, within 30 m and in sight). So the mod puts the partner where they were, waits
//   until the script offers the prompt, and hands the prompt's own callback to the script the way the engine
//   does. The follow behaviour, the way they sit in a vehicle and so on are all the game's.
//
// How the bags come back: the save keeps a bag as an item of the character's inventory, contents included, but not the
//   object on the back or in the hand. While the player appears, the game puts every such bag into the trunk of a
//   vehicle nearby or, without one, deletes it for good ("Initial" spawn, shared func_832D44 -> func_7EFE4A). So the
//   mod keeps the bags out of that scan (see on_item_child), then makes the object, links it to the item and puts it
//   on (see bags_tick).

#include <vise.hpp>
#include <vise_game.hpp>
#include <vise_natives.hpp>
#include <vise_story.hpp>
#include <vise/game_ui.hpp>

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>

namespace {

using vise::NativeHandle;
using vise::Vec3;
namespace N = vise::natives;

constexpr char kModVersion[] = "1.4.2";

// ---------------------------------------------------------------------------------------------
// Game function hooks (byte-verified handlers of build 1.0.2.1)

struct NativeCtx {
    uint64_t* args;
    uint64_t* result;
    int32_t arg_count;
    int32_t reserved;
};
using Handler = void(NativeCtx*);

constexpr uint64_t kRespawnRva = 0x04461C00u; // PLAYER::_SAVE_GET_PLAYER_RESPAWN_COORDS
constexpr uint8_t kRespawnStart[] = {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE};
constexpr uint64_t kFindSpawnRva = 0x03C18F90u; // MISC::_FIND_SPAWN_POSITION_FOR_PED
constexpr uint8_t kFindSpawnStart[] = {0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x70, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x60};
// During a load the story "stash" (gamemodes.story000 type_2C8CD7BD1508EAF5.func_238967) walks the
// weapon slots of the character (shared func_636EB1: INVENTORY_GET_CHILDREN_IN_SLOT_COUNT, then
// _INVENTORY_GET_CHILDREN_IN_SLOT_ITEM per index) and for every item either removes it
// (_REMOVE_INVENTORY_ITEM(S)_BY_GUID) or puts it into the vehicle locker (shared func_634E9F: item
// metadata f_10 := vehicle inventory, f_25 := 1, then a "locker" transaction). That locker state is what
// leaves a weapon taken from the trunk as "(-)" / "(lock)" after a load. Reporting an empty slot to that
// scan means the stash finds nothing to take: nothing is removed or stowed, metadata stays as saved.
// INVENTORY::INVENTORY_GET_CHILDREN_IN_SLOT_COUNT (inventory id, GUID*, slot hash) -> count
constexpr uint64_t kSlotCountRva = 0x03E8A0D0u;
constexpr uint8_t kSlotCountStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x38, 0x48};
// Safety net: INVENTORY::_REMOVE_INVENTORY_ITEMS_BY_GUID / _REMOVE_INVENTORY_ITEM_BY_GUID (inventory id, GUID*)
constexpr uint64_t kRemoveItemsRva = 0x04A8C000u;
constexpr uint64_t kRemoveItemRva = 0x04A8BFA0u;
constexpr uint8_t kRemoveStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x34, 0x48};
// SCRIPT::_REGISTER_SAVE_DATA_STRUCT (getter, setter, load kinds, Type) and _REGISTER_SAVE_DATA_CALLBACK
// (delegate, load kinds): how a script registers what it keeps in a save.
constexpr uint64_t kRegStructRva = 0x0450B390u;
constexpr uint8_t kRegStructStart[] = {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE};
constexpr uint64_t kRegCallbackRva = 0x0450B2E0u;
constexpr uint8_t kRegCallbackStart[] = {0x56, 0x48, 0x83, 0xEC, 0x30, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE};
// Runs the registered callbacks whose kinds include `kind`, each with `kind` as its argument.
constexpr uint64_t kRunCallbacksRva = 0x029DC250u;
constexpr uint8_t kRunCallbacksStart[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57,
                                          0x55, 0x53, 0x48, 0x81, 0xEC, 0x18, 0x01, 0x00, 0x00};
constexpr uint64_t kCallbackListRva = 0x07BC4788u; // SaveCallbackList
constexpr uint64_t kAmbientVehicleSaveData = 0x9BE7E597C5321AD9ull; // type name hash
constexpr uint32_t kLoadStorySave = 4u, kLoadCheckpoint = 2u, kLoadCheckpoints = 3u;
// PLAYER::_SET_PLAYER_{HEALTH,STAMINA,SPECIAL_ABILITY}_BOOST_ACTIVE (ped, on, silent). The game has no getter,
// and changes a boost only through these three.
constexpr uint64_t kBoostRva[3] = {0x04507F50u, 0x04508430u, 0x045082A0u};
constexpr uint8_t kBoostStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x38, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x5E};
constexpr uint64_t kBoostNative[3] = {N::PLAYER::_SET_PLAYER_HEALTH_BOOST_ACTIVE, N::PLAYER::_SET_PLAYER_STAMINA_BOOST_ACTIVE,
                                      N::PLAYER::_SET_PLAYER_SPECIAL_ABILITY_BOOST_ACTIVE};
// DECORATOR::DECOR_SET_INT (entity, decorator, value)
constexpr uint64_t kDecorSetIntRva = 0x03CDA220u;
constexpr uint8_t kDecorSetIntStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x38, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x43};
// STATS::_STAT_CHARACTER_CONDITION_EVENT (character, condition): hunger ends the health boost, tiredness the
// stamina one.
constexpr uint64_t kConditionRva = 0x04463490u;
constexpr uint8_t kConditionStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x2A};
constexpr uint32_t kHungryAndTired = 0xC277344Cu;
constexpr uint32_t joaat(const char* s) // lower case only
{
    uint32_t h = 0;
    for (; *s; ++s) {
        h += static_cast<uint8_t>(*s);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    return h + (h << 15);
}
constexpr uint32_t kVehicleIdDecor = 0x45EEBD7Du; // int: the vehicle script's own id, the same after a load
// Natives not wrapped by the SDK (signatures from VISE docs and the game's own scripts).
constexpr uint64_t kCreateVehicle = 0x5649534543525631ull;        // VISE::_CREATE_VEHICLE u64,v3,f32->i32
constexpr uint64_t kEntitiesNearPoint = N::ENTITY::_GET_ENTITIES_NEAR_POINT; // v3,f32,set,i32->i32
constexpr uint64_t kCreateItemset = N::ITEMSETS::CREATE_ITEMSET;           // b->set
constexpr uint64_t kDestroyItemset = N::ITEMSETS::DESTROY_ITEMSET;         // set->
constexpr uint64_t kItemsetSize = N::ITEMSETS::GET_ITEMSET_SIZE;           // set->i32
constexpr uint64_t kItemsetItem = N::ITEMSETS::GET_INDEXED_ITEM_IN_ITEMSET; // i32,set->item
constexpr uint64_t kVehicleFromItem = N::MISC::_GET_VEHICLE_FROM_INDEXED_ITEM; // item->h
constexpr uint64_t kObjectFromItem = N::MISC::_GET_OBJECT_FROM_INDEXED_ITEM;   // item->h
constexpr int32_t kEntityTypeVehicle = 2, kEntityTypeObject = 3;
// Two functions of the engine that tell whether a door object has a key. _GET_DOOR_FROM_ENTITY crashes the game
// on one that has none, so it is only called after them.
constexpr uint64_t kEntityFromHandleRva = 0x0133BBD0u; // const NativeHandle* -> entity or null
constexpr uint8_t kEntityFromHandleStart[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0xF6, 0xB6, 0x0F, 0xFF, 0x48, 0x85, 0xC0, 0x74, 0x1E, 0x48};
constexpr uint64_t kDoorKeyRva = 0x052CAC70u; // entity, uint64_t[2]: all zero = no key
constexpr uint8_t kDoorKeyStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0xC5, 0xF8, 0x57, 0xC0, 0xC5, 0xF8, 0x11, 0x02, 0x8B, 0x81};
// The damage of single vehicle parts. The engine's own functions: handle -> vehicle or null; id at +0x9C of the vehicle ->
// its part damage or null (nothing damaged yet); all parts of a group, checked only because read_parts walks the list the
// same way.
constexpr uint64_t kVehicleFromHandleRva = 0x00D35050u;
constexpr uint8_t kVehicleFromHandleStart[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x76, 0x22, 0x70, 0xFF, 0x48, 0x85, 0xC0, 0x74, 0x1E, 0x48};
constexpr uint64_t kPartDamageRva = 0x04DB7B80u;
constexpr uint8_t kPartDamageStart[] = {0xB8, 0x11, 0x05, 0x00, 0x00, 0x48, 0x8D, 0x15, 0x24, 0x78, 0xE0, 0x05, 0xC4, 0xE2, 0x78, 0xF7};
constexpr uint64_t kPartsOfGroupRva = 0x000F0100u;
constexpr uint8_t kPartsOfGroupStart[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55,
                                          0x53, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x81, 0x4C, 0x01, 0x00, 0x00};
// The prompt "come along" (see the top of the file). PLAYER::_REGISTER_INTERACTION_GROUP (kind, v3, ped, v3, ...) -> group,
// _ADD_INTERACTION_OPTION (group, kind) -> option, _GRANT_INTERACTION (option): the script allows the option now.
// Of the partner's two options of this kind only "come along" is ever granted; the other one hands over an item.
constexpr uint64_t kPromptGroupRva = 0x04504DD0u;
constexpr uint8_t kPromptGroupStart[] = {0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00, 0x83, 0x79, 0x10, 0x00};
constexpr uint64_t kPromptOptionRva = 0x044FBFC0u;
constexpr uint8_t kPromptOptionStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x33};
constexpr uint64_t kPromptGrantRva = 0x04502530u;
constexpr uint8_t kPromptGrantStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x27};
constexpr uint32_t kPromptGroupKind = 0xE9046CE3u, kPromptOptionKind = 0xB001E5EDu;
// Three functions of the engine: option id -> option or null; script thread id -> thread or null; put a callback
// into the queue of a script thread.
constexpr uint64_t kOptionFromIdRva = 0x009E4C30u;
constexpr uint8_t kOptionFromIdStart[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x36, 0x79, 0xED, 0xFF, 0x48, 0x85, 0xC0, 0x74, 0x1E, 0x48};
constexpr uint64_t kThreadFromIdRva = 0x04F61F30u;
constexpr uint8_t kThreadFromIdStart[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0x85, 0xC9, 0x75, 0x08, 0x31, 0xC0, 0x48, 0x83, 0xC4, 0x20, 0x5E};
constexpr uint64_t kQueueCallbackRva = 0x00AEC460u;
constexpr uint8_t kQueueCallbackStart[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57,
                                           0x55, 0x53, 0x48, 0x81, 0xEC, 0x98, 0x01, 0x00, 0x00, 0x44};
constexpr size_t kOptionCallbackCount = 0x864u, kOptionCallbacks = 0x868u; // PromptCallback[count], 16 at most
constexpr size_t kThreadState = 0x344u;                                    // 1 to 3 = alive
// Bags (shared type_F11F61F23A71F0E2): OBJECT::CREATE_OBJECT_NO_OFFSET (11 cells, the last the task type) and
// _CREATE_KIT_OBJECT_ASYNC (kind, v3, v3, b, owner, task type), see on_create_object.
constexpr uint64_t kCreateObjectRva = 0x04C129C0u;
constexpr uint8_t kCreateObjectStart[] = {0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x60, 0x83, 0x79, 0x10, 0x00};
constexpr uint64_t kCreateKitRva = 0x03E838F0u;
constexpr uint8_t kCreateKitStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x58, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x65};
// INVENTORY::_INVENTORY_GET_INVENTORY_ITEM_CHILD (inventory id, parent InventoryItemData*, index, out InventoryItemData*),
// what the scripts list bags with (shared func_59EB92), and ITEMDATABASE_FILLOUT_ITEM_INFO (item, out*, 0).
// INVENTORY::_INVENTORY_GET_CHILDREN_IN_SLOT_ITEM (inventory id, GUID*, slot, index, out InventoryItemData*) -> bool
constexpr uint64_t kSlotChildRva = 0x03E8A130u;
constexpr uint8_t kSlotChildStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x46, 0x48};
constexpr uint64_t kItemChildRva = 0x03E8A3F0u;
constexpr uint8_t kItemChildStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x3D, 0x48};
constexpr uint64_t kItemInfoRva = 0x03E8CF10u;
constexpr uint8_t kItemInfoStart[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x39, 0x48};
constexpr uint64_t kCreateObject = 0x5649534543524F31ull; // VISE::_CREATE_OBJECT u64,v3,b->i32
constexpr uint32_t kCarrySlot = 0x5E21B84Fu, kCarryItem = 0xADD53A2Du;       // what a character carries hangs from this item
constexpr uint32_t kBagSlotBack = 0x2A0DE6F6u, kBagSlotHand = 0x42ED18B0u;   // its slots for bags
constexpr uint32_t kBagContents = 0xE2F17C38u, kBagCategory = 0x5E6761A0u;
constexpr uint32_t kBagPlain = 0x8BCE06CAu;  // the kind of object the scripts take when the item names none
constexpr uint32_t kBagConfig = 0xF381087Cu; // the carry config of bags
constexpr uint64_t kBagModels[] = {0xCC8B2EC5037E818Dull, 0x419A2B6C5F4CEA18ull, 0x57147A01FDD70491ull};
constexpr uint32_t kBagPlaces[] = {joaat("human_duffle_back"), joaat("human_left_hand"), joaat("human_right_hand"),
                                   joaat("human_rucksack_back")};
constexpr int32_t kStaysInSeat = 51;  // ped config flag: a passenger does not move over to an empty driver's seat
constexpr int32_t kPartnerOwner = 15; // the rank the partner mode takes the character with
// VISE's own natives for outfit collections (VISE docs, luau-cookbook "Dressing a Ped From an Outfit Collection"
// and "Reading an Outfit Collection's Items"; tested there in game 1.0.2.1).
constexpr uint64_t kOutfitItem = 0x564953454F434931ull; // VISE::_GET_OUTFIT_COLLECTION_ITEM i32,i32->u64
constexpr uint64_t kOutfitLoad = 0x564953454F434C31ull; // VISE::_LOAD_OUTFIT_COLLECTION i32->b

// ---------------------------------------------------------------------------------------------
// Config: what exact load puts back besides the place (load-where-saved.ini), one switch per thing;
// 0 = the game does it as usual. Read once, before the hooks go in.

struct Config {
    bool personal_vehicles = true; // the player's own vehicles stay where they were left
    bool stolen_vehicles = true;   // other vehicles the player used are kept
    bool vehicle_damage = true;    // 0 = kept vehicles come back repaired
    bool sit_in_vehicle = true;
    bool carried_items = true;
    bool outfit = true;            // clothes, masks, glasses, caps
    bool health = true;
    bool armour = true;
    bool weapon_in_hand = true;
    bool boost[3] = {true, true, true}; // health, stamina, special ability
    bool ability_meter = true;
    bool waypoint = true;
    bool time = true;
    bool weather = true;
    bool partner = true;           // the other character goes along again
    bool partner_state = true;     // their health, armour, boosts and clothes
    bool vehicle_details = true;   // roof, lights, open doors
    bool bags = true;              // bags on the back and in the hands, the partner's too
    bool clip = true;              // rounds left in the weapon in hand
    bool camera = true;            // where the player looked
    bool cover = true;             // a black screen until everything is in its place
    bool exit_doors = true;        // a save made indoors: the way out is unlocked; needs no mod state in the save
};
Config cfg;

struct ConfigKey {
    const wchar_t* key;
    const char* name;
    bool* value;
};
const ConfigKey kConfigKeys[] = {
    {L"keep_personal_vehicles", "keep_personal_vehicles", &cfg.personal_vehicles},
    {L"keep_stolen_vehicles", "keep_stolen_vehicles", &cfg.stolen_vehicles},
    {L"restore_vehicle_damage", "restore_vehicle_damage", &cfg.vehicle_damage},
    {L"sit_in_vehicle", "sit_in_vehicle", &cfg.sit_in_vehicle},
    {L"restore_vehicle_details", "restore_vehicle_details", &cfg.vehicle_details},
    {L"keep_partner", "keep_partner", &cfg.partner},
    {L"restore_partner_state", "restore_partner_state", &cfg.partner_state},
    {L"keep_carried_items", "keep_carried_items", &cfg.carried_items},
    {L"keep_bags", "keep_bags", &cfg.bags},
    {L"restore_outfit", "restore_outfit", &cfg.outfit},
    {L"restore_health", "restore_health", &cfg.health},
    {L"restore_armour", "restore_armour", &cfg.armour},
    {L"restore_weapon_in_hand", "restore_weapon_in_hand", &cfg.weapon_in_hand},
    {L"restore_ammo_in_clip", "restore_ammo_in_clip", &cfg.clip},
    {L"keep_health_boost", "keep_health_boost", &cfg.boost[0]},
    {L"keep_stamina_boost", "keep_stamina_boost", &cfg.boost[1]},
    {L"keep_focus_boost", "keep_focus_boost", &cfg.boost[2]},
    {L"restore_focus_meter", "restore_focus_meter", &cfg.ability_meter},
    {L"restore_camera", "restore_camera", &cfg.camera},
    {L"restore_waypoint", "restore_waypoint", &cfg.waypoint},
    {L"restore_time", "restore_time", &cfg.time},
    {L"restore_weather", "restore_weather", &cfg.weather},
    {L"cover_screen", "cover_screen", &cfg.cover},
    {L"unlock_exit_doors", "unlock_exit_doors", &cfg.exit_doors},
};

// ---------------------------------------------------------------------------------------------
// The state kept in the save

constexpr char kBlobName[] = "load-where-saved";
constexpr uint32_t kMagic = 0x3153574Cu; // "LWS1"
constexpr uint16_t kVersion = 3;

enum : uint32_t {
    kInVehicle = 1u,
    kHasVehicle = 2u,
    kHasWeather = 4u,
    kAirborne = 8u, // the aircraft
    kOnWater = 16u, // the vehicle
    kEngineOn = 32u,
    kHasWaypoint = 64u,
    kHasCamera = 256u,
    kOnFire = 512u, // the vehicle
    kSeatExact = 128u // `seat` is the seat the player was in; without it (before 1.2.1) 0 can also mean the driver
};

#pragma pack(push, 1)
struct State {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint32_t crc;       // crc32 of everything after this field
    uint32_t character; // PLAYER::_GET_PLAYER_CHARACTER_HASH
    uint32_t flags;
    float px, py, pz, heading;
    int32_t health;
    uint32_t weapon;
    int32_t clock_h, clock_m, clock_s;
    uint32_t weather_prev, weather_next;
    float weather_blend;
    uint64_t veh_model;
    float vx, vy, vz, vheading;
    float veh_body, veh_engine, veh_petrol;
    int32_t seat;
    // Since version 2; a version 1 block ends here.
    uint32_t veh_id; // kVehicleIdDecor, 0 = the game does not keep this vehicle
    float rx, ry, rz;
    float vel_x, vel_y, vel_z;
    float veh_tank, veh_dirt; // < 0 = unknown, like `ability` and `armour`
    uint32_t veh_tyres;       // burst tyres, one bit each
    uint32_t boosts;          // bit 0 health, 1 stamina, 2 special ability
    float ability;            // special ability meter, share of full
    float armour[6];
    float wx, wy, wz;
    // Since version 3.
    float cam_heading, cam_pitch; // relative to the player
    int32_t clip;                 // rounds in the weapon in hand, < 0 = unknown
    uint8_t roof;                 // 0 up, 1 down, kUnknown
    uint8_t lights;               // the switch: 0 automatic, 1 off, 2 on, kUnknown
    uint8_t reserved[2];
    float door[6]; // how far open, 0 to 1, < 0 = unknown
};
#pragma pack(pop)
constexpr size_t kStateV1Size = offsetof(State, veh_id);
constexpr size_t kStateV2Size = offsetof(State, cam_heading);
static_assert(kStateV1Size == 108u && kStateV2Size == 192u);
constexpr uint8_t kUnknown = 0xFFu;

void no_details(State& s)
{
    s.clip = -1;
    s.roof = s.lights = kUnknown;
    for (float& d : s.door)
        d = -1.0f;
}

// How far the game's place may be from the mod's when both come from one save: the state can be a second old, and in a
// fast vehicle that is a long way.
float place_slack(const State& s)
{
    const float v2 = (s.flags & kInVehicle) && s.version >= 2u ? s.vel_x * s.vel_x + s.vel_y * s.vel_y : 0.0f;
    return 15.0f + (std::isfinite(v2) ? 1.5f * std::fmin(std::sqrt(v2), 100.0f) : 0.0f);
}

uint32_t crc32(const uint8_t* p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

uint32_t state_crc(const State& s, size_t size)
{
    const auto* b = reinterpret_cast<const uint8_t*>(&s);
    constexpr size_t off = offsetof(State, crc) + sizeof(uint32_t);
    return crc32(b + off, size - off);
}

// Checks a block read from a save (`size` bytes, the rest of `s` zero) and fills in what an older one lacks.
bool state_ok(State& s, uint32_t size)
{
    const size_t want = s.version == 1u ? kStateV1Size : s.version == 2u ? kStateV2Size : sizeof(State);
    if (s.magic != kMagic || s.version == 0u || s.version > kVersion || size != want || s.size != want ||
        s.crc != state_crc(s, want) || !std::isfinite(s.px) || !std::isfinite(s.py) || !std::isfinite(s.pz))
        return false;
    if (s.version == 1u) {
        s.veh_tank = s.veh_dirt = s.ability = -1.0f;
        for (float& a : s.armour)
            a = -1.0f;
    }
    if (s.version < 3u)
        no_details(s);
    return true;
}

// ---------------------------------------------------------------------------------------------
// More blocks in the save, taken together with the main one: every vehicle the game keeps (where it stands, what
// condition it is in), the damage of their parts, what the player wears, the other story character,
// the bags of both and their long guns.

constexpr char kVehBlobName[] = "load-where-saved-vehicles";
constexpr char kOutfitBlobName[] = "load-where-saved-outfit";
constexpr char kPartnerBlobName[] = "load-where-saved-partner";
constexpr char kBagBlobName[] = "load-where-saved-bags";
constexpr char kLongBlobName[] = "load-where-saved-longguns";
constexpr char kPartsBlobName[][28] = {"load-where-saved-parts", "load-where-saved-parts2"};
constexpr uint32_t kPartsMagic = 0x3144574Cu;   // "LWD1"
constexpr uint32_t kLongMagic = 0x314C574Cu;    // "LWL1"
constexpr uint32_t kBagMagic = 0x3142574Cu;     // "LWB1"
constexpr uint32_t kPartnerMagic = 0x3150574Cu; // "LWP1"
constexpr uint32_t kVehMagic = 0x3156574Cu;    // "LWV1"
constexpr uint32_t kOutfitMagic = 0x314F574Cu; // "LWO1"
constexpr uint16_t kExtraVersion = 1;
constexpr uint32_t kMaxVehicles = 56, kMaxOutfitItems = 400, kMaxBags = 12;
constexpr float kVehicleScanRadius = 1500.0f;
constexpr int32_t kMaxScanItems = 1024; // of one search around the player

#pragma pack(push, 1)
struct VehRec {
    uint32_t id; // kVehicleIdDecor
    uint32_t flags; // bit 0: engine running, bit 1: on fire
    uint64_t model;
    float x, y, z, heading;
    float rx, ry, rz;
    float body, engine, tank, petrol, dirt; // < 0 = unknown
    uint32_t tyres;
};
struct ExtraHead {
    uint32_t magic;
    uint16_t version;
    uint16_t count;
    uint32_t crc;   // crc32 of everything after this field, as far as the block is used
    uint32_t stamp; // crc of the main block taken in the same save: the three belong together
};
struct VehBlob {
    ExtraHead head;
    VehRec rec[kMaxVehicles];
};
struct OutfitBlob {
    ExtraHead head;
    uint32_t character;
    uint32_t reserved;
    uint64_t item[kMaxOutfitItems]; // "<variant><item hash>" as the outfit collection natives take them
};
enum : uint32_t {
    kPartnerSeen = 1u,      // they were in the world: place, health, armour and items are theirs
    kPartnerAlong = 2u,     // they went along with the player
    kPartnerInVehicle = 4u, // in the vehicle the player was in, in `seat`
    kPartnerBeside = 8u     // no place of their own (in some other vehicle): next to the player
};
struct PartnerBlob {
    ExtraHead head;
    uint32_t character;
    uint32_t flags;
    float x, y, z, heading;
    int32_t health;
    float armour[6];
    int32_t seat;
    uint32_t boosts; // as in State; also known while they are not in the world
    uint32_t reserved;
    uint64_t item[kMaxOutfitItems];
};
constexpr uint32_t kBagLinked = 1u; // it belongs to an item of the inventory
struct BagRec {
    uint32_t character;
    uint32_t flags;
    uint32_t slot, item; // in the inventory
    uint32_t type;       // the kind of object
    uint32_t where;      // the place on the body, one of kBagPlaces
    uint32_t contents;   // how many things are in it (for the log)
    uint32_t reserved;
    uint64_t model;
    uint64_t guid[2]; // of the item
    struct Guid {
        alignas(16) uint64_t g[2];
    };
    Guid guid_aligned() const { return Guid{{guid[0], guid[1]}}; }
};
struct BagBlob {
    ExtraHead head;
    BagRec rec[kMaxBags];
};
// Long guns that hang on the characters. The game allows two of them and counts by the records of the inventory, not by
// what is seen on the character: one that is recorded as carried but hangs nowhere takes a place for good, and the next
// one picked up falls to the ground (HasSpaceForWeaponGuid 0x01614B50). So only those in this block are kept from the
// story stash on a load; the rest is left to the game, which puts it away as it always does.
struct LongRec {
    uint32_t character, item;
    uint64_t guid[2]; // both 0: known by the item only
};
struct LongBlob {
    ExtraHead head;
    uint32_t seen; // bit per char_index: this character was looked at
    uint32_t reserved;
    LongRec rec[16];
};
// Body, engine and tank health are averages over the parts of a group. Written back, an average goes into every part
// alike, so one broken hose comes back as a damaged engine, which then dies. So the damage of each part is kept.
struct PartCell {
    uint32_t name; // of the part; a vehicle starts with a cell {VehRec::id, how many parts follow}, where id 0 is the
                   // vehicle of the main block when the game does not keep it
    uint32_t raw;  // a float, as _GET_VEHICLE_PART_RAW_DAMAGE gives it; a part that is not listed has no damage
};
struct PartsBlob {
    ExtraHead head; // count: cells
    PartCell cell[510];
};
#pragma pack(pop)
static_assert(sizeof(PartCell) == 8u && sizeof(PartsBlob) == 4096u);
constexpr uint32_t kPartsBlobs = 2;
static_assert(sizeof(LongRec) == 24u && sizeof(LongBlob) == 408u);
static_assert(sizeof(BagRec) == 56u && sizeof(BagBlob) <= 4096);
static_assert(sizeof(VehBlob) <= 4096 && sizeof(OutfitBlob) <= 4096 && sizeof(PartnerBlob) <= 4096, "a VISE save blob holds 4096 bytes");
constexpr size_t kExtraCrcStart = offsetof(ExtraHead, crc) + sizeof(uint32_t);

size_t veh_blob_used(uint32_t n) { return sizeof(ExtraHead) + n * sizeof(VehRec); }
size_t bag_blob_used(uint32_t n) { return sizeof(ExtraHead) + n * sizeof(BagRec); }
size_t long_blob_used(uint32_t n) { return offsetof(LongBlob, rec) + n * sizeof(LongRec); }
size_t parts_blob_used(uint32_t n) { return sizeof(ExtraHead) + n * sizeof(PartCell); }
size_t outfit_blob_used(uint32_t n) { return offsetof(OutfitBlob, item) + n * sizeof(uint64_t); }
size_t partner_blob_used(uint32_t n) { return offsetof(PartnerBlob, item) + n * sizeof(uint64_t); }

template <class B>
void seal_extra(B& b, uint32_t magic, size_t used, uint32_t stamp)
{
    b.head.magic = magic;
    b.head.version = kExtraVersion;
    b.head.stamp = stamp;
    b.head.crc = crc32(reinterpret_cast<const uint8_t*>(&b) + kExtraCrcStart, used - kExtraCrcStart);
}

bool extra_ok(const ExtraHead& h, const void* b, uint32_t got, size_t used, uint32_t magic, uint32_t stamp)
{
    return h.magic == magic && h.version == kExtraVersion && got == used && h.stamp == stamp &&
           h.crc == crc32(static_cast<const uint8_t*>(b) + kExtraCrcStart, used - kExtraCrcStart);
}

bool veh_blob_ok(const VehBlob& b, uint32_t got, uint32_t stamp)
{
    return b.head.count <= kMaxVehicles && extra_ok(b.head, &b, got, veh_blob_used(b.head.count), kVehMagic, stamp);
}

bool bag_blob_ok(const BagBlob& b, uint32_t got, uint32_t stamp)
{
    return b.head.count <= kMaxBags && extra_ok(b.head, &b, got, bag_blob_used(b.head.count), kBagMagic, stamp);
}

bool long_blob_ok(const LongBlob& b, uint32_t got, uint32_t stamp)
{
    return b.head.count <= std::size(b.rec) && extra_ok(b.head, &b, got, long_blob_used(b.head.count), kLongMagic, stamp);
}

bool parts_blob_ok(const PartsBlob& b, uint32_t got, uint32_t stamp)
{
    return b.head.count <= std::size(b.cell) && extra_ok(b.head, &b, got, parts_blob_used(b.head.count), kPartsMagic, stamp);
}

bool outfit_blob_ok(const OutfitBlob& b, uint32_t got, uint32_t stamp)
{
    return b.head.count <= kMaxOutfitItems &&
           extra_ok(b.head, &b, got, outfit_blob_used(b.head.count), kOutfitMagic, stamp);
}

bool partner_blob_ok(const PartnerBlob& b, uint32_t got, uint32_t stamp)
{
    return b.head.count <= kMaxOutfitItems &&
           extra_ok(b.head, &b, got, partner_blob_used(b.head.count), kPartnerMagic, stamp) && std::isfinite(b.x) &&
           std::isfinite(b.y) && std::isfinite(b.z) && std::isfinite(b.heading);
}

VehBlob g_veh_pending{};
OutfitBlob g_out_pending{};
PartnerBlob g_part_pending{};
BagBlob g_bags_pending{};
bool g_veh_valid = false, g_out_valid = false, g_part_valid = false, g_bags_valid = false;

// ---------------------------------------------------------------------------------------------
// Plugin state

struct Shared { // touched by the detours on the game's script thread
    std::atomic<bool> enabled{true};
    std::atomic<uint64_t> armed_ms{0};
    std::atomic<float> sx{0}, sy{0}, sz{0};
    std::atomic<uint64_t> ped_lo{0}, ped_hi{0};
    std::atomic<bool> ped_known{false};
    std::atomic<uint32_t> blocked{0};
    std::atomic<uint32_t> blocked_at_arm{0}; // blocked spawn queries when this load was armed
    // diagnostics (detours only bump these; the tick logs them)
    std::atomic<uint32_t> d_resp_calls{0}, d_resp_armed{0}, d_find_calls{0}, d_rej_window{0}, d_rej_argc{0}, d_rej_far{0}, d_rej_ped{0};
    std::atomic<float> d_min_dist{1e9f}, d_rx{0}, d_ry{0}, d_fx{0}, d_fy{0};
    std::atomic<int> loading{-1};
    std::atomic<uint64_t> loading_off_ms{0};
};
Shared s;

enum class Phase { idle, wait_ready, settle, vehicle_wait, vehicle_model, vehicle_create, vehicle_find, seat, done };

struct Plugin {
    vise::Host host{nullptr};
    vise_handle_t tick{}, h_respawn{}, h_find{}, h_rm1{}, h_rm2{}, h_count{};
    Handler* orig_respawn = nullptr;
    Handler* orig_find = nullptr;
    Handler* orig_rm1 = nullptr;
    Handler* orig_rm2 = nullptr;
    Handler* orig_count = nullptr;
    vise_handle_t h_item_child{};
    Handler* orig_item_child = nullptr;
    vise_handle_t h_slot_child{};
    Handler* orig_slot_child = nullptr;
    vise_handle_t h_reg_struct{}, h_reg_callback{}, h_run_callbacks{}, h_boost[3]{}, h_condition{}, h_decor{};
    Handler* orig_decor = nullptr;
    Handler* orig_reg_struct = nullptr;
    Handler* orig_reg_callback = nullptr;
    Handler* orig_boost[3]{};
    Handler* orig_condition = nullptr;
    wchar_t ini[MAX_PATH * 2]{};

    vise_gameui_api_v1 ui{};
    bool ui_ok = false;
    uint32_t section = 0, row = 0;
    bool row_tried = false;

    // save data
    uint64_t generation = 0;
    bool have_generation = false;
    double capture_timer = 0.0;
    using HoldSaves = uint32_t(__cdecl*)(DWORD);
    HoldSaves hold = nullptr; // ViceHook bridge of VISE: holds autosave and story save requests
    double hold_cooldown = 0.0;
    int pause_keys[8]{VK_ESCAPE};
    int pause_key_count = 1;
    bool pause_was_down = false;
    using XInputGetStateFn = DWORD(WINAPI*)(DWORD, void*);
    XInputGetStateFn xinput = nullptr;

    // restore
    Phase phase = Phase::idle;
    State pending{};
    bool pending_valid = false;
    uint64_t pending_gen = 0;
    bool rearm_weapon = false;
    double rearm_left = 0.0;
    double timer = 0.0;
    uint32_t seen_blocked = 0;
    NativeHandle veh{};       // the saved vehicle, once found
    double search_left = 0.0; // to the next search for it
    double hold_search_left = 0.0; // the same for hold_tick: sharing one timer could starve the restore
    bool held = false;        // the player (and an aircraft) is frozen until seated
    int seat_tries = 0;       // warps into the saved vehicle so far
    bool seat_seen = false;   // the player was in it at the last check
    bool seat_locked = false; // kStaysInSeat is set by the mod, on:
    NativeHandle seat_locked_ped{};
    // restore_vehicle_damage=0: the vehicles already seen since the load, and whether it was one the mod placed.
    bool repair_armed = false;
    uint32_t repair_epoch = 0, repair_cursor = 0, repaired_count = 0;
    uint32_t repaired[64]{};
    vise_handle_t h_create_object{};
    Handler* orig_create_object = nullptr;
    vise_handle_t h_prompt_group{}, h_prompt_option{}, h_prompt_grant{};
    Handler* orig_prompt_group = nullptr;
    Handler* orig_prompt_option = nullptr;
    Handler* orig_prompt_grant = nullptr;
};
Plugin g;

uint64_t now_ms() { return GetTickCount64(); }

void logf(vise_log_level_t lvl, const char* fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0)
        g.host.log(lvl, std::string_view(buf, static_cast<size_t>(n) < sizeof buf ? n : sizeof buf - 1));
}

// ---------------------------------------------------------------------------------------------
// Detours (game script thread; no natives, no logging)

bool loading_now()
{
    const int l = s.loading.load(std::memory_order_relaxed);
    if (l != 0) // 1 = loading screen up, -1 = no tick yet (the first load from the title)
        return true;
    return now_ms() - s.loading_off_ms.load(std::memory_order_relaxed) < 60000u;
}

bool window_open()
{
    const uint64_t armed = s.armed_ms.load();
    if (!armed)
        return false;
    const uint64_t now = now_ms();
    if (now - armed > 45000u)
        return false;
    const uint64_t off = s.loading_off_ms.load();
    return !(off > armed && s.loading.load() == 0 && now - off > 3000u);
}

// Event ring for the diagnostics: the detours only store plain numbers, the tick prints them.
struct Ev {
    uint64_t ms;
    uint8_t type; // 1 slot count, 2 spawn query, 3 respawn coords, 4 item removal, 5 save callbacks
    uint8_t flag;
    int32_t i0;
    uint32_t u0, u1, u2;
    float f0, f1, f2;
};
constexpr uint32_t kEvCap = 1024;
Ev g_ev[kEvCap];
std::atomic<uint32_t> g_ev_head{0};

void ev_push(uint8_t type, uint8_t flag, int32_t i0, uint32_t u0, uint32_t u1, uint32_t u2, float f0, float f1, float f2)
{
    const uint32_t h = g_ev_head.fetch_add(1);
    Ev& e = g_ev[h % kEvCap];
    e = Ev{GetTickCount64(), type, flag, i0, u0, u1, u2, f0, f1, f2};
}

// ---------------------------------------------------------------------------------------------
// Vehicles: the vehicle script's save callback (see the top of the file)

struct SaveCallback {
    uint8_t kinds;
    uint8_t pad[3];
    uint32_t script;
    uint32_t delegate; // the engine's id of the callback
};
static_assert(sizeof(SaveCallback) == 12);
struct SaveCallbackList {
    uint32_t capacity, count;
    const SaveCallback* data;
};
using RunCallbacks = void(uint32_t count, const SaveCallback* list, uint32_t kind);
RunCallbacks* g_orig_run_callbacks = nullptr;
uint64_t g_image = 0;
std::atomic<bool> g_vehicle_struct_seen{false}; // the next callback registered is the vehicle script's
std::atomic<bool> g_vehicle_known{false};
std::atomic<uint32_t> g_vehicle_script{0}, g_vehicle_delegate{0};

void on_reg_struct(NativeCtx* ctx)
{
    if (ctx && ctx->arg_count == 4 && ctx->args && ctx->args[3]) {
        // As the engine reads it: Type -> tagged type handle -> 64-bit name hash.
        const uint64_t handle = *reinterpret_cast<const uint64_t*>(ctx->args[3] + 0x10u);
        const uint64_t type = handle & ~7ull;
        if ((handle & 3u) != 1u && type && *reinterpret_cast<const uint64_t*>(type + 0x10u) == kAmbientVehicleSaveData)
            g_vehicle_struct_seen = true;
    }
    g.orig_reg_struct(ctx);
}

void on_reg_callback(NativeCtx* ctx)
{
    const bool vehicles = g_vehicle_struct_seen.exchange(false) && ctx && ctx->arg_count == 2 && ctx->args &&
                          static_cast<uint32_t>(ctx->args[1]) == 7u;
    g.orig_reg_callback(ctx);
    if (!vehicles || !g_image)
        return;
    const auto* list = reinterpret_cast<const SaveCallbackList*>(g_image + kCallbackListRva);
    if (!list->count || !list->data)
        return;
    const SaveCallback& last = list->data[list->count - 1u];
    g_vehicle_script = last.script;
    g_vehicle_delegate = last.delegate;
    g_vehicle_known = true;
}

void on_run_callbacks(uint32_t count, const SaveCallback* list, uint32_t kind)
{
    const uint32_t k = kind & 0xFFu;
    uint32_t at = count;
    if (s.enabled.load() && cfg.personal_vehicles && (k & kLoadStorySave) && !(k & kLoadCheckpoints) && g_vehicle_known.load())
        for (at = 0; at < count; ++at)
            if (list[at].script == g_vehicle_script.load() && list[at].delegate == g_vehicle_delegate.load() &&
                (list[at].kinds & kLoadCheckpoint))
                break;
    ev_push(5, at >= count ? 0 : cfg.stolen_vehicles ? 1 : 2, static_cast<int32_t>(at), k, count, g_vehicle_known.load() ? 1u : 0u,
            0, 0, 0);
    if (at >= count) {
        g_orig_run_callbacks(count, list, kind);
        return;
    }
    g_orig_run_callbacks(at, list, kind);
    if (!cfg.stolen_vehicles) // as a story save first: the script forgets the stolen vehicles it just read
        g_orig_run_callbacks(1u, list + at, kind);
    g_orig_run_callbacks(1u, list + at, kLoadCheckpoint);
    g_orig_run_callbacks(count - at - 1u, list + at + 1u, kind);
}

// The vehicles the vehicle script has just stamped with their id (only watched with restore_vehicle_damage=0).
struct Stamped {
    uint64_t lo, hi;
    uint32_t id;
};
constexpr uint32_t kStampCap = 64;
Stamped g_stamp[kStampCap];
std::atomic<uint32_t> g_stamp_head{0};
std::atomic<uint32_t> g_stamp_mark{0}, g_load_epoch{0}; // where the current load began

void on_decor_set_int(NativeCtx* ctx)
{
    g.orig_decor(ctx);
    if (!ctx || ctx->arg_count != 4 || !ctx->args || static_cast<uint32_t>(ctx->args[2]) != kVehicleIdDecor)
        return;
    const uint32_t h = g_stamp_head.load();
    g_stamp[h % kStampCap] = Stamped{ctx->args[0], ctx->args[1], static_cast<uint32_t>(ctx->args[3])};
    g_stamp_head.store(h + 1u);
}

// ---------------------------------------------------------------------------------------------
// Boosts: which are on, as the game's scripts set them

struct Boost {
    std::atomic<uint64_t> ped_lo{0}, ped_hi{0};
    std::atomic<bool> on{false};
};
Boost g_boost[3];
std::atomic<bool> g_own_boost_call{false};
std::atomic<uint32_t> g_script_boosts{0}; // boosts the scripts switched on since the last tick: theirs from then on
std::atomic<uint32_t> g_conditions[3];     // by char_index, the last for an unknown one: 1 hungry, 2 tired
constexpr uint32_t kCharacters[2] = {0x072B3FF4u, 0xD058819Fu}; // player_jason, player_lucia
int char_index(uint32_t hash) { return hash == kCharacters[0] ? 0 : hash == kCharacters[1] ? 1 : -1; }

void note_boost(int b, uint64_t lo, uint64_t hi, bool on)
{
    Boost& e = g_boost[b];
    if (!on && (e.ped_lo.load() != lo || e.ped_hi.load() != hi))
        return; // off for the character the player has just left
    e.ped_lo = lo;
    e.ped_hi = hi;
    e.on = on;
}

// The boosts of each story character. The scripts keep them on only for the one who is played and give them back at
// a switch; the engine knows nothing of the other's.
struct CharBoosts {
    uint32_t on = 0;        // as of the last time this character was played
    uint32_t late = 0;      // went off just now: by itself, or because the player is switching away
    double late_left = 0.0;
    uint32_t own = 0;       // switched on by the mod after a load: the scripts do not know them, so the mod ends them too
    NativeHandle own_ped{};
    bool own_active = false;
};
CharBoosts g_char_boosts[2]; // by char_index
int g_boosts_char = -1;      // who was played at the last look

template <int B>
void on_boost(NativeCtx* ctx)
{
    if (ctx && ctx->arg_count == 4 && ctx->args && !g_own_boost_call.load()) {
        const bool on = static_cast<uint32_t>(ctx->args[2]) != 0u;
        note_boost(B, ctx->args[0], ctx->args[1], on);
        if (on)
            g_script_boosts.fetch_or(1u << B);
    }
    g.orig_boost[B](ctx);
}

void on_condition(NativeCtx* ctx)
{
    if (ctx && ctx->arg_count == 2 && ctx->args) {
        const uint32_t c = static_cast<uint32_t>(ctx->args[1]);
        const int who = char_index(static_cast<uint32_t>(ctx->args[0]));
        g_conditions[who < 0 ? 2 : who].fetch_or(c == joaat("hungry") ? 1u : c == joaat("tired") ? 2u : c == kHungryAndTired ? 3u : 0u);
    }
    g.orig_condition(ctx);
}

// ---------------------------------------------------------------------------------------------
// The partner's prompt "come along" (see the top of the file)

struct PromptCallback { // as the engine keeps it with an option
    uint32_t delegate;
    int32_t domain;
    uint32_t script;
};
static_assert(sizeof(PromptCallback) == 12);
using OptionFromId = const uint8_t*(uint32_t);
using ThreadFromId = const uint8_t*(uint32_t);
using QueueCallback = void(const void* thread, uint32_t delegate, const uint64_t* args, uint64_t count, uint32_t flags, void* done);
OptionFromId* g_option_from_id = nullptr;
ThreadFromId* g_thread_from_id = nullptr;
QueueCallback* g_queue_callback = nullptr;

struct PromptGroup {
    uint32_t id;
    uint64_t ped_lo, ped_hi;
};
struct PromptOption {
    uint32_t id, group;
};
constexpr uint32_t kPromptCap = 64;
PromptGroup g_prompt_group[kPromptCap];
PromptOption g_prompt_option[kPromptCap];
uint32_t g_prompt_groups = 0, g_prompt_options = 0; // written so far
std::atomic<bool> g_join_wanted{false};             // the next grant of the partner's prompt is answered at once
std::atomic<uint64_t> g_join_lo{0}, g_join_hi{0};   // the partner
std::atomic<uint32_t> g_join_offers{0}, g_join_sent{0};

void on_prompt_group(NativeCtx* ctx)
{
    const bool ours = ctx && ctx->arg_count == 12 && ctx->args && static_cast<uint32_t>(ctx->args[0]) == kPromptGroupKind;
    const uint64_t lo = ours ? ctx->args[3] : 0u, hi = ours ? ctx->args[4] : 0u;
    g.orig_prompt_group(ctx);
    if (ours && ctx->result)
        g_prompt_group[g_prompt_groups++ % kPromptCap] = PromptGroup{static_cast<uint32_t>(ctx->result[0]), lo, hi};
}

void on_prompt_option(NativeCtx* ctx)
{
    const bool ours = ctx && ctx->arg_count == 2 && ctx->args && static_cast<uint32_t>(ctx->args[1]) == kPromptOptionKind;
    const uint32_t group = ours ? static_cast<uint32_t>(ctx->args[0]) : 0u;
    g.orig_prompt_option(ctx);
    if (ours && ctx->result)
        g_prompt_option[g_prompt_options++ % kPromptCap] = PromptOption{static_cast<uint32_t>(ctx->result[0]), group};
}

bool partner_prompt(uint32_t option)
{
    for (uint32_t k = 1; k <= kPromptCap && k <= g_prompt_options; ++k) {
        const PromptOption& o = g_prompt_option[(g_prompt_options - k) % kPromptCap];
        if (o.id != option)
            continue;
        for (uint32_t m = 1; m <= kPromptCap && m <= g_prompt_groups; ++m) {
            const PromptGroup& e = g_prompt_group[(g_prompt_groups - m) % kPromptCap];
            if (e.id == o.group)
                return e.ped_lo == g_join_lo.load() && e.ped_hi == g_join_hi.load();
        }
        return false;
    }
    return false;
}

// Hands the option's callback to its script, as a press of the button does. Runs inside a native the script has
// just called, so the engine's script state is that script's; the callback itself runs later, from its queue.
bool answer_prompt(uint32_t option)
{
    const uint8_t* const o = g_option_from_id(option);
    if (!o)
        return false;
    const uint32_t count = *reinterpret_cast<const uint32_t*>(o + kOptionCallbackCount);
    const auto* list = *reinterpret_cast<const PromptCallback* const*>(o + kOptionCallbacks);
    if (count == 0u || count > 16u || !list)
        return false;
    const PromptCallback cb = list[count - 1u];
    const uint8_t* const thread = cb.delegate && cb.script ? g_thread_from_id(cb.script) : nullptr;
    if (!thread || thread[kThreadState] < 1u || thread[kThreadState] > 3u)
        return false;
    alignas(16) uint64_t done[16]{}; // nobody to tell when it has run
    const uint64_t args[1] = {option};
    g_queue_callback(thread, cb.delegate, args, 1u, 0u, done);
    return true;
}

void on_prompt_grant(NativeCtx* ctx)
{
    const uint32_t option = ctx && ctx->arg_count == 1 && ctx->args ? static_cast<uint32_t>(ctx->args[0]) : 0u;
    g.orig_prompt_grant(ctx);
    if (!option || !g_join_wanted.load() || !partner_prompt(option))
        return;
    ++g_join_offers;
    if (answer_prompt(option)) {
        g_join_wanted = false;
        ++g_join_sent;
    }
}

bool same_code(uint64_t rva, const uint8_t* start, size_t n)
{
    return g_image && std::memcmp(reinterpret_cast<const void*>(g_image + rva), start, n) == 0;
}

bool bind_prompt_functions()
{
    if (!same_code(kOptionFromIdRva, kOptionFromIdStart, sizeof kOptionFromIdStart) ||
        !same_code(kThreadFromIdRva, kThreadFromIdStart, sizeof kThreadFromIdStart) ||
        !same_code(kQueueCallbackRva, kQueueCallbackStart, sizeof kQueueCallbackStart))
        return false;
    g_option_from_id = reinterpret_cast<OptionFromId*>(g_image + kOptionFromIdRva);
    g_thread_from_id = reinterpret_cast<ThreadFromId*>(g_image + kThreadFromIdRva);
    g_queue_callback = reinterpret_cast<QueueCallback*>(g_image + kQueueCallbackRva);
    return true;
}

// ---------------------------------------------------------------------------------------------
// The player's place

void on_respawn_coords(NativeCtx* ctx)
{
    g.orig_respawn(ctx);
    if (!ctx || ctx->arg_count < 0 || !ctx->result)
        return;
    float v[3];
    std::memcpy(v, ctx->result, sizeof v);
    s.d_resp_calls.fetch_add(1);
    ev_push(3, loading_now() ? 1 : 0, 0, static_cast<uint32_t>(s.loading.load()), 0, 0, v[0], v[1], v[2]);
    s.d_rx = v[0];
    s.d_ry = v[1];
    if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2]) ||
        (std::fabs(v[0]) < 1.0f && std::fabs(v[1]) < 1.0f) || !loading_now())
        return;
    s.sx = v[0];
    s.sy = v[1];
    s.sz = v[2];
    s.ped_known = false;
    for (Boost& b : g_boost)
        b.on = false; // a new world: nothing is boosted yet
    s.blocked_at_arm = s.blocked.load();
    g_stamp_mark = g_stamp_head.load();
    g_load_epoch.fetch_add(1);
    s.armed_ms = now_ms();
    s.d_resp_armed.fetch_add(1);
}

// reason: 0 = ours (block it), 1 = argument count, 2 = window closed, 3 = too far from the saved position,
// 4 = another ped than the player's
bool load_query(const NativeCtx* ctx, int* reason, float* cx, float* cy, float* cz, uint32_t* ped_lo)
{
    s.d_find_calls.fetch_add(1);
    *reason = 0;
    if (ctx->arg_count != 10 || !ctx->args || !ctx->result) {
        s.d_rej_argc.fetch_add(1);
        *reason = 1;
        return false;
    }
    const uint64_t lo = ctx->args[1], hi = ctx->args[2]; // +0x08/+0x10 ped
    float c[3];
    std::memcpy(c, &ctx->args[3], sizeof c); // +0x18 vector3
    *cx = c[0];
    *cy = c[1];
    *cz = c[2];
    *ped_lo = static_cast<uint32_t>(lo);
    s.d_fx = c[0];
    s.d_fy = c[1];
    if (!window_open()) {
        s.d_rej_window.fetch_add(1);
        *reason = 2;
        return false;
    }
    if (s.ped_known.load()) {
        const bool same = lo == s.ped_lo.load() && hi == s.ped_hi.load();
        if (!same) {
            s.d_rej_ped.fetch_add(1);
            *reason = 4;
        }
        return same;
    }
    const float dx = c[0] - s.sx, dy = c[1] - s.sy;
    if (std::isfinite(dx) && std::isfinite(dy)) {
        const float d = std::sqrt(dx * dx + dy * dy);
        if (d < s.d_min_dist.load())
            s.d_min_dist = d;
    }
    // The first query after the load was armed is the player's - wherever it is asked: for some saves the
    // game skips the search around the saved position and asks around the home spawn right away (2 km
    // away; seen in the logs: the ped of this query is the one the loadout is given to).
    if (!std::isfinite(c[0]) || !std::isfinite(c[1])) {
        s.d_rej_far.fetch_add(1);
        *reason = 3;
        return false;
    }
    s.ped_lo = lo;
    s.ped_hi = hi;
    s.ped_known = true;
    return true;
}

void on_find_spawn(NativeCtx* ctx)
{
    if (!ctx || ctx->arg_count < 0 || !s.enabled.load()) {
        g.orig_find(ctx);
        return;
    }
    int reason = 0;
    float cx = 0, cy = 0, cz = 0;
    uint32_t ped = 0;
    if (!load_query(ctx, &reason, &cx, &cy, &cz, &ped)) {
        g.orig_find(ctx);
        if (reason != 2 || s.loading.load() != 0) // the game asks for other peds all the time
            ev_push(2, static_cast<uint8_t>(reason), ctx->result ? static_cast<int32_t>(*ctx->result) : -1, ped, 0, 0, cx, cy, cz);
        return;
    }
    *ctx->result = 0; // no prepared spawn point: the game keeps the player in place, no scene
    s.blocked.fetch_add(1);
    ev_push(2, 0, 0, ped, 0, 0, cx, cy, cz);
}

// ---------------------------------------------------------------------------------------------
// Carried items stay on the character while a save loads

std::atomic<uint32_t> g_kept_items{0};
std::atomic<uint32_t> g_hidden_counts{0};
int g_log_events = 1; // load_where_saved.ini: log_events
bool is_player_inv(uint32_t inv_id) { return (inv_id & 0xFFFFFFF0u) == 0xC0000000u; } // 0xC0000002 Lucia, 0xC0000003 Jason

// The story stash scans exactly these four slots of both characters (logs: one burst of four counts per
// character, three times during a load, the first one 1.5 s BEFORE the spawn lookup): the weapon slot
// 0x7A78C04D and the slots from the stash's own list. Everything else scanned during a load (clothes etc.)
// is left alone.
bool is_stash_slot(uint32_t slot)
{
    return slot == 0x7A78C04Du || slot == 0x1D2757A5u || slot == 0x2AE8F328u || slot == 0xB0D77466u;
}

// Only while the loading screen is up and the load is armed (the game asked for the respawn point), only
// for the characters' own inventories.
bool stash_phase(uint32_t inv_id)
{
    return s.enabled.load() && cfg.carried_items && s.loading.load() != 0 && window_open() && is_player_inv(inv_id);
}

// [long guns: detours]
constexpr uint32_t kWeaponSlot = 0x7A78C04Du;
constexpr uint32_t kMaxLongs = 16;
struct LongKept { // what the detours look at; filled by the tick as a save is loaded, before the scans
    LongRec rec[kMaxLongs + 1];
    std::atomic<uint32_t> count{0};
    std::atomic<uint32_t> all{3u}; // bit per char_index: nothing is known, every weapon is kept
    LongRec gone[128];             // left to the game in this load (character = the inventory id)
    std::atomic<uint32_t> gone_count{0};
};
LongKept g_kept_longs;
std::atomic<bool> g_child_hooked{false}; // without the hook on the items the whole slot stays hidden, as before

int inv_char(uint32_t inv_id) { return inv_id == 0xC0000003u ? 0 : inv_id == 0xC0000002u ? 1 : -1; } // char_index

bool sorts_weapons(uint32_t inv_id) // the weapon slot is shown to the stash, item by item
{
    const int who = inv_char(inv_id);
    return who >= 0 && g_child_hooked.load() && !(g_kept_longs.all.load() & (1u << who));
}

bool weapon_kept(uint32_t inv_id, const uint64_t* guid, uint32_t item)
{
    const int who = inv_char(inv_id);
    const uint32_t n = g_kept_longs.count.load();
    for (uint32_t k = 0; k < n; ++k) {
        const LongRec& r = g_kept_longs.rec[k];
        if (char_index(r.character) != who)
            continue;
        if ((r.guid[0] | r.guid[1]) ? r.guid[0] == guid[0] && r.guid[1] == guid[1] : r.item == item)
            return true;
    }
    return false;
}

bool weapon_let_go(uint32_t inv_id, const uint64_t* guid)
{
    const uint32_t n = g_kept_longs.gone_count.load();
    for (uint32_t k = 0; k < n; ++k)
        if (g_kept_longs.gone[k].character == inv_id && g_kept_longs.gone[k].guid[0] == guid[0] && g_kept_longs.gone[k].guid[1] == guid[1])
            return true;
    return false;
}

void let_weapon_go(uint32_t inv_id, const uint64_t* guid, uint32_t item)
{
    const uint32_t n = g_kept_longs.gone_count.load();
    if (n >= 128u || weapon_let_go(inv_id, guid))
        return;
    g_kept_longs.gone[n] = LongRec{inv_id, item, {guid[0], guid[1]}};
    g_kept_longs.gone_count.store(n + 1u);
}
// [long guns: detours end]

void on_slot_count(NativeCtx* ctx)
{
    g.orig_count(ctx);
    if (!ctx || ctx->arg_count != 3 || !ctx->args || !ctx->result)
        return;
    const uint32_t inv_id = static_cast<uint32_t>(ctx->args[0]);
    const int32_t real = static_cast<int32_t>(*ctx->result);
    const uint32_t slot = static_cast<uint32_t>(ctx->args[2]);
    const bool hide = stash_phase(inv_id) && is_stash_slot(slot) && real > 0 && !(slot == kWeaponSlot && sorts_weapons(inv_id));
    if (is_player_inv(inv_id) && (s.loading.load() != 0 || window_open()))
        ev_push(1, hide ? 1 : 0, real, inv_id, static_cast<uint32_t>(ctx->args[2]),
                static_cast<uint32_t>(s.loading.load() != 0) | (window_open() ? 2u : 0u) |
                    (s.blocked.load() != s.blocked_at_arm.load() ? 4u : 0u),
                0, 0, 0);
    if (!hide)
        return;
    *ctx->result = 0;
    g_hidden_counts.fetch_add(1);
}

// The bags of both characters are not there for the game's scripts until the player has appeared. Otherwise the spawn
// script stows them in a vehicle nearby, and with the vehicle left where it was saved it deletes them and says so.
// Only with a state of the mod in the save: without one nothing would put them on again.
std::atomic<uint32_t> g_hidden_bags{0};
std::atomic<bool> g_bags_ours{false};
Handler* g_item_info = nullptr; // ITEMDATABASE_FILLOUT_ITEM_INFO

void on_item_child(NativeCtx* ctx)
{
    g.orig_item_child(ctx);
    if (!ctx || ctx->arg_count != 4 || !ctx->args || !ctx->result || !static_cast<uint8_t>(*ctx->result) || !g_item_info)
        return;
    if (!g_bags_ours.load() || !s.enabled.load() || !cfg.bags || s.loading.load() == 0 || !window_open() || !is_player_inv(static_cast<uint32_t>(ctx->args[0])))
        return;
    const auto item_of = [](uint64_t data) { // InventoryItemData: the item is at +0x10
        uint32_t v = 0;
        if (data)
            std::memcpy(&v, reinterpret_cast<const uint8_t*>(data) + 0x10, sizeof v);
        return v;
    };
    const uint32_t item = item_of(ctx->args[3]);
    if (item_of(ctx->args[1]) != kCarryItem || !item)
        return;
    alignas(32) uint64_t info[8]{}; // the category is at +4
    alignas(32) uint64_t args[4]{item, reinterpret_cast<uint64_t>(&info[0]), 0u, 0u};
    alignas(32) uint64_t result[4]{};
    NativeCtx call{args, result, 3, 0};
    g_item_info(&call);
    if (!static_cast<uint8_t>(result[0]) || static_cast<uint32_t>(info[0] >> 32) != kBagCategory)
        return;
    *ctx->result = 0;
    g_hidden_bags.fetch_add(1);
}

// The items of the weapon slot, one by one: those that hang on the character are "not there" for the stash.
void on_slot_child(NativeCtx* ctx)
{
    g.orig_slot_child(ctx);
    if (!ctx || ctx->arg_count != 5 || !ctx->args || !ctx->result || !static_cast<uint8_t>(*ctx->result) || !ctx->args[4])
        return;
    const uint32_t inv_id = static_cast<uint32_t>(ctx->args[0]);
    if (static_cast<uint32_t>(ctx->args[2]) != kWeaponSlot || !stash_phase(inv_id) || !sorts_weapons(inv_id))
        return;
    uint64_t guid[2]; // InventoryItemData: the guid, then the item
    uint32_t item;
    std::memcpy(guid, reinterpret_cast<const void*>(ctx->args[4]), sizeof guid);
    std::memcpy(&item, reinterpret_cast<const uint8_t*>(ctx->args[4]) + 0x10, sizeof item);
    if (weapon_kept(inv_id, guid, item)) {
        *ctx->result = 0;
        return;
    }
    let_weapon_go(inv_id, guid, item);
}

// Whether a removal during the load is held back: all but those of weapons the stash was shown.
bool hold_removal(const NativeCtx* ctx)
{
    const uint32_t inv_id = static_cast<uint32_t>(ctx->args[0]);
    if (!stash_phase(inv_id))
        return false;
    uint64_t guid[2]{};
    if (ctx->args[1])
        std::memcpy(guid, reinterpret_cast<const void*>(ctx->args[1]), sizeof guid);
    return !weapon_let_go(inv_id, guid);
}

// Removals are only worth a log line while a save loads; the game makes them all the time.
bool log_removals(uint32_t inv_id) { return is_player_inv(inv_id) && (s.loading.load() != 0 || window_open()); }

void on_remove_items(NativeCtx* ctx)
{
    const bool mine = ctx && ctx->arg_count == 2 && ctx->args && ctx->result;
    const bool keep = mine && hold_removal(ctx);
    if (mine && log_removals(static_cast<uint32_t>(ctx->args[0])))
        ev_push(4, keep ? 1 : 0, 1, static_cast<uint32_t>(ctx->args[0]), 0, 0, 0, 0, 0);
    if (!keep) {
        g.orig_rm1(ctx);
        return;
    }
    *ctx->result = 0;
    g_kept_items.fetch_add(1);
}

void on_remove_item(NativeCtx* ctx)
{
    const bool mine = ctx && ctx->arg_count == 2 && ctx->args && ctx->result;
    const bool keep = mine && hold_removal(ctx);
    if (mine && log_removals(static_cast<uint32_t>(ctx->args[0])))
        ev_push(4, keep ? 1 : 0, 2, static_cast<uint32_t>(ctx->args[0]), 0, 0, 0, 0, 0);
    if (!keep) {
        g.orig_rm2(ctx);
        return;
    }
    *ctx->result = 0;
    g_kept_items.fetch_add(1);
}


// ---------------------------------------------------------------------------------------------
// Settings switch and config

void save_enabled(bool on)
{
    WritePrivateProfileStringW(L"load_where_saved", L"exact_load", on ? L"1" : L"0", g.ini);
}

void load_config()
{
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&load_config), &self);
    GetModuleFileNameW(self, g.ini, MAX_PATH * 2);
    if (wchar_t* dot = wcsrchr(g.ini, L'.'))
        wcscpy(dot, L".ini");
    s.enabled = GetPrivateProfileIntW(L"load_where_saved", L"exact_load", 1, g.ini) != 0;
    // log_events: 0 = only the summary lines, 1 = also the spawn/respawn/removal events and the scans of the
    // slots the mod hides (default), 2 = every inventory slot scan of the characters during a load.
    g_log_events = GetPrivateProfileIntW(L"load_where_saved", L"log_events", 1, g.ini);
    for (const ConfigKey& k : kConfigKeys)
        *k.value = GetPrivateProfileIntW(L"load_where_saved", k.key, 1, g.ini) != 0;
}

void ui_setup()
{
    if (g.ui_ok || g.row_tried)
        return;
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    using GetUi = int(VISE_CALL*)(void*, uint32_t);
    const auto get = core ? reinterpret_cast<GetUi>(reinterpret_cast<void*>(
                                GetProcAddress(core, "vise_core_get_gameui_api")))
                          : nullptr;
    if (!get)
        return;
    vise_gameui_api_v1 api{};
    if (!get(&api, sizeof api) || api.size < sizeof api || !api.ctx)
        return; // not ready yet: try again on a later tick
    g.ui = api;
    g.ui_ok = true;
    g.row_tried = true;
    if (g.ui.settings_section_add && g.ui.settings_row_add_ex &&
        g.ui.settings_section_add(g.ui.ctx, "Load Where Saved", &g.section) == VISE_OK &&
        g.ui.settings_row_add_ex(g.ui.ctx, g.section, "Exact load (VISE)", 0, s.enabled ? 1 : 0, &g.row) ==
            VISE_OK) {
        logf(VISE_LOG_INFO, "load where saved: \"Exact load (VISE)\" switch added to Settings");
    } else {
        g.row = 0;
        logf(VISE_LOG_WARN, "load where saved: no Settings switch on this VISE; use exact_load in %s",
             "plugins\\load-where-saved.ini");
    }
}

void ui_poll()
{
    if (!g.row || !g.ui.settings_row_poll)
        return;
    int32_t value = 0, changed = 0;
    if (g.ui.settings_row_poll(g.ui.ctx, g.row, &value, &changed) == VISE_OK && changed) {
        s.enabled = value != 0;
        save_enabled(value != 0);
        logf(VISE_LOG_INFO, "load where saved: exact load %s", value ? "on" : "off");
    }
}

// ---------------------------------------------------------------------------------------------
// Game state helpers (script tick only)

vise::game::NativeInvoker inv() { return vise::game::NativeInvoker(g.host.get()); }

bool call_bool(uint64_t hash)
{
    const auto r = inv().try_call<bool>(hash);
    return r.has_value() && *r;
}

bool mission_active()
{
    const auto r = vise::story::is_mission_active(g.host);
    return r.has_value() && *r;
}

uint32_t vehicle_id(NativeHandle h)
{
    static bool registered = false; // it stays registered once the game has done it
    const auto i = inv();
    if (!registered)
        registered = i.call<bool>(N::DECORATOR::DECOR_IS_REGISTERED_AS_TYPE, kVehicleIdDecor, int32_t{3});
    if (!registered || !i.call<bool>(N::DECORATOR::DECOR_EXIST_ON, h, kVehicleIdDecor))
        return 0;
    return static_cast<uint32_t>(i.call<int32_t>(N::DECORATOR::DECOR_GET_INT, h, kVehicleIdDecor));
}

// Boats and aircraft must not be "placed on the ground".
bool stands_on_ground(uint64_t model)
{
    const auto i = inv();
    return !i.call<bool>(N::VEHICLE::IS_THIS_MODEL_A_BOAT, model) &&
           !i.call<bool>(N::VEHICLE::IS_THIS_MODEL_A_PLANE, model) &&
           !i.call<bool>(N::VEHICLE::IS_THIS_MODEL_A_HELI, model);
}

// The seat the ped is in now (-1 = driver). Vehicle::ped_in_seat of the SDK asks for the last ped in the seat instead.
std::optional<int32_t> seat_of(const vise::game::Vehicle& veh, NativeHandle ped)
{
    const auto i = inv();
    const int32_t passengers = std::clamp(i.call<int32_t>(N::VEHICLE::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS, veh.handle()), 0, 15);
    for (int32_t seat = -1; seat < passengers; ++seat)
        if (i.call<NativeHandle>(N::VEHICLE::GET_PED_IN_VEHICLE_SEAT, veh.handle(), seat) == ped)
            return seat;
    return std::nullopt;
}

bool driver_seat_taken(const vise::game::Vehicle& veh)
{
    return inv().call<NativeHandle>(N::VEHICLE::GET_PED_IN_VEHICLE_SEAT, veh.handle(), int32_t{-1}).valid();
}

// The special ability meter counts up to rank / 5, one more while boosted (shared type_E3776DF773F45BA4).
float ability_full(NativeHandle ped, bool boosted)
{
    const int32_t rank = inv().call<int32_t>(N::ATTRIBUTE::GET_ATTRIBUTE_RANK, ped, int32_t{33});
    return (static_cast<float>(rank) + (boosted ? 5.0f : 0.0f)) / 5.0f;
}

// Rounds in the weapon the ped holds, -1 when it has none.
bool held_weapon_guid(NativeHandle ped, uint64_t* guid)
{
    return inv().call<bool>(N::WEAPON::GET_PED_WEAPON_GUID_AT_ATTACH_POINT, ped, guid, int32_t{0}, false);
}

int32_t rounds_in_clip(NativeHandle ped)
{
    alignas(16) uint64_t guid[2]{};
    alignas(16) uint64_t rounds[2]{};
    if (!held_weapon_guid(ped, &guid[0]) ||
        !inv().call<bool>(N::WEAPON::GET_AMMO_IN_CLIP_BY_INVENTORY_UID, ped, &rounds[0], &guid[0]))
        return -1;
    return static_cast<int32_t>(rounds[0]);
}

int32_t door_count(NativeHandle veh)
{
    return std::clamp(inv().call<int32_t>(N::VEHICLE::GET_NUMBER_OF_VEHICLE_DOORS, veh), 0, 6);
}

// The roof of a convertible: 0 up, 1 down (or on its way there).
uint8_t roof_of(NativeHandle veh)
{
    const auto i = inv();
    if (!i.call<bool>(N::VEHICLE::IS_VEHICLE_A_CONVERTIBLE, veh, false))
        return kUnknown;
    const uint32_t state = i.call<uint32_t>(N::VEHICLE::GET_CONVERTIBLE_ROOF_STATE, veh);
    return state == 1u || state == 2u ? 1u : 0u;
}

void capture_details(State& st, NativeHandle veh)
{
    const auto i = inv();
    st.roof = roof_of(veh);
    const uint32_t lights = i.call<uint32_t>(N::VEHICLE::_GET_HEADLIGHT_STATE, veh);
    st.lights = lights <= 2u ? static_cast<uint8_t>(lights) : kUnknown;
    const int32_t doors = door_count(veh);
    for (int32_t d = 0; d < doors; ++d)
        if (!i.call<bool>(N::VEHICLE::IS_VEHICLE_DOOR_DAMAGED, veh, d))
            st.door[d] = i.call<float>(N::VEHICLE::GET_VEHICLE_DOOR_ANGLE_RATIO, veh, d);
}

// ---------------------------------------------------------------------------------------------
// The damaged parts of vehicles (see PartCell)

using VehicleFromHandle = void*(const NativeHandle*);
using PartDamage = const uint8_t*(uint32_t);
VehicleFromHandle* g_vehicle_from_handle = nullptr;
PartDamage* g_part_damage = nullptr;

bool bind_part_functions()
{
    if (!same_code(kVehicleFromHandleRva, kVehicleFromHandleStart, sizeof kVehicleFromHandleStart) ||
        !same_code(kPartDamageRva, kPartDamageStart, sizeof kPartDamageStart) ||
        !same_code(kPartsOfGroupRva, kPartsOfGroupStart, sizeof kPartsOfGroupStart))
        return false;
    g_vehicle_from_handle = reinterpret_cast<VehicleFromHandle*>(g_image + kVehicleFromHandleRva);
    g_part_damage = reinterpret_cast<PartDamage*>(g_image + kPartDamageRva);
    return true;
}

struct Part {
    uint32_t name;
    float raw, most;
};
constexpr uint32_t kMaxParts = 200;
struct PartSet {
    uint32_t veh = 0, n = 0;
    Part part[kMaxParts]{};
};

template <class T>
T peek(const void* p, size_t at)
{
    T v;
    std::memcpy(&v, static_cast<const uint8_t*>(p) + at, sizeof v);
    return v;
}

// The parts of `h` that have any damage. False when it cannot be told.
bool read_parts(NativeHandle h, PartSet& out)
{
    out.n = 0;
    if (!g_part_damage || !h.valid())
        return false;
    alignas(16) const NativeHandle handle = h;
    const void* const veh = g_vehicle_from_handle(&handle);
    if (!veh)
        return false;
    const uint8_t* const all = g_part_damage(peek<uint32_t>(veh, 0x9C));
    if (!all)
        return true; // never damaged
    const uint32_t count = peek<uint32_t>(all, 0x14C);
    const auto* p = peek<const uint8_t*>(all, 0x150);
    if (count > 1024u || (count && !p))
        return false;
    // A part: what it is, its limits {float most, u32 kind} or null for the usual ones, and the damage.
    for (uint32_t k = 0; k < count; ++k, p += 0x20) {
        const auto* const def = peek<const uint8_t*>(p, 0);
        const float raw = peek<float>(p, 0x10);
        if (!def || !std::isfinite(raw) || raw <= 0.0f)
            continue;
        if (out.n == kMaxParts)
            return false;
        const auto* const own = peek<const uint8_t*>(p, 8);
        const auto* const usual = peek<const uint8_t*>(def, 0x10);
        out.part[out.n++] = Part{peek<uint32_t>(def, 0), raw, own ? peek<float>(own, 0) : usual ? peek<float>(usual, 8) : 0.0f};
    }
    return true;
}

PartSet g_parts[kMaxVehicles + 1];
uint32_t g_parts_count = 0;
NativeHandle g_state_vehicle{}; // the vehicle of the main block as last captured

const PartSet* parts_find(uint32_t veh)
{
    for (uint32_t k = 0; k < g_parts_count; ++k)
        if (g_parts[k].veh == veh)
            return &g_parts[k];
    return nullptr;
}

bool in_list(uint32_t veh);

void parts_put(const PartSet& p)
{
    uint32_t at = 0;
    while (at < g_parts_count && g_parts[at].veh != p.veh)
        ++at;
    for (uint32_t k = 0; at == std::size(g_parts) && k < g_parts_count; ++k)
        if (g_parts[k].veh && !in_list(g_parts[k].veh)) // no longer kept
            at = k;
    if (at == std::size(g_parts))
        return;
    if (at == g_parts_count)
        ++g_parts_count;
    g_parts[at] = p;
}

void parts_forget(uint32_t veh)
{
    for (uint32_t k = 0; k < g_parts_count; ++k)
        if (g_parts[k].veh == veh) {
            g_parts[k] = g_parts[--g_parts_count];
            return;
        }
}

const VehRec* landing_record(NativeHandle h);

void parts_look(uint32_t veh, NativeHandle h)
{
    if (!h.valid() || landing_record(h)) // its damage is not back yet: what was loaded holds
        return;
    PartSet p;
    p.veh = veh;
    if (read_parts(h, p))
        parts_put(p);
    else
        parts_forget(veh);
}

// The main vehicle first. A vehicle goes in whole or not at all; returns how many found no room.
uint32_t parts_to_blobs(PartsBlob (&b)[kPartsBlobs], const State& now, const VehBlob& list)
{
    std::memset(&b, 0, sizeof b);
    uint32_t n[kPartsBlobs]{}, left_out = 0;
    const auto add = [&](uint32_t veh) {
        const PartSet* const p = parts_find(veh);
        if (!p)
            return;
        uint32_t at = 0;
        while (at < kPartsBlobs && n[at] + 1u + p->n > std::size(b[at].cell))
            ++at;
        if (at == kPartsBlobs) {
            ++left_out;
            return;
        }
        b[at].cell[n[at]++] = PartCell{veh, p->n};
        for (uint32_t k = 0; k < p->n; ++k)
            b[at].cell[n[at]++] = PartCell{p->part[k].name, std::bit_cast<uint32_t>(p->part[k].raw)};
    };
    const uint32_t mine = now.flags & kHasVehicle ? now.veh_id : 0u;
    if (now.flags & kHasVehicle)
        add(mine);
    for (uint32_t k = 0; k < list.head.count; ++k)
        if (list.rec[k].id && list.rec[k].id != mine)
            add(list.rec[k].id);
    for (uint32_t k = 0; k < kPartsBlobs; ++k)
        b[k].head.count = static_cast<uint16_t>(n[k]);
    return left_out;
}

// Adds what a block holds.
void parts_from_blob(const PartsBlob& b)
{
    for (uint32_t k = 0; k < b.head.count;) {
        PartSet p;
        p.veh = b.cell[k].name;
        const uint32_t n = b.cell[k++].raw;
        if (n > kMaxParts || k + n > b.head.count || g_parts_count == std::size(g_parts))
            return;
        for (const uint32_t end = k + n; k < end; ++k)
            if (const float raw = std::bit_cast<float>(b.cell[k].raw); std::isfinite(raw) && raw > 0.0f)
                p.part[p.n++] = Part{b.cell[k].name, raw, 0.0f};
        if (!parts_find(p.veh))
            g_parts[g_parts_count++] = p;
    }
}

// Gives every part the damage it had: the listed ones theirs, all others none.
void write_parts(NativeHandle h, const PartSet& want)
{
    const auto i = inv();
    const auto set = [&](uint32_t name, float raw) { // not as a share, not on top of what there is, nobody did it
        (void)i.invoke_void(N::VEHICLE::_SET_VEHICLE_PART_DAMAGE, h, static_cast<int32_t>(name), raw, false, false, NativeHandle{}, int32_t{0});
    };
    PartSet now;
    if (!read_parts(h, now))
        return;
    const auto find = [](const PartSet& p, uint32_t name) -> const Part* {
        const Part* const end = p.part + p.n;
        const Part* const e = std::find_if(p.part, end, [name](const Part& q) { return q.name == name; });
        return e == end ? nullptr : e;
    };
    for (uint32_t k = 0; k < now.n; ++k)
        if (!find(want, now.part[k].name))
            set(now.part[k].name, 0.0f);
    for (uint32_t k = 0; k < want.n; ++k) {
        const Part* const p = find(now, want.part[k].name);
        if (!p || std::fabs(p->raw - want.part[k].raw) > 0.01f)
            set(want.part[k].name, want.part[k].raw);
    }
}

void parts_text(const PartSet& p, char* buf, size_t size)
{
    size_t at = 0;
    buf[0] = '\0';
    for (uint32_t k = 0; k < p.n && at < size; ++k) {
        const int n = p.part[k].most > 0.0f ? std::snprintf(buf + at, size - at, "%s%08X %.0f of %.0f", k ? ", " : "", p.part[k].name, p.part[k].raw, p.part[k].most)
                                            : std::snprintf(buf + at, size - at, "%s%08X %.0f", k ? ", " : "", p.part[k].name, p.part[k].raw);
        if (n < 0)
            return;
        at += static_cast<size_t>(n);
    }
    if (!p.n)
        std::snprintf(buf, size, "none");
}

// A vehicle the mod has just put in its place (see land_vehicle). Its condition is put back once it stands there, so
// until then a save takes the condition from here and not from the vehicle.
struct Landing {
    NativeHandle h{};
    VehRec r{};
    double t = 0.0;
};
Landing g_landing[kMaxVehicles];
uint32_t g_landing_count = 0;
struct After { // one look at it some time after its condition was put back, for the log
    NativeHandle h{};
    uint32_t id = 0;
    double t = 0.0;
};
After g_after[kMaxVehicles];
uint32_t g_after_count = 0;

const VehRec* landing_record(NativeHandle h)
{
    for (uint32_t k = 0; k < g_landing_count; ++k)
        if (g_landing[k].h == h)
            return &g_landing[k].r;
    return nullptr;
}

bool capture(State& st)
{
    const auto player = vise::game::Player::local(inv());
    const auto ped = player.ped();
    if (!ped.valid() || !ped.exists())
        return false;
    const int32_t health = ped.health();
    if (health <= 0)
        return false;
    const Vec3 p = ped.coords();
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || p.z > 2700.0f) // the scripts' own limit
        return false;
    std::memset(&st, 0, sizeof st);
    st.magic = kMagic;
    st.version = kVersion;
    st.size = sizeof(State);
    st.character = vise::game::Protagonist(inv()).get_character_hash();
    st.px = p.x;
    st.py = p.y;
    st.pz = p.z;
    st.heading = ped.heading_rad();
    st.health = health;
    st.weapon = vise::game::Weapon(inv()).current_weapon(ped.handle()).value_or(0u);
    const vise::game::World world(inv());
    const auto clock = world.clock_time();
    st.clock_h = clock.hours;
    st.clock_m = clock.minutes;
    st.clock_s = clock.seconds;
    if (const auto w = world.weather_state()) {
        st.weather_prev = w->prev_hash;
        st.weather_next = w->next_hash;
        st.weather_blend = w->blend;
        st.flags |= kHasWeather;
    }
    const auto i = inv();
    const NativeHandle me = ped.handle();
    for (int b = 0; b < 3; ++b)
        if (g_boost[b].on.load() && g_boost[b].ped_lo.load() == me.lo && g_boost[b].ped_hi.load() == me.hi)
            st.boosts |= 1u << b;
    const float full = ability_full(me, (st.boosts & 4u) != 0u);
    st.ability = full > 0.0f ? i.call<float>(N::PLAYER::_GET_PLAYER_SPECIAL_ABILITY_METER, me, int32_t{0}) / full : -1.0f;
    for (int32_t z = 0; z < 6; ++z)
        st.armour[z] = i.call<float>(N::PED::_GET_PED_ARMOUR_ON_BODY_PART, me, z);
    no_details(st);
    st.clip = rounds_in_clip(me);
    st.cam_heading = i.call<float>(N::CAMERA::GET_GAMEPLAY_CAM_RELATIVE_HEADING);
    st.cam_pitch = i.call<float>(N::CAMERA::GET_GAMEPLAY_CAM_RELATIVE_PITCH);
    if (std::isfinite(st.cam_heading) && std::isfinite(st.cam_pitch))
        st.flags |= kHasCamera;
    if (const auto w = world.waypoint_coords()) {
        st.flags |= kHasWaypoint;
        st.wx = w->x;
        st.wy = w->y;
        st.wz = w->z;
    }
    g_state_vehicle = {};
    const auto in_now = player.current_vehicle(false);
    // GET_VEHICLE_PED_IS_USING knows only the present; the last vehicle has a native of its own.
    const auto veh = in_now.valid()
                         ? in_now
                         : vise::game::Vehicle(i, i.call<NativeHandle>(N::PED::_GET_LAST_VEHICLE_PED_WAS_USING, me));
    if (veh.valid() && veh.exists() &&
        (in_now.valid() || i.call<bool>(N::VEHICLE::IS_VEHICLE_DRIVEABLE, veh.handle(), false, false))) {
        const Vec3 v = veh.coords();
        const float dx = v.x - p.x, dy = v.y - p.y;
        if (in_now.valid() || dx * dx + dy * dy < 60.0f * 60.0f) { // only the car at hand
            st.flags |= kHasVehicle;
            g_state_vehicle = veh.handle();
            if (in_now.valid())
                st.flags |= kInVehicle | kSeatExact;
            st.veh_model = veh.model_hash();
            st.vx = v.x;
            st.vy = v.y;
            st.vz = v.z;
            st.vheading = veh.heading_rad();
            st.veh_body = veh.body_health();
            st.veh_engine = veh.engine_health();
            if (const auto ps = veh.petrol_capacity_and_level(); ps && ps->capacity > 0.0f)
                st.veh_petrol = ps->level / ps->capacity;
            else
                st.veh_petrol = -1.0f;
            // Not in a seat yet while getting in: then the one that is likely meant.
            st.seat = in_now.valid() ? seat_of(veh, me).value_or(driver_seat_taken(veh) ? 0 : -1) : -1;
            st.veh_id = vehicle_id(veh.handle());
            capture_details(st, veh.handle());
            const Vec3 r = veh.rotation_rad(), u = veh.get_velocity();
            st.rx = r.x;
            st.ry = r.y;
            st.rz = r.z;
            st.vel_x = u.x;
            st.vel_y = u.y;
            st.vel_z = u.z;
            st.veh_tank = veh.petrol_tank_health();
            st.veh_dirt = i.call<float>(N::VEHICLE::GET_VEHICLE_DIRT_LEVEL, veh.handle());
            for (int32_t t = 0; t < vise::game::Vehicle::kScriptTyreCount; ++t)
                if (i.call<bool>(N::VEHICLE::IS_VEHICLE_TYRE_BURST, veh.handle(), t, false))
                    st.veh_tyres |= 1u << t;
            if (i.call<bool>(N::VEHICLE::GET_IS_VEHICLE_ENGINE_RUNNING, veh.handle()))
                st.flags |= kEngineOn;
            if (i.call<bool>(N::FIRE::IS_ENTITY_ON_FIRE, veh.handle()))
                st.flags |= kOnFire;
            if (const VehRec* const l = landing_record(veh.handle())) {
                st.veh_body = l->body;
                st.veh_engine = l->engine;
                st.veh_tank = l->tank;
                st.veh_petrol = l->petrol;
                st.veh_dirt = l->dirt;
                st.veh_tyres = l->tyres;
                st.flags = (st.flags & ~static_cast<uint32_t>(kOnFire)) | (l->flags & 2u ? kOnFire : 0u);
            }
            if (i.call<bool>(N::ENTITY::IS_ENTITY_IN_WATER, veh.handle()))
                st.flags |= kOnWater;
            else if (!stands_on_ground(st.veh_model) && i.call<bool>(N::ENTITY::IS_ENTITY_IN_AIR, veh.handle()))
                st.flags |= kAirborne;
        }
    }
    st.crc = state_crc(st, sizeof st);
    return true;
}

// The saved vehicle near its saved place, or an invalid handle; `dist` receives how far from it. One the game
// keeps is known by its id; for any other only the same model on the very spot will do - never somebody
// else's car of that model down the street.
NativeHandle find_vehicle(const State& st, float* dist = nullptr)
{
    const auto i = inv();
    const Vec3 at{st.vx, st.vy, st.vz};
    const float radius = st.veh_id ? 800.0f : 8.0f; // the game may park its own vehicle far from where it stood
    const auto set = i.try_call<uint64_t>(kCreateItemset, true);
    if (!set.has_value() || *set == 0)
        return {};
    NativeHandle found{};
    float best = radius * radius * 4.0f;
    const int32_t n = i.call<int32_t>(kEntitiesNearPoint, at, radius, *set, kEntityTypeVehicle);
    const int32_t size = n > 0 ? i.call<int32_t>(kItemsetSize, *set) : 0;
    for (int32_t k = 0; k < size && k < kMaxScanItems; ++k) {
        const uint64_t item = i.call<uint64_t>(kItemsetItem, k, *set);
        const NativeHandle h = i.call<NativeHandle>(kVehicleFromItem, item);
        if (!h.valid())
            continue;
        const vise::game::Vehicle v(i, h);
        if (v.model_hash() != st.veh_model || (st.veh_id ? vehicle_id(h) != st.veh_id : v.speed() > 1.0f))
            continue;
        const Vec3 p = v.coords();
        const float dx = p.x - at.x, dy = p.y - at.y, d2 = dx * dx + dy * dy;
        if (d2 < best) {
            best = d2;
            found = h;
        }
    }
    (void)i.invoke_void(kDestroyItemset, *set);
    if (dist)
        *dist = std::sqrt(best);
    return found;
}

uint32_t made_id(NativeHandle h);
NativeHandle g_found_vehicle[kMaxVehicles]; // the handles of what capture_vehicles found

// Every vehicle the game keeps (it stamps its id on them) that exists around `from`, the nearest first, up to the
// block's limit. The one the main block holds is among them. Returns how many went into `b`.
uint32_t capture_vehicles(VehBlob& b, const Vec3& from)
{
    struct Found {
        float d2;
        VehRec r;
        NativeHandle h;
    };
    constexpr uint32_t kMaxFound = 256;
    static Found found[kMaxFound];
    uint32_t n_found = 0;
    const auto i = inv();
    const auto set = i.try_call<uint64_t>(kCreateItemset, true);
    if (!set.has_value() || *set == 0)
        return 0;
    const int32_t n = i.call<int32_t>(kEntitiesNearPoint, from, kVehicleScanRadius, *set, kEntityTypeVehicle);
    const int32_t size = n > 0 ? i.call<int32_t>(kItemsetSize, *set) : 0;
    for (int32_t k = 0; k < size && k < kMaxScanItems && n_found < kMaxFound; ++k) {
        const uint64_t item = i.call<uint64_t>(kItemsetItem, k, *set);
        const NativeHandle h = i.call<NativeHandle>(kVehicleFromItem, item);
        if (!h.valid())
            continue;
        uint32_t id = vehicle_id(h);
        if (id == 0u)
            id = made_id(h);
        if (id == 0u)
            continue;
        const vise::game::Vehicle v(i, h);
        if (!v.exists() || !i.call<bool>(N::VEHICLE::IS_VEHICLE_DRIVEABLE, h, false, false)) // wrecks are not kept
            continue;
        Found& f = found[n_found];
        f = Found{};
        f.h = h;
        VehRec& r = f.r;
        r.id = id;
        r.model = v.model_hash();
        const Vec3 p = v.coords(), rot = v.rotation_rad();
        r.x = p.x;
        r.y = p.y;
        r.z = p.z;
        r.heading = v.heading_rad();
        r.rx = rot.x;
        r.ry = rot.y;
        r.rz = rot.z;
        r.body = v.body_health();
        r.engine = v.engine_health();
        r.tank = v.petrol_tank_health();
        const auto ps = v.petrol_capacity_and_level();
        r.petrol = ps && ps->capacity > 0.0f ? ps->level / ps->capacity : -1.0f;
        r.dirt = i.call<float>(N::VEHICLE::GET_VEHICLE_DIRT_LEVEL, h);
        for (int32_t t = 0; t < vise::game::Vehicle::kScriptTyreCount; ++t)
            if (i.call<bool>(N::VEHICLE::IS_VEHICLE_TYRE_BURST, h, t, false))
                r.tyres |= 1u << t;
        if (i.call<bool>(N::VEHICLE::GET_IS_VEHICLE_ENGINE_RUNNING, h))
            r.flags |= 1u;
        if (i.call<bool>(N::FIRE::IS_ENTITY_ON_FIRE, h))
            r.flags |= 2u;
        if (const VehRec* const l = landing_record(h)) {
            r.body = l->body;
            r.engine = l->engine;
            r.tank = l->tank;
            r.petrol = l->petrol;
            r.dirt = l->dirt;
            r.tyres = l->tyres;
            r.flags = (r.flags & 1u) | (l->flags & 2u);
        }
        const float dx = p.x - from.x, dy = p.y - from.y;
        f.d2 = dx * dx + dy * dy;
        if (std::isfinite(f.d2) && std::isfinite(p.z))
            ++n_found;
    }
    (void)i.invoke_void(kDestroyItemset, *set);
    std::sort(found, found + n_found, [](const Found& a, const Found& c) { return a.d2 < c.d2; });
    const uint32_t count = n_found < kMaxVehicles ? n_found : kMaxVehicles;
    for (uint32_t k = 0; k < count; ++k) {
        b.rec[k] = found[k].r;
        g_found_vehicle[k] = found[k].h;
    }
    return count;
}

// ---------------------------------------------------------------------------------------------
// Every vehicle the game keeps, wherever it stands
//
// The vehicle script deletes a vehicle the player is more than 500 m away from and makes it again when they come back,
// so a look around the player finds only the near ones. This list remembers the others where they were last seen. All
// of it goes into the save and is filled from there after a load.

struct KnownVehicle {
    VehRec r{};
    NativeHandle h{};     // the vehicle while it exists
    uint64_t seen_ms = 0; // when it last existed, 0 = known from the loaded save only
    double absent = 0.0;  // how long the player has been near its place without it being there
    bool made = false;    // made by the mod: the game has no id for it, r.id is the one it had
    uint8_t wreck = 0;    // looks in a row that found it beyond repair
    bool told = false;    // the log has the line about its odd state
};
KnownVehicle g_known[kMaxVehicles];
uint32_t g_known_count = 0;

KnownVehicle* known_find(uint32_t id)
{
    for (uint32_t k = 0; id && k < g_known_count; ++k)
        if (g_known[k].r.id == id)
            return &g_known[k];
    return nullptr;
}

bool in_list(uint32_t veh) { return known_find(veh) != nullptr; }

void known_remove(uint32_t at)
{
    if (at >= g_known_count)
        return;
    for (uint32_t k = at + 1u; k < g_known_count; ++k)
        g_known[k - 1u] = g_known[k];
    g_known[--g_known_count] = KnownVehicle{};
}

void known_put(const VehRec& r, NativeHandle h)
{
    if (r.id == 0u || !std::isfinite(r.x) || !std::isfinite(r.y) || !std::isfinite(r.z))
        return;
    for (uint32_t k = 0; h.valid() && k < g_known_count;) {
        KnownVehicle& e = g_known[k];
        if (e.h == h && e.r.id != r.id) {
            if (e.made) { // one the mod made has been given an id by the game
                known_remove(k);
                continue;
            }
            e.h = {}; // another vehicle has the handle now; where this one was left still holds
        }
        ++k;
    }
    KnownVehicle* v = known_find(r.id);
    if (!v) {
        if (g_known_count == kMaxVehicles) { // the one not seen for the longest time makes room
            uint32_t oldest = 0;
            for (uint32_t k = 1; k < g_known_count; ++k)
                if (g_known[k].seen_ms < g_known[oldest].seen_ms)
                    oldest = k;
            known_remove(oldest);
        }
        v = &g_known[g_known_count++];
        *v = KnownVehicle{};
    }
    v->r = r;
    if (h.valid())
        v->h = h;
    v->seen_ms = now_ms();
    v->absent = 0.0;
}

// The id `h` had before the mod had to make it anew, 0 for any other vehicle.
uint32_t made_id(NativeHandle h)
{
    for (uint32_t k = 0; k < g_known_count; ++k)
        if (g_known[k].made && g_known[k].h == h)
            return g_known[k].r.id;
    return 0;
}

// The mod has made `h` for the saved vehicle `id` (0 = not known by id: by model and place then).
void known_made(NativeHandle h, uint32_t id, uint64_t model, float x, float y)
{
    KnownVehicle* v = known_find(id);
    for (uint32_t k = 0; !v && k < g_known_count; ++k) {
        const VehRec& r = g_known[k].r;
        if (r.model == model && (r.x - x) * (r.x - x) + (r.y - y) * (r.y - y) < 9.0f)
            v = &g_known[k];
    }
    if (!v)
        return;
    v->h = h;
    v->made = true;
    v->seen_ms = now_ms();
    v->absent = 0.0;
}

// The vehicle of the main state as a record of the list.
VehRec main_record(const State& now)
{
    VehRec r{};
    r.id = now.veh_id;
    r.flags = (now.flags & kEngineOn ? 1u : 0u) | (now.flags & kOnFire ? 2u : 0u);
    r.model = now.veh_model;
    r.x = now.vx;
    r.y = now.vy;
    r.z = now.vz;
    r.heading = now.vheading;
    r.rx = now.rx;
    r.ry = now.ry;
    r.rz = now.rz;
    r.body = now.veh_body;
    r.engine = now.veh_engine;
    r.tank = now.veh_tank;
    r.petrol = now.veh_petrol;
    r.dirt = now.veh_dirt;
    r.tyres = now.veh_tyres;
    return r;
}

// The vehicle of the main state, read every second.
void known_put_main(const State& now)
{
    if ((now.flags & kHasVehicle) && now.veh_id != 0u)
        known_put(main_record(now), {});
}

void known_to_blob(VehBlob& b)
{
    std::memset(&b, 0, sizeof b);
    for (uint32_t k = 0; k < g_known_count; ++k)
        b.rec[k] = g_known[k].r;
    b.head.count = static_cast<uint16_t>(g_known_count);
}

void known_from_blob(const VehBlob& b)
{
    g_known_count = 0;
    for (uint32_t k = 0; k < b.head.count; ++k) {
        if (b.rec[k].id == 0u || known_find(b.rec[k].id))
            continue;
        KnownVehicle& v = g_known[g_known_count++];
        v = KnownVehicle{};
        v.r = b.rec[k];
    }
}

// What `ped` wears, as the items of an outfit collection; UINT32_MAX when it cannot be read (or does not fit).
uint32_t read_outfit_items(NativeHandle ped, uint64_t* out, uint32_t cap)
{
    const auto i = inv();
    const auto coll = i.try_call<int32_t>(N::MISC::_REQUEST_OUTFIT_COLLECTION);
    if (!coll.has_value())
        return UINT32_MAX;
    uint32_t n = 0;
    const bool copied = i.try_call<bool>(N::MISC::_COPY_PED_OUTFIT_TO_COLLECTION, ped, *coll).value_or(false);
    if (copied) {
        for (; n < cap; ++n) {
            const auto it = i.try_call<uint64_t>(kOutfitItem, *coll, static_cast<int32_t>(n));
            if (!it.has_value() || *it == 0u)
                break;
            out[n] = *it;
        }
    }
    (void)i.invoke_void(N::MISC::_RELEASE_OUTFIT_COLLECTION, *coll);
    return copied && n < cap ? n : UINT32_MAX;
}

// ---------------------------------------------------------------------------------------------
// The other story character

NativeHandle partner_ped(uint32_t character)
{
    const vise::game::Protagonist who(inv());
    return who.get_perschar_ped(who.query_perschar(character));
}

bool partner_along() { return call_bool(N::PLAYER::_IS_SWITCH_PARTNER_ACTIVE); }

// Fills in `b` for the state `now` taken in the same moment; returns how many items they wear.
uint32_t capture_partner(PartnerBlob& b, const State& now, bool with_items)
{
    const int me = char_index(now.character);
    if (me < 0)
        return 0;
    const auto i = inv();
    b.character = kCharacters[1 - me];
    b.boosts = g_char_boosts[1 - me].on;
    b.health = -1;
    const NativeHandle h = partner_ped(b.character);
    const vise::game::Ped ped(i, h);
    if (!ped.valid() || !ped.exists() || ped.health() <= 0)
        return 0;
    const Vec3 p = ped.coords();
    const float heading = ped.heading_rad();
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !std::isfinite(heading))
        return 0;
    b.flags = kPartnerSeen | (partner_along() ? kPartnerAlong : 0u);
    b.x = p.x;
    b.y = p.y;
    b.z = p.z;
    b.heading = heading;
    b.health = ped.health();
    for (int32_t z = 0; z < 6; ++z)
        b.armour[z] = i.call<float>(N::PED::_GET_PED_ARMOUR_ON_BODY_PART, h, z);
    if (now.flags & kInVehicle)
        if (const auto seat = seat_of(vise::game::Player::local(i).current_vehicle(false), h)) {
            b.flags |= kPartnerInVehicle;
            b.seat = *seat;
        }
    if (!(b.flags & kPartnerInVehicle) && i.call<NativeHandle>(N::PED::GET_VEHICLE_PED_IS_USING, h, false).valid())
        b.flags |= kPartnerBeside;
    if (!with_items)
        return 0;
    const uint32_t items = read_outfit_items(h, b.item, kMaxOutfitItems);
    return items == UINT32_MAX ? 0u : items;
}

// ---------------------------------------------------------------------------------------------
// Bags the two characters carry
//
// A bag is an item of the character's inventory with its contents as children of the item, and an object on the
// character's back or in a hand that is linked to the item (shared type_F11F61F23A71F0E2). The save keeps the item, not
// the object, and nothing makes the object again after a load.

struct ItemData { // InventoryItemData of the scripts, 64 bytes
    alignas(16) uint64_t cell[8]{};
    uint32_t u32(size_t at) const
    {
        uint32_t v;
        std::memcpy(&v, reinterpret_cast<const uint8_t*>(cell) + at, sizeof v);
        return v;
    }
    uint32_t item() const { return u32(0x10u); }
    uint32_t slot() const { return u32(0x24u); }
};

int32_t inventory_of(uint32_t character) // the fixed ids of the characters' own inventories
{
    return static_cast<int32_t>(character == kCharacters[1] ? 0xC0000002u : 0xC0000003u);
}

int32_t children(int32_t inv_id, const uint64_t* guid, uint32_t slot)
{
    return std::clamp(inv().call<int32_t>(N::INVENTORY::INVENTORY_GET_CHILDREN_IN_SLOT_COUNT, inv_id, guid, slot), 0, 256);
}

bool child(int32_t inv_id, const uint64_t* guid, uint32_t slot, int32_t at, ItemData& out)
{
    out = ItemData{};
    return inv().call<bool>(N::INVENTORY::_INVENTORY_GET_CHILDREN_IN_SLOT_ITEM, inv_id, guid, slot, at, &out.cell[0]) &&
           (out.cell[0] | out.cell[1]) != 0u;
}

// Whether `item` is a bag; `type` receives the kind of object it is shown as.
bool bag_item(uint32_t item, uint32_t* type = nullptr)
{
    ItemData info; // the category is at +4, the object at +0x18
    if (!item || !inv().call<bool>(N::ITEMDATABASE::_ITEMDATABASE_IS_KEY_VALID, item, int32_t{0}) ||
        !inv().call<bool>(N::ITEMDATABASE::ITEMDATABASE_FILLOUT_ITEM_INFO, item, &info.cell[0], int32_t{0}) ||
        info.u32(0x4u) != kBagCategory)
        return false;
    if (type)
        *type = info.u32(0x18u) ? info.u32(0x18u) : kBagPlain;
    return true;
}

// The item everything a character carries by hand or on the back hangs from.
bool carry_root(int32_t inv_id, uint64_t* guid)
{
    alignas(16) uint64_t root[2]{};
    (void)inv().invoke_void(N::INVENTORY::_INVENTORY_GET_CHARACTER_ROOT_GUID, inv_id, &root[0]);
    if ((root[0] | root[1]) == 0u)
        return false;
    ItemData d;
    for (int32_t k = 0, n = children(inv_id, root, kCarrySlot); k < n; ++k)
        if (child(inv_id, root, kCarrySlot, k, d) && d.item() == kCarryItem) {
            guid[0] = d.cell[0];
            guid[1] = d.cell[1];
            return true;
        }
    return false;
}

NativeHandle attached_at(NativeHandle ped, uint32_t where)
{
    return inv().call<NativeHandle>(N::ENTITY::_GET_ENTITY_ATTACHED_AT_SLOT, ped, where);
}

// The bags on `ped` now, added to `b`.
void capture_bags(BagBlob& b, uint32_t character, NativeHandle ped)
{
    const auto i = inv();
    if (!cfg.bags || char_index(character) < 0 || !ped.valid() || !i.call<bool>(N::ENTITY::DOES_ENTITY_EXIST, ped))
        return;
    const auto set = i.try_call<uint64_t>(kCreateItemset, true);
    if (!set.has_value() || *set == 0)
        return;
    const int32_t inv_id = inventory_of(character);
    (void)i.invoke_void(N::PED::FIND_ALL_ATTACHED_CARRIABLE_ENTITIES, ped, *set);
    const int32_t n = std::clamp(i.call<int32_t>(kItemsetSize, *set), 0, 32);
    for (int32_t k = 0; k < n && b.head.count < kMaxBags; ++k) {
        const NativeHandle h = i.call<NativeHandle>(N::MISC::_GET_ENTITY_FROM_ITEM, i.call<uint64_t>(kItemsetItem, k, *set));
        if (!h.valid() || !i.call<bool>(N::ENTITY::DOES_ENTITY_EXIST, h) || i.call<bool>(N::ENTITY::IS_ENTITY_A_PED, h))
            continue;
        BagRec r{};
        r.character = character;
        r.model = i.call<uint64_t>(N::ENTITY::GET_ENTITY_MODEL, h);
        alignas(16) uint64_t guid[2]{};
        alignas(16) uint64_t owner[2]{};
        (void)i.invoke_void(N::ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY, h, &owner[0], &guid[0]);
        ItemData d;
        if ((guid[0] | guid[1]) != 0u && static_cast<int32_t>(owner[0]) == inv_id &&
            i.call<bool>(N::INVENTORY::INVENTORY_GET_INVENTORY_ITEM, inv_id, &guid[0], &d.cell[0], false) && bag_item(d.item())) {
            r.flags = kBagLinked;
            r.item = d.item();
            r.slot = d.slot();
            r.guid[0] = guid[0];
            r.guid[1] = guid[1];
            r.contents = static_cast<uint32_t>(children(inv_id, guid, kBagContents));
        } else if (std::find(std::begin(kBagModels), std::end(kBagModels), r.model) == std::end(kBagModels)) {
            continue; // something else they carry
        }
        for (const uint32_t where : kBagPlaces)
            if (attached_at(ped, where) == h)
                r.where = where;
        if (!r.where)
            continue;
        alignas(16) NativeHandle self = h;
        r.type = i.call<uint32_t>(N::OBJECT::_GET_OBJECT_ITEM_TYPE_HASH, &self);
        b.rec[b.head.count++] = r;
    }
    (void)i.invoke_void(kDestroyItemset, *set);
}

// ---------------------------------------------------------------------------------------------
// Long guns on the characters, looked at once a second for the next save

// [long guns: list]
struct LongLive {
    LongRec r;
    uint8_t missed; // looks in a row it was not on the character
};
struct Longs {
    LongLive rec[kMaxLongs]{};
    uint32_t count = 0;
    uint32_t seen = 0;        // as in LongBlob
    uint32_t settle[2]{};     // looks left after a load before a missing one counts, by char_index
    uint64_t looked_ms[2]{};
};
Longs g_longs;
constexpr uint32_t kLongsSettle = 10;
constexpr uint8_t kLongsMissed = 4; // hidden for a moment is not gone

// One look at a character on foot: `on` holds the long guns that hang on them.
void longs_look(uint32_t character, const LongRec* on, uint32_t n, uint64_t ms)
{
    const int who = char_index(character);
    if (who < 0)
        return;
    const bool counts = ms - g_longs.looked_ms[who] >= 800u;
    if (counts)
        g_longs.looked_ms[who] = ms;
    for (uint32_t k = 0; k < g_longs.count;) {
        LongLive& l = g_longs.rec[k];
        const bool there = std::any_of(on, on + n, [&l](const LongRec& r) { return r.guid[0] == l.r.guid[0] && r.guid[1] == l.r.guid[1]; });
        if (l.r.character != character || there) {
            if (there)
                l.missed = 0;
            ++k;
        } else if (counts && !g_longs.settle[who] && ++l.missed >= kLongsMissed) {
            l = g_longs.rec[--g_longs.count];
        } else {
            ++k;
        }
    }
    for (uint32_t m = 0; m < n && g_longs.count < kMaxLongs; ++m)
        if (std::none_of(g_longs.rec, g_longs.rec + g_longs.count,
                         [&](const LongLive& l) { return l.r.character == character && l.r.guid[0] == on[m].guid[0] && l.r.guid[1] == on[m].guid[1]; }))
            g_longs.rec[g_longs.count++] = LongLive{on[m], 0};
    if (counts && g_longs.settle[who])
        --g_longs.settle[who];
    if (!g_longs.settle[who])
        g_longs.seen |= 1u << who;
}

void longs_to_blob(LongBlob& b)
{
    std::memset(&b, 0, sizeof b);
    b.seen = g_longs.seen;
    for (uint32_t k = 0; k < g_longs.count; ++k)
        b.rec[b.head.count++] = g_longs.rec[k].r;
}

// A save was loaded. `b`: its block, or nullptr. `ours`: it carries the mod's state. Without a block (1.4.0 and older)
// only the weapon in the hands is known to be real.
void longs_loaded(const LongBlob* b, bool ours, uint32_t character, uint32_t weapon)
{
    g_longs = Longs{};
    g_longs.settle[0] = g_longs.settle[1] = kLongsSettle;
    g_kept_longs.all = 3u; // nothing is let go while the list changes
    g_kept_longs.gone_count = 0;
    uint32_t n = 0;
    if (b) {
        g_longs.seen = b->seen;
        for (uint32_t k = 0; k < b->head.count; ++k) {
            g_longs.rec[g_longs.count++] = LongLive{b->rec[k], 0};
            g_kept_longs.rec[n++] = b->rec[k];
        }
    } else if (ours && weapon != 0u && weapon != 0x5595784Fu) {
        g_kept_longs.rec[n++] = LongRec{character, weapon, {0u, 0u}};
    }
    g_kept_longs.count = n;
    g_kept_longs.all = b ? ~b->seen & 3u : ours ? 0u : 3u;
}
// [long guns: list end]

void look_at_longs(uint32_t character, NativeHandle ped)
{
    const auto i = inv();
    if (!cfg.carried_items || char_index(character) < 0 || !ped.valid() || !i.call<bool>(N::ENTITY::DOES_ENTITY_EXIST, ped) ||
        i.call<NativeHandle>(N::PED::GET_VEHICLE_PED_IS_USING, ped, false).valid()) // in a vehicle they are put aside
        return;
    const int32_t inv_id = inventory_of(character);
    LongRec on[kMaxLongs]{};
    uint32_t n = 0;
    for (int32_t point = 0; point < 18; ++point) // eWeaponAttachPoint
        {
            if (n >= kMaxLongs)
                break;
            alignas(16) uint64_t guid[2]{};
            if (!i.call<bool>(N::WEAPON::GET_PED_WEAPON_GUID_AT_ATTACH_POINT, ped, &guid[0], point, false) || !(guid[0] | guid[1]) ||
                std::any_of(on, on + n, [&guid](const LongRec& r) { return r.guid[0] == guid[0] && r.guid[1] == guid[1]; }))
                continue;
            ItemData d;
            if (!i.call<bool>(N::INVENTORY::INVENTORY_GET_INVENTORY_ITEM, inv_id, &guid[0], &d.cell[0], false) || !d.item())
                continue;
            const int32_t item = static_cast<int32_t>(d.item());
            if (i.call<bool>(N::WEAPON::_IS_WEAPON_A_LONGARM, item) || i.call<bool>(N::WEAPON::_IS_WEAPON_LAUNCHER, item))
                on[n++] = LongRec{character, d.item(), {guid[0], guid[1]}};
        }
    longs_look(character, on, n, now_ms());
}

// ---------------------------------------------------------------------------------------------
// What is still being put back after a load (extras_tick, outfit_tick and partner_tick do it)

struct ExtraVehicles {
    bool active = false;
    double left = 0.0, next = 0.0;
    bool done[kMaxVehicles]{};
    uint8_t moves[kMaxVehicles]{};
    uint8_t in_place[kMaxVehicles]{}; // passes in a row it was seen standing where it was saved
    uint32_t moved = 0, far_away = 0;
    uint32_t stranger[8]{}, strangers = 0; // kept vehicles the block does not know, each told once
};
ExtraVehicles g_xv;
constexpr double kExtraVehiclesWindow = 30.0; // seconds after the load the game may still be placing vehicles
constexpr float kMoveRadius = 400.0f; // farther than this from the player the ground is not there yet
constexpr float kUnfreezeRadius = 350.0f, kSeenRadius = 320.0f;
constexpr uint8_t kPassesInPlace = 10; // half a second each; after them the vehicle is left alone
constexpr uint8_t kMaxMoves = 4;
constexpr int kMaxSeatTries = 8;

enum class OutPhase { idle, wait, load, verify };
struct OutfitRestore {
    OutPhase ph = OutPhase::idle;
    double t = 0.0;
    int32_t coll = -1;
    NativeHandle req{};
    bool have_req = false;
    int tries = 0;
};
OutfitRestore g_or, g_partner_or; // the player's, the partner's

enum class PartnerPhase { idle, wait, place, seat, join, settle, state, done };
struct PartnerRestore {
    PartnerPhase ph = PartnerPhase::idle;
    double t = 0.0, total = 0.0, next = 0.0;
    int attempt = 0; // 0 = where they were, after that next to the player
    int seat_tries = 0;
    uint32_t offers = 0, sent = 0; // g_join_* when the current attempt began
    NativeHandle veh{};
};
PartnerRestore g_pr;
bool partner_busy() { return g_pr.ph != PartnerPhase::idle && g_pr.ph != PartnerPhase::done; }

struct Details { // small things put back once the player is in place
    bool camera = false, clip = false, vehicle = false;
    double t = 0.0, settled = 0.0;
};
Details g_details;

// ---------------------------------------------------------------------------------------------
// Save data: read at each load, written for the next save

// The key that opens the pause menu went down this frame: the game's own control, whatever device it is on (a
// PlayStation pad does not come through XInput), or a key or a controller's Menu/Start with the game window in front.
bool pause_key_pressed()
{
    const auto i = inv();
    bool down = i.try_call<bool>(N::PAD::IS_CONTROL_PRESSED, int32_t{0}, joaat("input_frontend_pause")).value_or(false) ||
                i.try_call<bool>(N::PAD::IS_CONTROL_PRESSED, int32_t{0}, joaat("input_frontend_pause_alternate")).value_or(false);
    DWORD pid = 0;
    const HWND fg = GetForegroundWindow();
    if (!down && fg && GetWindowThreadProcessId(fg, &pid) && pid == GetCurrentProcessId()) {
        for (int k = 0; k < g.pause_key_count && !down; ++k)
            down = (GetAsyncKeyState(g.pause_keys[k]) & 0x8000) != 0;
        if (!down && g.xinput) {
            struct { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } xs{};
            // Asking about an empty slot is slow: those take turns, so each is looked at once in 3 s.
            static bool connected[4] = {true, true, true, true};
            static DWORD turn = 0;
            static uint64_t next_turn = 0;
            DWORD probe = 4;
            if (const uint64_t now = now_ms(); now >= next_turn) {
                next_turn = now + 750u;
                probe = turn;
                turn = (turn + 1u) % 4u;
            }
            for (DWORD pad = 0; pad < 4 && !down; ++pad) {
                if (!connected[pad] && pad != probe)
                    continue;
                connected[pad] = g.xinput(pad, &xs) == ERROR_SUCCESS;
                down = connected[pad] && (xs.buttons & 0x0010u) != 0; // START
            }
        }
    }
    const bool edge = down && !g.pause_was_down;
    g.pause_was_down = down;
    return edge;
}

// A save made while the vehicles are still being put back: those not in their place yet keep the record they were
// loaded with, or the save would take the wrong place for the right one.
void keep_unfinished_vehicles(VehBlob& b)
{
    if (!g_xv.active)
        return;
    for (uint32_t m = 0; m < g_veh_pending.head.count; ++m) {
        if (g_xv.done[m] || g_xv.in_place[m])
            continue;
        const VehRec& r = g_veh_pending.rec[m];
        uint32_t at = 0;
        while (at < b.head.count && b.rec[at].id != r.id)
            ++at;
        if (at == kMaxVehicles)
            continue; // full of nearer ones
        b.rec[at] = r;
        if (at == b.head.count)
            ++b.head.count;
    }
}

// The vehicles and the outfit go next to the main block; they are written only when the main block went in, and
// carry its crc so that a load takes all three or none.
struct Extras { // the blocks as last written
    PartsBlob parts[kPartsBlobs];
    uint32_t parts_left_out = 0;
    LongBlob longs;
    BagBlob bags;
    VehBlob veh;
    OutfitBlob out;
    PartnerBlob part;
    bool valid = false;
    uint64_t generation = 0, taken_ms = 0;
    uint32_t character = 0;
    float x = 0.0f, y = 0.0f;
};
Extras g_extras;

void write_extras(const State& now)
{
    Extras& e = g_extras;
    const uint32_t stamp = now.crc;
    if (const uint32_t n = parts_to_blobs(e.parts, now, e.veh); n != e.parts_left_out) {
        e.parts_left_out = n;
        if (n)
            logf(VISE_LOG_WARN, "load where saved: no room in the save for the damage of %u vehicle(s)", n);
    }
    seal_extra(e.veh, kVehMagic, veh_blob_used(e.veh.head.count), stamp);
    seal_extra(e.out, kOutfitMagic, outfit_blob_used(e.out.head.count), stamp);
    seal_extra(e.part, kPartnerMagic, partner_blob_used(e.part.head.count), stamp);
    const auto put = [](const char* name, const void* b, size_t n) {
        (void)g.ui.save_data_set(g.ui.ctx, name, g.generation, static_cast<const char*>(b), static_cast<uint32_t>(n));
    };
    seal_extra(e.bags, kBagMagic, bag_blob_used(e.bags.head.count), stamp);
    put(kBagBlobName, &e.bags, bag_blob_used(e.bags.head.count));
    seal_extra(e.longs, kLongMagic, long_blob_used(e.longs.head.count), stamp);
    for (uint32_t k = 0; k < kPartsBlobs; ++k) {
        seal_extra(e.parts[k], kPartsMagic, parts_blob_used(e.parts[k].head.count), stamp);
        put(kPartsBlobName[k], &e.parts[k], parts_blob_used(e.parts[k].head.count));
    }
    put(kLongBlobName, &e.longs, long_blob_used(e.longs.head.count));
    put(kVehBlobName, &e.veh, veh_blob_used(e.veh.head.count));
    put(kOutfitBlobName, &e.out, outfit_blob_used(e.out.head.count));
    put(kPartnerBlobName, &e.part, partner_blob_used(e.part.head.count));
}

bool bags_busy();

// The long guns on both characters; one who is not there keeps what was last seen on them.
void store_longs(uint32_t character)
{
    const auto ped = vise::game::Player::local(inv()).ped();
    if (const int me = char_index(character); me >= 0 && ped.valid()) {
        look_at_longs(character, ped.handle());
        look_at_longs(kCharacters[1 - me], partner_ped(kCharacters[1 - me]));
    }
    longs_to_blob(g_extras.longs);
}

// The bags of both characters. While they are still being put back what was loaded holds.
void store_bags(uint32_t character)
{
    BagBlob& b = g_extras.bags;
    if (bags_busy() && g_bags_valid) {
        b = g_bags_pending;
        return;
    }
    std::memset(&b, 0, sizeof b);
    const auto ped = vise::game::Player::local(inv()).ped();
    const int me = char_index(character);
    if (me < 0 || !ped.valid())
        return;
    capture_bags(b, character, ped.handle());
    capture_bags(b, kCharacters[1 - me], partner_ped(kCharacters[1 - me]));
}

// Still waiting to be put back where and how it was saved.
bool vehicle_unfinished(uint32_t id)
{
    for (uint32_t m = 0; g_xv.active && m < g_veh_pending.head.count; ++m)
        if (g_veh_pending.rec[m].id == id)
            return !g_xv.done[m] && !g_xv.in_place[m] && !g_xv.moves[m];
    return false;
}

// The main block's vehicle; with no id of the game it goes under 0.
void look_at_my_parts(const State& now)
{
    if (!(now.flags & kHasVehicle))
        parts_forget(0u);
    else if (!vehicle_unfinished(now.veh_id))
        parts_look(now.veh_id, g_state_vehicle);
}

bool is_parked(NativeHandle h);

// A vehicle that is suddenly somewhere else, and not because the player drove it: the game has placed it anew.
void tell_jump(const VehRec& r, NativeHandle h)
{
    const KnownVehicle* const v = known_find(r.id);
    if (!v || v->h == h || g_xv.active)
        return;
    const float dx = r.x - v->r.x, dy = r.y - v->r.y;
    if (dx * dx + dy * dy > 100.0f * 100.0f)
        logf(VISE_LOG_INFO, "load where saved: the game has put vehicle 0x%08X at (%.0f, %.0f); it was last at (%.0f, %.0f)", r.id, r.x, r.y,
             v->r.x, v->r.y);
}

// Between full looks: what the player drives, the bags and where the partner is; the clothes stay as
// they were last seen. False when a full look is due.
bool refresh_extras(const State& now)
{
    Extras& e = g_extras;
    const float dx = now.px - e.x, dy = now.py - e.y;
    if (!e.valid || e.generation != g.generation || e.character != now.character || now_ms() - e.taken_ms > 60000u ||
        dx * dx + dy * dy > 300.0f * 300.0f)
        return false;
    look_at_my_parts(now);
    if (cfg.personal_vehicles) {
        known_put_main(now);
        known_to_blob(e.veh);
        keep_unfinished_vehicles(e.veh);
    }
    store_longs(now.character);
    store_bags(now.character);
    if (!partner_busy()) {
        static PartnerBlob b;
        std::memset(&b, 0, sizeof b);
        (void)capture_partner(b, now, false);
        if ((b.flags & kPartnerSeen) && b.character == e.part.character) {
            b.head.count = e.part.head.count;
            std::memcpy(b.item, e.part.item, sizeof b.item);
        }
        e.part = b;
    }
    write_extras(now);
    return true;
}

void store_extras(const State& now, bool quiet)
{
    VehBlob& vb = g_extras.veh;
    OutfitBlob& ob = g_extras.out;
    PartnerBlob& pb = g_extras.part;
    std::memset(&vb, 0, sizeof vb);
    std::memset(&ob, 0, sizeof ob);
    std::memset(&pb, 0, sizeof pb);
    const auto i = inv();
    const auto ped = vise::game::Player::local(i).ped();
    if (cfg.personal_vehicles && ped.valid() && ped.exists()) {
        const uint32_t near_count = capture_vehicles(vb, ped.coords());
        for (uint32_t k = 0; k < near_count; ++k) {
            if (is_parked(g_found_vehicle[k]) && known_find(vb.rec[k].id))
                continue; // sent far away: its place is the saved one, whatever becomes of it without ground
            tell_jump(vb.rec[k], g_found_vehicle[k]);
            known_put(vb.rec[k], g_found_vehicle[k]);
            if (!vehicle_unfinished(vb.rec[k].id))
                parts_look(vb.rec[k].id, g_found_vehicle[k]);
        }
        known_put_main(now);
        known_to_blob(vb);
        keep_unfinished_vehicles(vb);
    }
    look_at_my_parts(now);
    uint32_t items = 0;
    if (cfg.outfit && g_or.ph != OutPhase::idle && now.character == g_out_pending.character) {
        items = g_out_pending.head.count; // not on the player yet
        std::memcpy(ob.item, g_out_pending.item, items * sizeof(uint64_t));
    } else if (cfg.outfit && ped.valid() && ped.exists()) {
        items = read_outfit_items(ped.handle(), ob.item, kMaxOutfitItems);
        if (items == UINT32_MAX)
            items = 0;
    }
    ob.head.count = static_cast<uint16_t>(items);
    ob.character = now.character;
    if (partner_busy() && g_part_pending.character != now.character) { // not back yet: what was loaded still holds
        pb = g_part_pending;
        if (const int who = char_index(pb.character); who >= 0)
            pb.boosts = g_char_boosts[who].on;
    } else {
        pb.head.count = static_cast<uint16_t>(capture_partner(pb, now, true));
    }
    store_longs(now.character);
    store_bags(now.character);
    write_extras(now);
    g_extras.valid = true;
    g_extras.generation = g.generation;
    g_extras.taken_ms = now_ms();
    g_extras.character = now.character;
    g_extras.x = now.px;
    g_extras.y = now.py;
    if (quiet)
        return;
    logf(VISE_LOG_INFO, "load where saved: saved %u vehicle(s), %u outfit item(s) and %u bag(s), partner %s", vb.head.count, items, g_extras.bags.head.count,
         pb.flags & kPartnerAlong ? (pb.flags & kPartnerInVehicle ? "with you in the vehicle" : "with you")
         : pb.flags & kPartnerSeen ? "not with you" : "elsewhere");
}

// Takes the state now and makes it the payload the next save writes. `light`: the regular one between saves.
bool store_state(bool light = false)
{
    State now{};
    if (!capture(now))
        return false;
    if (g.ui.save_data_set(g.ui.ctx, kBlobName, g.generation, reinterpret_cast<const char*>(&now), sizeof now) !=
        VISE_OK)
        return false;
    if (!light || !refresh_extras(now))
        store_extras(now, light);
    return true;
}

void bind_save_hooks()
{
    if (const HMODULE vh = GetModuleHandleW(L"ViceHook.dll"))
        g.hold = reinterpret_cast<Plugin::HoldSaves>(reinterpret_cast<void*>(GetProcAddress(vh, "holdGameSaves")));
    if (const HMODULE xi = GetModuleHandleW(L"xinput1_4.dll"))
        g.xinput = reinterpret_cast<Plugin::XInputGetStateFn>(
            reinterpret_cast<void*>(GetProcAddress(xi, "XInputGetState")));
    // Extra pause keys (virtual-key codes), e.g. pause_keys=0x1B,0x50
    wchar_t buf[128]{};
    GetPrivateProfileStringW(L"load_where_saved", L"pause_keys", L"0x1B", buf, 128, g.ini);
    g.pause_key_count = 0;
    for (wchar_t* p = buf; *p && g.pause_key_count < 8;) {
        wchar_t* end = nullptr;
        const long vk = wcstol(p, &end, 0);
        if (end == p)
            break;
        if (vk > 0 && vk < 256)
            g.pause_keys[g.pause_key_count++] = static_cast<int>(vk);
        p = end;
        while (*p == L',' || *p == L' ')
            ++p;
    }
    if (g.pause_key_count == 0) {
        g.pause_keys[0] = VK_ESCAPE;
        g.pause_key_count = 1;
    }
    logf(VISE_LOG_INFO, "load where saved: state is taken at saves (save hold %s, %d pause key(s)%s)",
         g.hold ? "on" : "unavailable", g.pause_key_count, g.xinput ? " + controller Start" : "");
}

// ---------------------------------------------------------------------------------------------
// After a load: the vehicles go back to where they stood, the outfit goes back on

// The game puts the vehicles it keeps back by itself, but on its own idea of where (around the player, or at home).
// Every vehicle of the block is looked for by its id for a while; one that stands elsewhere than saved is moved
// to the saved place, in the saved condition. One that somebody drives is left alone. The vehicle of the main block
// waits until the main restore is through with it.

void lock_seat(bool on);
void cover_off(int32_t ms);
void maker_stop();
void bags_reset();

// Vehicles the mod has sent to a place far from the player (see parked_tick).
struct Parked {
    NativeHandle h{};
    VehRec r{};
};
constexpr uint32_t kMaxParked = 16;
Parked g_parked[kMaxParked];
uint32_t g_parked_count = 0;
bool is_parked(NativeHandle h)
{
    return std::any_of(g_parked, g_parked + g_parked_count, [h](const Parked& p) { return p.h == h; });
}
bool g_load_ours = false; // the present world comes from a load the mod placed

void outfit_release(OutfitRestore& o)
{
    if (o.coll >= 0)
        (void)inv().invoke_void(N::MISC::_RELEASE_OUTFIT_COLLECTION, o.coll);
    o.coll = -1;
    o.have_req = false;
}

void extras_reset()
{
    g_xv = ExtraVehicles{};
    outfit_release(g_or);
    outfit_release(g_partner_or);
    g_or = OutfitRestore{};
    g_partner_or = OutfitRestore{};
    lock_seat(false);
    cover_off(0);
    g_pr = PartnerRestore{};
    g_details = Details{};
    g_join_wanted = false;
    for (Boost& e : g_boost) // they went with the old world
        e.on = false;
    for (CharBoosts& c : g_char_boosts)
        c = CharBoosts{};
    g_boosts_char = -1;
    g_veh_valid = g_out_valid = g_part_valid = g_bags_valid = false;
    g_load_ours = false;
    g_parked_count = 0;
    g_landing_count = 0;
    g_after_count = 0;
    g_parts_count = 0;
    g_known_count = 0;
    maker_stop();
    bags_reset();
}

void extras_start()
{
    if (g_veh_valid && cfg.personal_vehicles && g_veh_pending.head.count) {
        g_xv = ExtraVehicles{};
        g_xv.active = true;
        g_xv.left = kExtraVehiclesWindow;
        g_xv.next = 0.5;
        if (g.pending.flags & kAirborne) // its saved place is in the air: only the main restore can put it there
            for (uint32_t m = 0; m < g_veh_pending.head.count; ++m)
                if (g_veh_pending.rec[m].id == g.pending.veh_id)
                    g_xv.done[m] = true;
    }
    if (g_out_valid && cfg.outfit && g_out_pending.head.count) {
        g_or = OutfitRestore{};
        g_or.ph = OutPhase::wait;
    }
}

// A vehicle saved with a dead engine or tank comes back with the same one, but putting that damage back can set it on
// fire although the fire had burnt out, or never was. Such a vehicle is not let burn until something new happens to the
// engine or the tank: more damage, or a repair. What was on fire in the save is left to the game.
struct Calmed {
    NativeHandle h{};
    uint64_t model = 0;
    uint32_t id = 0;
    bool fresh = true; // not looked at since the damage was put back
    float engine = 0.0f, tank = 0.0f;
};
constexpr float kWeakPart = 0.5f;
Calmed g_calmed[kMaxVehicles];
uint32_t g_calmed_count = 0;
double g_calm_next = 0.0;

void let_burn(NativeHandle h, bool on)
{
    const auto i = inv();
    (void)i.invoke_void(N::VEHICLE::SET_DISABLE_VEHICLE_ENGINE_FIRES, h, !on);
    (void)i.invoke_void(N::VEHICLE::SET_DISABLE_VEHICLE_PETROL_TANK_FIRES, h, !on);
}

// Before the damage is put back.
void calm_vehicle(const vise::game::Vehicle& veh, const VehRec& r)
{
    const auto weak = [](float v) { return v >= 0.0f && v < kWeakPart; };
    if (!cfg.vehicle_damage || (r.flags & 2u) || !(weak(r.engine) || weak(r.tank)))
        return;
    uint32_t at = 0;
    while (at < g_calmed_count && !(g_calmed[at].h == veh.handle()))
        ++at;
    if (at == kMaxVehicles)
        return;
    if (at == g_calmed_count) {
        ++g_calmed_count;
        logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X was saved with engine %.2f, tank %.2f; kept from catching fire", r.id, r.engine, r.tank);
    }
    g_calmed[at] = Calmed{veh.handle(), veh.model_hash(), r.id, true, r.engine, r.tank};
    let_burn(veh.handle(), false);
}

void calm_tick(double dt)
{
    if (!g_calmed_count)
        return;
    g_calm_next -= dt;
    if (g_calm_next > 0.0)
        return;
    constexpr double kStep = 0.5;
    g_calm_next = kStep;
    const auto i = inv();
    for (uint32_t k = 0; k < g_calmed_count;) {
        Calmed& c = g_calmed[k];
        const vise::game::Vehicle veh(i, c.h);
        bool over = !veh.exists() || veh.model_hash() != c.model;
        if (!over) {
            const float engine = veh.engine_health(), tank = veh.petrol_tank_health();
            if (c.fresh) {
                c.fresh = false;
                if (i.call<bool>(N::FIRE::IS_ENTITY_ON_FIRE, c.h)) // lit before it was kept from it
                    (void)i.invoke_void(N::FIRE::STOP_ENTITY_FIRE, c.h, false, false);
                c.engine = engine;
                c.tank = tank;
            } else if (std::fabs(engine - c.engine) > 0.005f || std::fabs(tank - c.tank) > 0.005f) {
                let_burn(c.h, true);
                logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X can catch fire again (engine %.2f, tank %.2f)", c.id, engine, tank);
                over = true;
            }
        }
        if (over)
            g_calmed[k] = g_calmed[--g_calmed_count];
        else
            ++k;
    }
}

void vehicle_condition(const vise::game::Vehicle& veh, const VehRec& r)
{
    const auto i = inv();
    calm_vehicle(veh, r);
    if (cfg.vehicle_damage) {
        if (const PartSet* const p = parts_find(r.id))
            write_parts(veh.handle(), *p);
        // A save of 1.4.1 or older has the averages only. In the engine and the tank those do harm (see PartCell), so
        // these stay as the game made them.
        else if (r.body >= 0.0f && r.body <= 1.0f)
            veh.set_body_health(r.body);
        for (int32_t t = 0; t < vise::game::Vehicle::kScriptTyreCount; ++t)
            if ((r.tyres & (1u << t)) && !i.call<bool>(N::VEHICLE::IS_VEHICLE_TYRE_BURST, veh.handle(), t, false))
                (void)i.invoke_void(N::VEHICLE::SET_VEHICLE_TYRE_BURST, veh.handle(), t, false, 1000.0f);
    }
    if (r.petrol >= 0.0f && r.petrol <= 1.0f)
        veh.set_petrol_level_fraction(r.petrol);
    if (r.dirt >= 0.0f && r.dirt <= 1.0f)
        veh.set_dirt_level(r.dirt);
}

// Takes away what stands where a vehicle is about to be put, traffic above all: two vehicles in one place are thrown
// apart and wrecked. The game's vehicle script clears the place with the same mask before it puts a vehicle there.
void clear_spot(uint64_t model, const Vec3& at)
{
    constexpr uint64_t kMask = 0x0B5C018Bu;
    const auto i = inv();
    alignas(16) float lo[4]{}, hi[4]{};
    (void)i.invoke_void(N::MISC::GET_MODEL_DIMENSIONS, model, &lo[0], &hi[0]);
    const float half = 0.5f * std::fmax(hi[0] - lo[0], hi[1] - lo[1]);
    (void)i.invoke_void(N::MISC::CLEAR_AREA, at, half >= 1.0f && half <= 10.0f ? half : 2.5f, kMask);
}

// A vehicle that has just been moved drops to the ground and can be hit before it stands. It takes no damage until
// then, and its condition is put back once, when that is over (landing_tick).
void land_vehicle(const vise::game::Vehicle& veh, const VehRec& r)
{
    uint32_t at = 0;
    while (at < g_landing_count && !(g_landing[at].h == veh.handle()))
        ++at;
    if (at == kMaxVehicles) {
        vehicle_condition(veh, r);
        return;
    }
    if (at == g_landing_count)
        ++g_landing_count;
    g_landing[at] = Landing{veh.handle(), r, 0.0};
    VehRec& l = g_landing[at].r;
    l.model = veh.model_hash();
    if (!cfg.vehicle_damage) { // it will be repaired
        l.body = l.engine = l.tank = 1.0f;
        l.tyres = 0u;
        l.flags &= ~2u;
        PartSet none;
        none.veh = l.id;
        parts_put(none);
    } else if (!parts_find(l.id)) { // not known what was broken: see vehicle_condition
        l.engine = veh.engine_health();
        l.tank = veh.petrol_tank_health();
    }
    calm_vehicle(veh, l);
    (void)inv().invoke_void(N::ENTITY::SET_ENTITY_INVINCIBLE, veh.handle(), true);
}

void place_vehicle(const vise::game::Vehicle& veh, const VehRec& r)
{
    const bool ground = stands_on_ground(r.model);
    (void)veh.set_coords_and_heading(Vec3{r.x, r.y, ground ? r.z + 0.3f : r.z}, r.heading);
    if (ground)
        veh.set_on_ground_properly();
    else
        veh.set_rotation_rad(Vec3{r.rx, r.ry, r.rz});
    land_vehicle(veh, r);
}

// The same for a place without ground under it yet: the vehicle stays frozen there. False when there is no room to
// remember it by.
bool send_vehicle_far(const vise::game::Vehicle& veh, const VehRec& r)
{
    uint32_t at = 0;
    while (at < g_parked_count && !(g_parked[at].h == veh.handle()))
        ++at;
    if (at == kMaxParked)
        return false;
    vehicle_condition(veh, r);
    veh.freeze_entity_position(true);
    (void)veh.set_coords_and_heading(Vec3{r.x, r.y, r.z}, r.heading);
    veh.set_rotation_rad(Vec3{r.rx, r.ry, r.rz});
    g_parked[at] = Parked{veh.handle(), r};
    if (at == g_parked_count)
        ++g_parked_count;
    return true;
}

bool personal_vehicle(uint32_t veh_id);
bool main_restore_busy() { return g.phase != Phase::idle && g.phase != Phase::done; }

bool has_landed(const vise::game::Vehicle& veh, double t)
{
    constexpr double kLeast = 1.0, kMost = 8.0;
    if (main_restore_busy() && veh.handle() == g.veh) // the player is still being seated
        return false;
    if (t < kLeast)
        return false;
    const auto i = inv();
    return t >= kMost || i.call<NativeHandle>(N::VEHICLE::GET_PED_IN_VEHICLE_SEAT, veh.handle(), int32_t{-1}).valid() ||
           (i.call<bool>(N::ENTITY::HAS_COLLISION_LOADED_AROUND_ENTITY, veh.handle()) && veh.speed() < 0.5f);
}

void landing_tick(double dt)
{
    if (!g_landing_count || s.loading.load() == 1)
        return;
    const auto i = inv();
    for (uint32_t k = 0; k < g_landing_count;) {
        Landing& l = g_landing[k];
        const vise::game::Vehicle veh(i, l.h);
        if (veh.exists() && veh.model_hash() == l.r.model) {
            l.t += dt;
            if (!has_landed(veh, l.t)) {
                ++k;
                continue;
            }
            const auto ps = veh.petrol_capacity_and_level();
            const bool fire = i.call<bool>(N::FIRE::IS_ENTITY_ON_FIRE, l.h);
            logf(VISE_LOG_INFO,
                 "load where saved: vehicle 0x%08X stands after %.1f s: body %.2f, engine %.2f, tank %.2f, fuel %.2f%s; "
                 "put back as saved: %.2f, %.2f, %.2f, %.2f",
                 l.r.id, l.t, veh.body_health(), veh.engine_health(), veh.petrol_tank_health(),
                 ps && ps->capacity > 0.0f ? ps->level / ps->capacity : -1.0f, fire ? ", on fire" : "", l.r.body, l.r.engine, l.r.tank,
                 l.r.petrol);
            (void)i.invoke_void(N::ENTITY::SET_ENTITY_INVINCIBLE, l.h, false);
            if (fire && !(l.r.flags & 2u))
                (void)i.invoke_void(N::FIRE::STOP_ENTITY_FIRE, l.h, false, false);
            if (!cfg.vehicle_damage)
                (void)veh.repair();
            vehicle_condition(veh, l.r);
            if (cfg.vehicle_damage) {
                char text[340];
                const PartSet* const p = parts_find(l.r.id);
                if (p)
                    parts_text(*p, text, sizeof text);
                logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X: %u damaged part(s) in the save: %s", l.r.id, p ? p->n : 0u,
                     p ? text : "not known (saved by 1.4.1 or older); engine and tank left as the game made them");
            }
            if (g_after_count < kMaxVehicles)
                g_after[g_after_count++] = After{l.h, l.r.id, 0.0};
        }
        l = g_landing[--g_landing_count];
    }
}

void after_tick(double dt)
{
    constexpr double kAfter = 5.0;
    const auto i = inv();
    for (uint32_t k = 0; k < g_after_count;) {
        After& a = g_after[k];
        const vise::game::Vehicle veh(i, a.h);
        const bool here = veh.exists();
        if (here && (a.t += dt) < kAfter) {
            ++k;
            continue;
        }
        if (here) {
            char text[300] = "cannot be read";
            PartSet p;
            if (read_parts(a.h, p))
                parts_text(p, text, sizeof text);
            logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X %.0f s later: body %.2f, engine %.2f, tank %.2f%s; %u damaged part(s): %s",
                 a.id, a.t, veh.body_health(), veh.engine_health(), veh.petrol_tank_health(),
                 i.call<bool>(N::FIRE::IS_ENTITY_ON_FIRE, a.h) ? ", on fire" : "", p.n, text);
        }
        a = g_after[--g_after_count];
    }
}

// Close enough to the saved place to be called the same; what stands on the ground must also face the same way.
bool stands_as_saved(const vise::game::Vehicle& veh, const VehRec& r)
{
    const Vec3 p = veh.coords();
    const float dx = p.x - r.x, dy = p.y - r.y;
    // A boat drifts: moving it back for every metre would never end.
    const float slack = inv().call<bool>(N::VEHICLE::IS_THIS_MODEL_A_BOAT, r.model) ? 3.0f : 1.0f;
    if (dx * dx + dy * dy > slack * slack || std::fabs(p.z - r.z) > 2.0f)
        return false;
    constexpr float kTurn = 6.2831853f;
    return !stands_on_ground(r.model) || std::fabs(std::remainder(veh.heading_rad() - r.heading, kTurn)) <= 0.15f;
}

void extras_tick(double dt)
{
    if (!g_xv.active)
        return;
    g_xv.left -= dt;
    g_xv.next -= dt;
    const bool last = g_xv.left <= 0.0;
    if (g_xv.next > 0.0 && !last)
        return;
    g_xv.next = 0.5;
    const auto i = inv();
    const auto player = vise::game::Player::local(i);
    const auto ped = player.ped();
    if (ped.valid() && ped.exists()) {
        const Vec3 me = ped.coords();
        const auto set = i.try_call<uint64_t>(kCreateItemset, true);
        if (set.has_value() && *set != 0) {
            const int32_t n = i.call<int32_t>(kEntitiesNearPoint, me, kVehicleScanRadius, *set, kEntityTypeVehicle);
            const int32_t size = n > 0 ? i.call<int32_t>(kItemsetSize, *set) : 0;
            for (int32_t k = 0; k < size && k < kMaxScanItems; ++k) {
                const NativeHandle h = i.call<NativeHandle>(kVehicleFromItem, i.call<uint64_t>(kItemsetItem, k, *set));
                if (!h.valid())
                    continue;
                const uint32_t id = vehicle_id(h);
                if (id == 0u || (id == g.pending.veh_id && main_restore_busy()))
                    continue;
                if (g_xv.strangers < std::size(g_xv.stranger) && !std::any_of(g_veh_pending.rec, g_veh_pending.rec + g_veh_pending.head.count, [id](const VehRec& e) { return e.id == id; }) &&
                    std::find(g_xv.stranger, g_xv.stranger + g_xv.strangers, id) == g_xv.stranger + g_xv.strangers) {
                    g_xv.stranger[g_xv.strangers++] = id;
                    const Vec3 p = vise::game::Vehicle(i, h).coords();
                    logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X (%s) is at (%.0f, %.0f); the save does not say where it belongs", id,
                         personal_vehicle(id) ? "your own" : "not your own", p.x, p.y);
                }
                for (uint32_t m = 0; m < g_veh_pending.head.count; ++m) {
                    const VehRec& r = g_veh_pending.rec[m];
                    if (r.id != id || g_xv.done[m])
                        continue;
                    const vise::game::Vehicle veh(i, h);
                    if (!veh.exists() || veh.model_hash() != r.model)
                        break;
                    // Vehicle::ped_in_seat of the SDK asks for the last ped in the seat, not the present one.
                    if (player.current_vehicle(true).handle() == h ||
                        i.call<NativeHandle>(N::VEHICLE::GET_PED_IN_VEHICLE_SEAT, h, int32_t{-1}).valid()) {
                        g_xv.done[m] = true; // taken
                        break;
                    }
                    if (veh.speed() > 2.0f)
                        break; // still dropping to the ground: look again on the next pass
                    if (stands_as_saved(veh, r)) {
                        if (g_xv.in_place[m] == 0u && g_xv.moves[m] == 0u) {
                            // The game has put it there itself, but not always with its damage.
                            if (cfg.vehicle_damage && parts_find(r.id))
                                land_vehicle(veh, r);
                            else
                                calm_vehicle(veh, r);
                        }
                        if (++g_xv.in_place[m] >= kPassesInPlace)
                            g_xv.done[m] = true;
                        break;
                    }
                    g_xv.in_place[m] = 0;
                    if (g_xv.moves[m] >= kMaxMoves) {
                        g_xv.done[m] = true; // something keeps it from standing there
                        logf(VISE_LOG_WARN, "load where saved: vehicle 0x%08X does not stay in its saved place; left where it is", id);
                        break;
                    }
                    const Vec3 p = veh.coords();
                    const float dx = p.x - r.x, dy = p.y - r.y, dz = p.z - r.z;
                    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                    const float px = r.x - me.x, py = r.y - me.y;
                    const float metres = std::sqrt(px * px + py * py);
                    if (metres <= kMoveRadius) {
                        clear_spot(r.model, Vec3{r.x, r.y, r.z});
                        place_vehicle(veh, r);
                    } else if (!send_vehicle_far(veh, r)) {
                        g_xv.done[m] = true;
                        break;
                    }
                    known_put(r, h);
                    if (g_xv.moves[m]++ == 0u) {
                        ++g_xv.moved;
                        g_xv.far_away += metres > kMoveRadius ? 1u : 0u;
                    }
                    logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X was %.1f m from its saved place; moved back, %.0f m from you", id, d, metres);
                    break;
                }
            }
            (void)i.invoke_void(kDestroyItemset, *set);
        }
    }
    if (last) {
        g_xv.active = false;
        logf(VISE_LOG_INFO, "load where saved: %u of %u saved vehicle(s) moved back to their place (%u of them far from you)",
             g_xv.moved, g_veh_pending.head.count, g_xv.far_away);
    }
}

// Puts `items` on `ped`; `who` starts the log lines.
void outfit_run(OutfitRestore& o, double dt, NativeHandle ped, const uint64_t* items, uint32_t want, const char* who)
{
    const auto i = inv();
    o.t += dt;
    switch (o.ph) {
    case OutPhase::wait: {
        if (o.t < 2.0) // the game dresses the player itself first
            return;
        const auto coll = i.try_call<int32_t>(N::MISC::_REQUEST_OUTFIT_COLLECTION);
        if (!coll.has_value()) {
            logf(VISE_LOG_WARN, "load where saved: %sno outfit collection; the outfit is left as the game made it", who);
            o.ph = OutPhase::idle;
            return;
        }
        o.coll = *coll;
        uint32_t put = 0;
        for (uint32_t k = 0; k < want; ++k)
            if (i.try_call<bool>(N::MISC::_INSERT_OUTFIT_COLLECTION_ITEM, o.coll, items[k]).value_or(false))
                ++put;
        const bool taken = put != 0u && i.try_call<bool>(kOutfitLoad, o.coll).value_or(false);
        if (!taken) {
            logf(VISE_LOG_WARN, "load where saved: %sthe outfit was not taken (%u of %u items accepted); left as the game made it",
                 who, put, want);
            outfit_release(o);
            o.ph = OutPhase::idle;
            return;
        }
        if (put != want)
            logf(VISE_LOG_INFO, "load where saved: %s%u of %u outfit items are not available now and stay as they are", who, want - put,
                 want);
        o.ph = OutPhase::load;
        o.t = 0.0;
        return;
    }
    case OutPhase::load: {
        if (!o.have_req) {
            o.req = i.call<NativeHandle>(N::MISC::_GET_APPEARANCE_OF_OUTFIT_COLLECTION, o.coll);
            o.have_req = true;
        }
        if (i.call<bool>(N::MISC::_HAS_OUTFIT_REQUEST_LOADED, o.req)) {
            const bool ok = i.call<bool>(N::INVENTORY::_APPLY_INVENTORY_ITEM_TO_PED, ped, o.req, false);
            outfit_release(o);
            ++o.tries;
            logf(VISE_LOG_INFO, "load where saved: %soutfit of %u item(s) put on (%s)", who, want, ok ? "ok" : "refused");
            o.ph = OutPhase::verify;
            o.t = 0.0;
        } else if (o.t > 8.0) {
            logf(VISE_LOG_WARN, "load where saved: %sthe outfit did not load in time; left as the game made it", who);
            outfit_release(o);
            o.ph = OutPhase::idle;
        }
        return;
    }
    case OutPhase::verify: {
        if (o.t < 3.0)
            return;
        // The game may dress the player again after us: look once, and put the outfit on once more if it did.
        static uint64_t now_items[kMaxOutfitItems], saved_items[kMaxOutfitItems];
        const uint32_t n = read_outfit_items(ped, now_items, kMaxOutfitItems);
        std::memcpy(saved_items, items, want * sizeof(uint64_t));
        std::sort(saved_items, saved_items + want);
        bool same = n == want;
        if (same) {
            std::sort(now_items, now_items + n);
            same = std::equal(now_items, now_items + n, saved_items);
        }
        if (same || n == UINT32_MAX || o.tries >= 2) {
            logf(VISE_LOG_INFO, "load where saved: %soutfit %s", who, same ? "is as saved" : "differs from the saved one after the attempts");
            o.ph = OutPhase::idle;
            return;
        }
        logf(VISE_LOG_INFO, "load where saved: %sthe game changed the outfit (%u items, saved %u); putting it on again", who, n, want);
        o.ph = OutPhase::wait;
        o.t = 2.0;
        return;
    }
    default:
        return;
    }
}

void outfit_tick(double dt)
{
    if (g_or.ph == OutPhase::idle && g_partner_or.ph == OutPhase::idle)
        return;
    const auto i = inv();
    const uint32_t character = vise::game::Protagonist(i).get_character_hash();
    if (g_or.ph != OutPhase::idle) {
        const auto ped = vise::game::Player::local(i).ped();
        if (character != g_out_pending.character) {
            outfit_release(g_or);
            g_or.ph = OutPhase::idle;
        } else if (ped.valid() && ped.exists()) {
            outfit_run(g_or, dt, ped.handle(), g_out_pending.item, g_out_pending.head.count, "");
        }
    }
    if (g_partner_or.ph != OutPhase::idle) {
        const vise::game::Ped ped(i, partner_ped(g_part_pending.character));
        if (character == g_part_pending.character || !ped.valid() || !ped.exists()) {
            outfit_release(g_partner_or);
            g_partner_or.ph = OutPhase::idle;
        } else {
            outfit_run(g_partner_or, dt, ped.handle(), g_part_pending.item, g_part_pending.head.count, "partner: ");
        }
    }
}

void save_data_tick(double dt)
{
    if (!g.ui_ok || !g.ui.save_data_get || !g.ui.save_data_set)
        return;
    uint64_t gen = 0;
    State loaded{};
    uint32_t size = 0;
    int32_t present = 0;
    const auto st = g.ui.save_data_get(g.ui.ctx, kBlobName, &gen, reinterpret_cast<char*>(&loaded),
                                       sizeof loaded, &size, &present);
    if (st != VISE_OK && st != VISE_ERR_OUT_OF_MEMORY)
        return;
    if (!g.have_generation || gen != g.generation) { // a save was loaded
        g.have_generation = true;
        g.generation = gen;
        g.pending_valid = st == VISE_OK && present == 1 && state_ok(loaded, size);
        g_bags_ours = g.pending_valid;
        g.pending = loaded;
        g.pending_gen = gen;
        g.phase = g.pending_valid ? Phase::wait_ready : Phase::idle;
        g.veh = {};
        g.search_left = 0.0;
        g.hold_search_left = 0.0;
        extras_reset();
        {
            // The other blocks are asked for here, at the very first tick, as the main one is.
            static VehBlob vb;
            static OutfitBlob ob;
            static PartnerBlob pb;
            std::memset(&vb, 0, sizeof vb);
            std::memset(&ob, 0, sizeof ob);
            std::memset(&pb, 0, sizeof pb);
            uint64_t g2 = 0;
            uint32_t vsize = 0, osize = 0, psize = 0;
            int32_t vpres = 0, opres = 0, ppres = 0;
            const bool vok = g.ui.save_data_get(g.ui.ctx, kVehBlobName, &g2, reinterpret_cast<char*>(&vb), sizeof vb,
                                                &vsize, &vpres) == VISE_OK && vpres == 1;
            const bool ook = g.ui.save_data_get(g.ui.ctx, kOutfitBlobName, &g2, reinterpret_cast<char*>(&ob),
                                                sizeof ob, &osize, &opres) == VISE_OK && opres == 1;
            const bool pok = g.ui.save_data_get(g.ui.ctx, kPartnerBlobName, &g2, reinterpret_cast<char*>(&pb),
                                                sizeof pb, &psize, &ppres) == VISE_OK && ppres == 1;
            g_part_valid = g.pending_valid && pok && partner_blob_ok(pb, psize, loaded.crc) &&
                           char_index(pb.character) >= 0 && pb.character != loaded.character;
            if (g_part_valid)
                g_part_pending = pb;
            g_veh_valid = g.pending_valid && vok && veh_blob_ok(vb, vsize, loaded.crc);
            g_out_valid = g.pending_valid && ook && outfit_blob_ok(ob, osize, loaded.crc);
            static BagBlob bb;
            std::memset(&bb, 0, sizeof bb);
            uint32_t bsize = 0;
            int32_t bpres = 0;
            const bool bok = g.ui.save_data_get(g.ui.ctx, kBagBlobName, &g2, reinterpret_cast<char*>(&bb), sizeof bb,
                                                &bsize, &bpres) == VISE_OK && bpres == 1;
            g_bags_valid = g.pending_valid && bok && bag_blob_ok(bb, bsize, loaded.crc);
            if (g_bags_valid)
                g_bags_pending = bb;
            static LongBlob lb;
            std::memset(&lb, 0, sizeof lb);
            uint32_t lsize = 0;
            int32_t lpres = 0;
            const bool lok = g.ui.save_data_get(g.ui.ctx, kLongBlobName, &g2, reinterpret_cast<char*>(&lb), sizeof lb,
                                                &lsize, &lpres) == VISE_OK && lpres == 1;
            longs_loaded(g.pending_valid && lok && long_blob_ok(lb, lsize, loaded.crc) ? &lb : nullptr, g.pending_valid,
                         loaded.character, loaded.weapon);
            for (const char* const name : kPartsBlobName) {
                static PartsBlob db;
                std::memset(&db, 0, sizeof db);
                uint32_t dsize = 0;
                int32_t dpres = 0;
                if (g.ui.save_data_get(g.ui.ctx, name, &g2, reinterpret_cast<char*>(&db), sizeof db, &dsize, &dpres) == VISE_OK &&
                    dpres == 1 && g.pending_valid && parts_blob_ok(db, dsize, loaded.crc))
                    parts_from_blob(db);
            }
            if (g_veh_valid) {
                g_veh_pending = vb;
                known_from_blob(vb);
            }
            if (g_out_valid)
                g_out_pending = ob;
        }
        g.timer = 0.0;
        g.capture_timer = -5.0; // let the load settle before the first capture
        logf(VISE_LOG_INFO, "load where saved: save loaded (generation %llu): %s",
             static_cast<unsigned long long>(gen),
             g.pending_valid ? "it carries the mod's state" : present == 1 ? "its mod state is unreadable; ignored"
                                                                           : "no mod state in it");
        return;
    }
    // The state goes into the payload only when a save is about to happen; the game writes the
    // payload with that save.
    const bool restoring = main_restore_busy(); // keep the loaded state
    const auto world_up = [] { return s.loading.load() != 1 && !call_bool(N::CAMERA::IS_SCREEN_FADED_OUT); };

    // Manual saves: the pause menu saves while the world is frozen, so the frame its key goes down
    // holds exactly what the save will hold.
    if (pause_key_pressed() && !restoring && world_up()) {
        if (store_state())
            logf(VISE_LOG_INFO, "load where saved: state taken as the pause menu opens");
    }

    // The pause menu may have come up without the mod seeing the key. In it the game's frame counter stands still while
    // the ticks go on, and the world is as the save will hold it.
    {
        static int32_t frame = 0;
        static uint64_t since = 0;
        static uint32_t ticks = 0;
        static bool taken = false;
        const int32_t f = inv().call<int32_t>(N::MISC::GET_FRAME_COUNT);
        if (f != frame) {
            frame = f;
            since = now_ms();
            ticks = 0;
            taken = false;
        } else if (!taken && ++ticks >= 3u && now_ms() - since > 150u && !restoring && world_up()) {
            taken = true;
            if (store_state())
                logf(VISE_LOG_INFO, "load where saved: state taken in the pause menu");
        }
    }
    // Whatever asks for a save next, the state is never older than this.
    g.capture_timer += dt;
    if (g.capture_timer >= 1.0 && !restoring && world_up()) {
        g.capture_timer = 0.0;
        (void)store_state(true);
    }

    // Autosaves and story saves: VISE holds the request a frame, the state is taken, then it goes.
    if (g.hold) {
        if (g.hold_cooldown > 0.0) {
            g.hold_cooldown -= dt; // let VISE replay the held request
            return;
        }
        const uint32_t queued = g.hold(400u); // lapses by itself if ticks stop (pause, loading)
        if (queued == UINT32_MAX) {
            g.hold = nullptr;
            logf(VISE_LOG_WARN, "load where saved: VISE cannot hold game saves here; the state taken every second is used");
        } else if (queued & 7u) {
            if (!restoring && world_up() && store_state())
                logf(VISE_LOG_INFO, "load where saved: state taken for the game's %s",
                     (queued & 4u) ? "autosave" : "story save");
            (void)g.hold(0u); // release: VISE replays the request on its next tick
            g.hold_cooldown = 1.5;
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Restore after a load

void partner_start();
void details_start();
void bags_start();
void cover_on();

void ensure_saved_weapon(const vise::game::NativeInvoker& i, vise::NativeHandle ped_h, uint32_t weapon_hash)
{
    if (!ped_h.valid())
        return;
    const auto dis = i.try_call<bool>(N::WEAPON::_IS_WEAPON_SELECTION_DISABLED_FOR_PED, ped_h, int32_t{0});
    if (dis.has_value() && *dis) {
        (void)i.invoke_void(N::WEAPON::_ENABLE_WEAPON_SELECTION_FOR_PED, ped_h, int32_t{1});
        (void)i.invoke_void(N::PED::SET_PED_ENABLE_WEAPON_BLOCKING, ped_h, false);
    }
    if (weapon_hash == 0u || weapon_hash == 0x5595784Fu)
        return;
    vise::game::Weapon w(i);
    if (!w.ped_has(ped_h, weapon_hash))
        return;
    if (w.current_weapon(ped_h).value_or(0u) != weapon_hash)
        w.equip(ped_h, weapon_hash, true);
}

void set_boost(int b, NativeHandle ped, bool on)
{
    g_own_boost_call = true;
    (void)inv().invoke_void(kBoostNative[b], ped, on, true);
    g_own_boost_call = false;
    note_boost(b, ped.lo, ped.hi, on);
}

// Keeps account of each character's boosts. The ones the mod gave back end as the scripts would end them: by hunger
// or tiredness, death or arrest. They stay with their character, and once a script switches one on it is the script's again.
void boosts_tick(double dt)
{
    constexpr double kEvery = 0.25;
    static double next = 0.0;
    if ((next -= dt) > 0.0)
        return;
    next = kEvery;
    const auto i = inv();
    const auto ped = vise::game::Player::local(i).ped();
    if (s.loading.load() == 1 || !ped.valid() || !ped.exists())
        return;
    const int me = char_index(vise::game::Protagonist(i).get_character_hash());
    if (me < 0)
        return;
    const uint32_t scripts = g_script_boosts.exchange(0);
    uint32_t ended[2] = {g_conditions[0].exchange(0), g_conditions[1].exchange(0)};
    ended[me] |= g_conditions[2].exchange(0);
    if (i.call<bool>(N::PED::IS_PED_DEAD_OR_DYING, ped.handle(), true) ||
        i.call<bool>(N::PLAYER::IS_PLAYER_BEING_ARRESTED, ped.handle(), true))
        ended[me] = 7u;
    if (g_boosts_char >= 0 && g_boosts_char != me) { // a switch: what has just gone off waits for them
        CharBoosts& left = g_char_boosts[g_boosts_char];
        left.on |= left.late;
        left.late = 0u;
    }
    g_boosts_char = me;
    CharBoosts& other = g_char_boosts[1 - me];
    if (other.own_active) {
        for (int b = 0; b < 3; ++b)
            if ((other.own & (1u << b)) && !(scripts & (1u << b)))
                set_boost(b, other.own_ped, false);
        other.own_active = false;
    }
    other.own &= ~ended[1 - me];
    other.on &= ~ended[1 - me];
    CharBoosts& mine = g_char_boosts[me];
    if (mine.own) {
        mine.own &= ~scripts;
        for (int b = 0; b < 3; ++b) {
            const uint32_t bit = 1u << b;
            if (!(mine.own & bit))
                continue;
            if (mine.own_active && (ended[me] & bit))
                set_boost(b, ped.handle(), false);
            else if (!mine.own_active && !(ended[me] & bit))
                set_boost(b, ped.handle(), true);
        }
        mine.own_ped = ped.handle();
        mine.own_active = true;
        mine.own &= ~ended[me];
    }
    uint32_t now = 0;
    for (int b = 0; b < 3; ++b)
        if (g_boost[b].on.load() && g_boost[b].ped_lo.load() == ped.handle().lo && g_boost[b].ped_hi.load() == ped.handle().hi)
            now |= 1u << b;
    if (const uint32_t off = mine.on & ~now) {
        mine.late |= off;
        mine.late_left = 5.0;
    } else if ((mine.late_left -= kEvery) <= 0.0) {
        mine.late = 0u;
    }
    mine.late &= ~(now | ended[me]);
    mine.on = now;
}

void restore_ped(const State& st)
{
    const auto i = inv();
    const auto ped = vise::game::Player::local(i).ped();
    ped.set_heading_rad(st.heading);
    // Boosts first: they raise the most health and ability there can be.
    for (auto& c : g_conditions)
        c = 0u;
    g_script_boosts = 0;
    if (const int who = char_index(st.character); who >= 0) {
        CharBoosts& mine = g_char_boosts[who];
        mine = CharBoosts{};
        for (int b = 0; b < 3; ++b)
            if (cfg.boost[b] && (st.boosts & (1u << b)) && !g_boost[b].on.load()) {
                set_boost(b, ped.handle(), true);
                mine.own |= 1u << b;
            }
        mine.on = mine.own;
        mine.own_ped = ped.handle();
        mine.own_active = true;
    }
    if (cfg.ability_meter && st.ability >= 0.0f && std::isfinite(st.ability)) { // the way the scripts carry it over a character switch
        (void)i.invoke_void(N::PLAYER::_SET_PLAYER_SPECIAL_ABILITY_METER, ped.handle(), int32_t{0}, 0.0f);
        (void)i.invoke_void(N::PLAYER::_CHANGE_PED_SPECIAL_ABILITY_METER, ped.handle(), int32_t{0},
                            std::fmin(st.ability, 1.0f), false, true);
    }
    for (int32_t z = 0; z < 6; ++z)
        if (cfg.armour && std::isfinite(st.armour[z]) && st.armour[z] > 0.0f &&
            st.armour[z] > i.call<float>(N::PED::_GET_PED_ARMOUR_ON_BODY_PART, ped.handle(), z))
            ped.set_armour_zone(z, st.armour[z]);
    if (cfg.health && st.health > 0) // the maximum is lower when the health boost is not brought back
        ped.set_health(st.health < ped.max_health() ? st.health : ped.max_health());
    const uint32_t weapon = cfg.weapon_in_hand ? st.weapon : 0u;
    ensure_saved_weapon(i, ped.handle(), weapon); // with 0 it only makes sure weapons can be selected
    g.rearm_weapon = (weapon != 0u && weapon != 0x5595784Fu);
    g.rearm_left = g.rearm_weapon ? 3.0 : 0.0;
    const vise::game::World world(i);
    if (cfg.waypoint && (st.flags & kHasWaypoint) && !world.is_waypoint_active()) // the game drops it when it spawns the player
        (void)vise::game::Map(i).set_new_waypoint_at_coord(st.wx, st.wy, st.wz);
    // Past midnight since the save: the same hour now would be a day later, so the clock stays.
    const auto now = world.clock_time();
    const bool same_day = now.hours * 60 + now.minutes + 720 >= st.clock_h * 60 + st.clock_m;
    if (cfg.time && same_day && st.clock_h >= 0 && st.clock_h < 24 && st.clock_m >= 0 && st.clock_m < 60)
        world.set_clock_time(st.clock_h, st.clock_m, st.clock_s >= 0 && st.clock_s < 60 ? st.clock_s : 0);
    if (cfg.weather && (st.flags & kHasWeather) && st.weather_next != 0)
        world.set_curr_weather_state(st.weather_prev, st.weather_next, st.weather_blend, false);
}

// Lets go of what hold_tick froze.
void release_hold()
{
    if (!g.held)
        return;
    g.held = false;
    const auto i = inv();
    const auto ped = vise::game::Player::local(i).ped();
    if (ped.valid() && ped.exists())
        ped.freeze_entity_position(false);
    const vise::game::Vehicle veh(i, g.veh);
    if (veh.valid() && veh.exists())
        veh.freeze_entity_position(false);
}

// The player's own vehicles carry ids from the game's item catalogue; the ids of the others are made up as
// the player takes them. Only asked when the two vehicle switches differ.
bool personal_vehicle(uint32_t veh_id)
{
    return veh_id != 0u && inv().call<bool>(N::ITEMDATABASE::_ITEMDATABASE_IS_KEY_VALID, veh_id, int32_t{0});
}

// Who puts the saved vehicle back: nobody (its switch is off), the game, or the mod by making a new one.
enum class Source { none, game, mod };

Source vehicle_source(const State& st)
{
    if (!(st.flags & kHasVehicle) || st.veh_model == 0)
        return Source::none;
    if (cfg.personal_vehicles) // the game brings back what it was told to keep
        return Source::game;
    return cfg.stolen_vehicles && !personal_vehicle(st.veh_id) ? Source::mod : Source::none;
}

// Whether the player is to be put into the vehicle. A save made in flight always seats: there is nowhere
// else to stand.
bool partner_was_driver()
{
    constexpr uint32_t kBoth = kPartnerAlong | kPartnerInVehicle;
    return g_part_valid && (g_part_pending.flags & kBoth) == kBoth && g_part_pending.seat == -1;
}

// The driver's seat is kept for them: they are being brought back.
bool partner_drives()
{
    return cfg.partner && partner_was_driver() && !(g.pending.flags & kAirborne) && g_pr.ph != PartnerPhase::done;
}

// The game moves a passenger without a driver over to the wheel. Not while the partner is on the way there.
void lock_seat(bool on)
{
    if (on == g.seat_locked)
        return;
    const auto i = inv();
    if (on) {
        const auto ped = vise::game::Player::local(i).ped();
        if (!ped.valid() || !ped.exists() || ped.get_config_flag(kStaysInSeat)) // set by a script: its business
            return;
        g.seat_locked_ped = ped.handle();
    }
    const vise::game::Ped ped(i, g.seat_locked_ped);
    if (ped.valid() && ped.exists())
        (void)ped.set_config_flag(kStaysInSeat, on);
    g.seat_locked = on;
}

bool seat_player(const State& st)
{
    return (st.flags & kInVehicle) != 0u && (cfg.sit_in_vehicle || (st.flags & kAirborne) != 0u);
}

// One attempt to put the player into the vehicle; restore_tick checks the result and calls again. Returns the seat asked for.
// Before 1.2.1 the seat came from GET_LAST_PED_IN_VEHICLE_SEAT, which the game fills when somebody gets out: a driver was
// often saved as passenger 0. The game ignores a warp to a seat the vehicle does not have (a kayak has only one).
int32_t warp_player(const vise::game::Vehicle& veh, const State& st)
{
    const auto i = inv();
    const int32_t passengers = i.call<int32_t>(N::VEHICLE::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS, veh.handle());
    const bool unsure = st.seat == 0 && !(st.flags & kSeatExact);
    const bool pilot = (st.flags & kAirborne) != 0u && partner_was_driver(); // nobody else can fly it at once
    const bool use_driver = (pilot || ((unsure || st.seat >= passengers || g.seat_tries >= 4) && !partner_drives())) &&
                            !driver_seat_taken(veh);
    const int32_t seat = use_driver ? -1 : st.seat;
    const auto ped = vise::game::Player::local(i).ped().handle();
    if (seat != -1 && partner_drives())
        lock_seat(true);
    if (g.seat_tries++ % 2 == 0)
        (void)veh.warp_ped_into(ped, seat);
    else
        (void)i.invoke_void(N::PED::SET_PED_INTO_VEHICLE, ped, veh.handle(), seat);
    if (st.flags & kEngineOn)
        veh.set_engine_on(true);
    if (st.flags & kAirborne) { // it must fly on from the first moment
        if (i.call<bool>(N::VEHICLE::IS_THIS_MODEL_A_HELI, st.veh_model))
            (void)i.invoke_void(N::VEHICLE::SET_HELI_BLADES_FULL_SPEED, veh.handle());
        veh.set_velocity(Vec3{st.vel_x, st.vel_y, st.vel_z});
    }
    return seat;
}

// A passenger without a driver would sit there for good: moves over. After a save made with somebody else at the wheel
// who is not back.
void take_the_wheel()
{
    if (!(g.pending.flags & kInVehicle) || !g.veh.valid())
        return;
    const auto i = inv();
    const auto player = vise::game::Player::local(i);
    const auto veh = player.current_vehicle(false);
    if (!veh.valid() || !(veh.handle() == g.veh) || driver_seat_taken(veh))
        return;
    const auto seat = seat_of(veh, player.ped().handle());
    if (!seat || *seat == -1)
        return;
    (void)i.invoke_void(N::PED::SET_PED_INTO_VEHICLE, player.ped().handle(), veh.handle(), int32_t{-1});
    logf(VISE_LOG_INFO, "load where saved: nobody at the wheel; player moved over from seat %d", *seat);
}

// To the saved place, facing the same way.
void to_saved_place(const vise::game::Vehicle& veh, const State& st)
{
    const bool ground = stands_on_ground(st.veh_model);
    (void)veh.set_coords_and_heading(Vec3{st.vx, st.vy, ground ? st.vz + 0.3f : st.vz}, st.vheading);
    if (ground)
        veh.set_on_ground_properly();
    else if (st.version >= 2u)
        veh.set_rotation_rad(Vec3{st.rx, st.ry, st.rz});
}

// `created`: by this mod. A vehicle the game brought back itself is complete unless the player sat in it.
// Returns whether the vehicle was moved.
bool finish_vehicle(NativeHandle h, const State& st, float dist, bool created)
{
    const auto i = inv();
    const vise::game::Vehicle veh(i, h);
    const bool inside = (st.flags & kInVehicle) != 0u;
    const VehRec r = main_record(st);
    if (parts_find(r.id))
        calm_vehicle(veh, r);
    // A vehicle the game brought back is complete, but it may have parked it somewhere other than where it stood
    // when saved (its spot at home, or a place near the player): then it goes back to the saved place.
    if (!inside && ((!created && dist <= 1.0f) || vise::game::Player::local(i).current_vehicle(true).handle() == h))
        return false; // in its place, or the player has already got in
    release_hold();
    const bool air = (st.flags & kAirborne) != 0u;
    const bool move = air || created || dist > 1.0f;
    if (move && !created && !air) // for a new one the place was cleared before it was made
        clear_spot(st.veh_model, Vec3{st.vx, st.vy, st.vz});
    if (move)
        to_saved_place(veh, st);
    land_vehicle(veh, r);
    if (!inside)
        return move;
    if (!seat_player(st)) {
        // The player is where the seat was: step aside, to the left of the vehicle.
        const auto ped = vise::game::Player::local(i).ped();
        constexpr float kAside = 2.5f;
        (void)ped.set_coords_and_heading(Vec3{st.vx - kAside * std::cos(st.vheading), st.vy - kAside * std::sin(st.vheading), st.pz},
                                         st.heading);
        return move;
    }
    g.seat_tries = 0;
    g.seat_seen = false;
    (void)warp_player(veh, st);
    return move;
}

// restore_vehicle_damage=0: repairs what the game brings back from the save, each vehicle once, so that
// damage taken afterwards stays.
void repair_tick()
{
    if (cfg.vehicle_damage)
        return;
    if (const uint32_t epoch = g_load_epoch.load(); epoch != g.repair_epoch) { // another load
        g.repair_epoch = epoch;
        g.repair_cursor = g_stamp_mark.load();
        g.repaired_count = 0;
        g.repair_armed = false;
    }
    const uint32_t head = g_stamp_head.load();
    if (!g.repair_armed || g.repair_cursor == head)
        return;
    if (head - g.repair_cursor > kStampCap)
        g.repair_cursor = head - kStampCap;
    const auto i = inv();
    const auto player = vise::game::Player::local(i);
    for (; g.repair_cursor != head; ++g.repair_cursor) {
        const Stamped& e = g_stamp[g.repair_cursor % kStampCap];
        bool seen = false;
        for (uint32_t k = 0; k < g.repaired_count && !seen; ++k)
            seen = g.repaired[k] == e.id;
        if (seen || g.repaired_count >= 64u)
            continue;
        g.repaired[g.repaired_count++] = e.id;
        NativeHandle h{};
        h.lo = e.lo;
        h.hi = e.hi;
        const vise::game::Vehicle veh(i, h);
        // One the player is getting into did not come from the save: they have just taken it.
        if (!veh.valid() || !veh.exists() || player.current_vehicle(true).handle() == h)
            continue;
        (void)veh.repair();
        logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X repaired (restore_vehicle_damage=0)", e.id);
    }
}

// Saved in the air or on the water: until the vehicle is there to sit in, the player must not fall or swim
// off, nor the aircraft drop. Frozen only while the restore runs; every way out of it lets go.
void hold_tick(double dt)
{
    const State& st = g.pending;
    if (g.phase == Phase::idle || g.phase == Phase::done || g.phase == Phase::seat) { // a frozen player could not be seated
        release_hold();
        return;
    }
    if (!seat_player(st) || !(st.flags & (kAirborne | kOnWater)) || !s.enabled.load() || !s.armed_ms.load() ||
        s.blocked.load() == s.blocked_at_arm.load() || vehicle_source(st) == Source::none)
        return;
    const auto i = inv();
    const auto ped = vise::game::Player::local(i).ped();
    if (!ped.valid() || !ped.exists())
        return;
    const Vec3 p = ped.coords();
    const float dx = p.x - st.px, dy = p.y - st.py;
    if (dx * dx + dy * dy > place_slack(st) * place_slack(st))
        return; // not placed yet
    ped.freeze_entity_position(true);
    g.held = true;
    if (!(st.flags & kAirborne))
        return;
    g.hold_search_left -= dt;
    if (!g.veh.valid() && g.hold_search_left <= 0.0) {
        g.hold_search_left = 0.25;
        g.veh = find_vehicle(st);
        if (g.veh.valid())
            (void)vise::game::Vehicle(i, g.veh).set_coords_and_heading(Vec3{st.vx, st.vy, st.vz}, st.vheading);
    }
    const vise::game::Vehicle veh(i, g.veh);
    if (veh.valid() && veh.exists())
        veh.freeze_entity_position(true);
}

void restore_tick(double dt)
{
    if (g.phase == Phase::idle || g.phase == Phase::done)
        return;
    const auto i = inv();
    const State& st = g.pending;
    g.timer += dt;
    switch (g.phase) {
    case Phase::wait_ready: {
        if (g.timer > 120.0) {
            g.phase = Phase::done;
            return;
        }
        if (s.loading.load() == 1 || call_bool(N::CAMERA::IS_SCREEN_FADED_OUT))
            return;
        const auto ped = vise::game::Player::local(i).ped();
        if (!ped.valid() || !ped.exists())
            return;
        // Only for a load this mod placed: exact load on, the in-place spawn happened.
        const bool placed = s.enabled.load() && s.armed_ms.load() != 0 && s.blocked.load() != g.seen_blocked;
        g.seen_blocked = s.blocked.load();
        if (!placed) {
            {
                const auto pc = ped.coords();
                logf(VISE_LOG_INFO,
                     "load where saved: not placed: enabled=%d armed=%d blocked=%u (seen %u) | game respawn point (%.1f, %.1f, %.1f) | "
                     "mod blob position (%.1f, %.1f, %.1f) | player now at (%.1f, %.1f, %.1f)",
                     s.enabled.load() ? 1 : 0, s.armed_ms.load() != 0 ? 1 : 0, s.blocked.load(), g.seen_blocked,
                     s.sx.load(), s.sy.load(), s.sz.load(), st.px, st.py, st.pz, pc.x, pc.y, pc.z);
            }
            logf(VISE_LOG_INFO, "load where saved: this load was the game's own (exact load off, a mission "
                                "checkpoint or a home bed); state left as the game set it");
            g.phase = Phase::done;
            return;
        }
        const float dx = st.px - s.sx, dy = st.py - s.sy;
        if (dx * dx + dy * dy > place_slack(st) * place_slack(st)) {
            logf(VISE_LOG_WARN, "load where saved: the mod state is from another save (%.0f m off); ignored",
                 std::sqrt(dx * dx + dy * dy));
            g.phase = Phase::done;
            return;
        }
        if (st.character != vise::game::Protagonist(i).get_character_hash()) {
            logf(VISE_LOG_INFO, "load where saved: the mod state is for the other character; ignored");
            g.phase = Phase::done;
            return;
        }
        if (mission_active()) {
            logf(VISE_LOG_INFO, "load where saved: a mission is running; state left to the mission");
            g.phase = Phase::done;
            return;
        }
        g.repair_armed = true; // this load is the mod's
        cover_on();
        g.phase = Phase::settle;
        g.timer = 0.0;
        return;
    }
    case Phase::settle:
        if (g.timer < 1.0)
            return;
        if (!g.held) {
            // Safety net: the game must have kept the player where the save was made. If it put them
            // elsewhere anyway (e.g. its own home spawn), move them to the exact saved spot.
            const auto ped = vise::game::Player::local(i).ped();
            if (ped.valid() && ped.exists()) {
                const auto pc = ped.coords();
                const float ex = pc.x - st.px, ey = pc.y - st.py;
                if (ex * ex + ey * ey > 5.0f * 5.0f) {
                    logf(VISE_LOG_WARN,
                         "load where saved: player was at (%.1f, %.1f, %.1f), %.0f m from the saved spot; moving back",
                         pc.x, pc.y, pc.z, std::sqrt(ex * ex + ey * ey));
                    (void)ped.set_coords_and_heading(Vec3{st.px, st.py, st.pz}, st.heading);
                }
            }
        }
        restore_ped(st);
        extras_start();
        partner_start();
        g_load_ours = true;
        details_start();
        bags_start();
        logf(VISE_LOG_INFO, "load where saved: restored the saved state (health %d, boosts %u, weapon 0x%08X, time %02d:%02d)",
             st.health, st.boosts, st.weapon, st.clock_h, st.clock_m);
        if (st.flags & kHasVehicle)
            logf(VISE_LOG_INFO, "load where saved: saved vehicle id 0x%08X (%s), player %s", st.veh_id,
                 personal_vehicle(st.veh_id) ? "your own" : "not your own", (st.flags & kInVehicle) ? "in it" : "near it");
        if (vehicle_source(st) == Source::none) {
            g.phase = Phase::done;
            return;
        }
        g.phase = Phase::vehicle_wait;
        g.timer = 0.0;
        g.search_left = 0.0;
        return;
    case Phase::vehicle_wait: {
        // The game's vehicle script brings the saved vehicle back itself, with its own inventory, paint and
        // tuning. Wait for it; make a new one only when the game does not keep that vehicle.
        g.search_left -= dt;
        if (g.search_left > 0.0)
            return;
        g.search_left = 0.25;
        // With personal vehicles off the game drops a stolen one, so there is no id to look for.
        const bool from_game = vehicle_source(st) == Source::game;
        State wanted = st;
        if (!from_game)
            wanted.veh_id = 0;
        float d = 0.0f;
        if (const auto h = find_vehicle(wanted, &d); h.valid()) {
            g.veh = h;
            const bool moved = finish_vehicle(h, st, d, !from_game);
            logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X is back, %.1f m from its saved place%s", st.veh_id, d,
                 moved ? " (moved there)" : "");
            g.phase = seat_player(st) ? Phase::seat : Phase::done;
            g.timer = 0.0;
            return;
        }
        if (g.timer < (wanted.veh_id ? 8.0 : 2.0))
            return;
        // A new one is made only for what the settings keep: a stolen vehicle when stolen ones are on.
        if (from_game && (!cfg.stolen_vehicles || (st.veh_id && !(st.flags & kInVehicle) && personal_vehicle(st.veh_id)))) {
            logf(cfg.stolen_vehicles ? VISE_LOG_WARN : VISE_LOG_INFO,
                 "load where saved: the game did not bring vehicle 0x%08X back%s", st.veh_id,
                 cfg.stolen_vehicles ? "" : " (keep_stolen_vehicles=0 drops the ones that are not yours)");
            g.phase = Phase::done;
            return;
        }
        (void)i.invoke_void(N::STREAMING::REQUEST_MODEL, st.veh_model);
        g.phase = Phase::vehicle_model;
        g.timer = 0.0;
        return;
    }
    case Phase::vehicle_model: {
        if (i.call<bool>(N::STREAMING::HAS_MODEL_LOADED, st.veh_model)) {
            if (!(st.flags & kAirborne))
                clear_spot(st.veh_model, Vec3{st.vx, st.vy, st.vz});
            g.phase = Phase::vehicle_create;
            g.timer = 0.0;
        } else if (g.timer > 10.0) {
            logf(VISE_LOG_WARN, "load where saved: the vehicle model did not load; no vehicle");
            (void)i.invoke_void(N::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED, st.veh_model);
            g.phase = Phase::done;
        }
        return;
    }
    case Phase::vehicle_create: {
        const Vec3 at{st.vx, st.vy, stands_on_ground(st.veh_model) ? st.vz + 0.5f : st.vz};
        const auto r = i.try_call<int32_t>(kCreateVehicle, st.veh_model, at, st.vheading);
        if (!r.has_value() || *r < 0 || g.timer > 5.0) {
            logf(VISE_LOG_WARN, "load where saved: the game did not take the vehicle request; no vehicle");
            (void)i.invoke_void(N::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED, st.veh_model);
            g.phase = Phase::done;
        } else if (*r == 1) {
            g.phase = Phase::vehicle_find;
            g.timer = 0.0;
        }
        return; // 0: the queue is busy, ask again next tick
    }
    case Phase::vehicle_find: {
        State made = st;
        made.veh_id = 0; // the new one has no id
        float d = 0.0f;
        if (const auto h = find_vehicle(made, &d); h.valid()) {
            g.veh = h;
            (void)finish_vehicle(h, st, d, true);
            (void)i.invoke_void(N::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED, st.veh_model);
            known_made(h, st.veh_id, st.veh_model, st.vx, st.vy);
            logf(VISE_LOG_INFO, "load where saved: made a new vehicle in place of the saved one");
            g.phase = seat_player(st) ? Phase::seat : Phase::done;
            g.timer = 0.0;
        } else if (g.timer > 5.0) {
            logf(VISE_LOG_WARN, "load where saved: the vehicle did not appear");
            (void)i.invoke_void(N::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED, st.veh_model);
            g.phase = Phase::done;
        }
        return;
    }
    case Phase::seat: {
        // The warp can be lost right after the vehicle was moved or the player let go: check, and ask again.
        const bool air = (st.flags & kAirborne) != 0u;
        if (g.timer < (air ? 0.2 : 0.5)) // in the air there is no time to lose
            return;
        g.timer = 0.0;
        const vise::game::Vehicle veh(i, g.veh);
        const auto ped = vise::game::Player::local(i).ped();
        if (!veh.valid() || !veh.exists() || !ped.valid() || !ped.exists()) {
            logf(VISE_LOG_WARN, "load where saved: the vehicle was gone before the player was in it");
            g.phase = Phase::done;
            return;
        }
        if (const auto seat = seat_of(veh, ped.handle())) {
            if (g.seat_seen) { // twice in a row: the game has not thrown the player out
                logf(VISE_LOG_INFO, "load where saved: player in vehicle 0x%08X, seat %d (saved %d, attempt %d)", st.veh_id, *seat,
                     st.seat, g.seat_tries);
                g.phase = Phase::done;
                if (!partner_drives())
                    take_the_wheel();
            }
            g.seat_seen = true;
            return;
        }
        g.seat_seen = false;
        if (g.seat_tries >= kMaxSeatTries) {
            logf(VISE_LOG_WARN, "load where saved: player did not get into vehicle 0x%08X (saved seat %d, %d attempts)", st.veh_id,
                 st.seat, g.seat_tries);
            g.phase = Phase::done;
            return;
        }
        if (air) // it has been falling without a pilot
            to_saved_place(veh, st);
        const int32_t asked = warp_player(veh, st);
        logf(VISE_LOG_INFO, "load where saved: player not in vehicle 0x%08X yet, attempt %d (seat %d)", st.veh_id, g.seat_tries, asked);
        return;
    }
    default:
        return;
    }
}

// ---------------------------------------------------------------------------------------------
// A save made indoors: the doors that lead out are unlocked until the player has left
//
// After a load on the spot the exit of a shop can be locked with the player inside. Door flags live in layers;
// _REQUEST_SET_DOOR_FLAGS (door, layer, mask, value, clear) writes to one of two that belong to scripts. Bit 0 is
// the lock. The request the game's scripts make themselves comes first, the stronger layer only if that one
// did not help.

using EntityFromHandle = void*(const NativeHandle*);
using DoorKey = void(void*, uint64_t*);
EntityFromHandle* g_entity_from_handle = nullptr;
DoorKey* g_door_key = nullptr;

constexpr float kDoorRadius = 25.0f;
constexpr uint32_t kMaxDoors = 24;
constexpr int32_t kDoorLocked = 1, kDoorScriptUnlock = 0x01000001;
constexpr uint64_t kSetDoorFlags = N::OBJECT::_REQUEST_SET_DOOR_FLAGS;     // u64,b,i32,i32,i32->
constexpr uint64_t kClearDoorFlags = N::OBJECT::_CLEAR_DOOR_FLAGS_REQUEST; // u64,b->

// Where a door leads, the best way out last.
enum class DoorSide : uint8_t { inner, other_interior, street };
enum class DoorAsk : uint8_t { none, normal, strong };

struct Door {
    uint64_t id;
    uint64_t asked_ms;
    DoorSide side;
    DoorAsk ask;
    bool nearby;   // found by the last search
    bool opened; // seen unlocked after a request
    bool normal_helped; // the normal request did it: the lock was not in the strong layer
    bool failed; // reported as still locked
};
enum class DoorPhase { off, wait, inside };
struct Doors {
    DoorPhase ph = DoorPhase::off;
    uint32_t epoch = 0; // of the last load looked at
    double t = 0.0, next = 0.0, search_left = 0.0;
    int32_t interior = 0;
    int outside = 0; // checks in a row with the player outdoors
    Vec3 at{};       // where the last search was made
    Door door[kMaxDoors]{};
    uint32_t count = 0;
    uint32_t said = UINT32_MAX; // what the log was told last
};
Doors g_doors;

bool bind_door_functions()
{
    if (!g_image || std::memcmp(reinterpret_cast<const void*>(g_image + kEntityFromHandleRva), kEntityFromHandleStart,
                                sizeof kEntityFromHandleStart) != 0 ||
        std::memcmp(reinterpret_cast<const void*>(g_image + kDoorKeyRva), kDoorKeyStart, sizeof kDoorKeyStart) != 0)
        return false;
    g_entity_from_handle = reinterpret_cast<EntityFromHandle*>(g_image + kEntityFromHandleRva);
    g_door_key = reinterpret_cast<DoorKey*>(g_image + kDoorKeyRva);
    return true;
}

// The id of the door `h` is, 0 when it is none.
uint64_t door_id(NativeHandle h)
{
    const auto i = inv();
    if (!i.call<bool>(N::OBJECT::_IS_PROP_A_DOOR, h))
        return 0;
    alignas(16) const NativeHandle handle = h;
    void* const entity = g_entity_from_handle(&handle);
    if (!entity)
        return 0;
    alignas(16) uint64_t key[2]{};
    g_door_key(entity, key);
    return key[0] ? i.call<uint64_t>(N::OBJECT::_GET_DOOR_FROM_ENTITY, h) : 0u;
}

// Lets go of every door. `lock_again`: a lock only the strong layer could open goes back to what it was; for that
// the player must be outdoors.
void doors_release(bool lock_again)
{
    const auto i = inv();
    for (uint32_t k = 0; k < g_doors.count; ++k) {
        const Door& d = g_doors.door[k];
        if (d.ask == DoorAsk::none)
            continue;
        (void)i.invoke_void(kClearDoorFlags, d.id, false);
        if (d.ask != DoorAsk::strong)
            continue;
        if (lock_again && !d.normal_helped)
            (void)i.invoke_void(kSetDoorFlags, d.id, true, kDoorLocked, kDoorLocked, int32_t{0});
        else
            (void)i.invoke_void(kClearDoorFlags, d.id, true);
    }
    g_doors.count = 0;
}

void doors_end(bool lock_again, const char* reason)
{
    if (g_doors.ph == DoorPhase::inside)
        logf(VISE_LOG_INFO, "load where saved: doors: done (%s)", reason);
    doors_release(lock_again);
    g_doors.ph = DoorPhase::off;
}

// Finds the doors around the player that belong to the interior they are in.
void doors_search(const Vec3& me)
{
    const auto i = inv();
    // Doors already asked for stay listed, near or not: their requests are to be taken back.
    uint32_t kept = 0;
    for (uint32_t k = 0; k < g_doors.count; ++k)
        if (g_doors.door[k].ask != DoorAsk::none) {
            g_doors.door[kept] = g_doors.door[k];
            g_doors.door[kept++].nearby = false;
        }
    g_doors.count = kept;
    const auto set = i.try_call<uint64_t>(kCreateItemset, true);
    if (!set.has_value() || *set == 0)
        return;
    const int32_t n = i.call<int32_t>(kEntitiesNearPoint, me, kDoorRadius, *set, kEntityTypeObject);
    const int32_t size = n > 0 ? i.call<int32_t>(kItemsetSize, *set) : 0;
    for (int32_t k = 0; k < size && k < kMaxScanItems; ++k) {
        const NativeHandle h = i.call<NativeHandle>(kObjectFromItem, i.call<uint64_t>(kItemsetItem, k, *set));
        if (!h.valid())
            continue;
        const uint64_t id = door_id(h);
        if (id == 0u)
            continue;
        const vise::game::Entity e(i, h);
        const Vec3 p = e.coords();
        const float a = e.heading_rad();
        constexpr float kStep = 1.2f;
        const float sx = -std::sin(a) * kStep, sy = std::cos(a) * kStep;
        const int32_t front = i.call<int32_t>(N::INTERIOR::GET_INTERIOR_AT_COORDS, Vec3{p.x + sx, p.y + sy, p.z + 0.5f});
        const int32_t back = i.call<int32_t>(N::INTERIOR::GET_INTERIOR_AT_COORDS, Vec3{p.x - sx, p.y - sy, p.z + 0.5f});
        if (front != g_doors.interior && back != g_doors.interior)
            continue; // a door of some other place
        const int32_t beyond = front == g_doors.interior ? back : front;
        const DoorSide side = beyond == 0                    ? DoorSide::street
                              : beyond == g_doors.interior ? DoorSide::inner
                                                             : DoorSide::other_interior;
        uint32_t at = 0;
        while (at < g_doors.count && g_doors.door[at].id != id)
            ++at;
        if (at == kMaxDoors)
            continue;
        if (at == g_doors.count) {
            g_doors.door[at] = Door{};
            g_doors.door[at].id = id;
            ++g_doors.count;
        }
        g_doors.door[at].side = side;
        g_doors.door[at].nearby = true;
    }
    (void)i.invoke_void(kDestroyItemset, *set);
}

void doors_unlock()
{
    const auto i = inv();
    DoorSide best = DoorSide::inner;
    for (uint32_t k = 0; k < g_doors.count; ++k)
        if (g_doors.door[k].nearby && g_doors.door[k].side > best)
            best = g_doors.door[k].side;
    uint32_t exits = 0, locked = 0, nearby = 0;
    const uint64_t now = now_ms();
    for (uint32_t k = 0; k < g_doors.count; ++k) {
        Door& d = g_doors.door[k];
        nearby += d.nearby ? 1u : 0u;
        if (!d.nearby || d.side != best)
            continue;
        ++exits;
        const auto id = static_cast<unsigned long long>(d.id);
        if (!i.call<bool>(N::OBJECT::_IS_LOCKED_DOOR, d.id)) {
            if (d.ask != DoorAsk::none && !d.opened)
                logf(VISE_LOG_INFO, "load where saved: doors: 0x%016llX unlocked%s", id,
                     d.ask == DoorAsk::strong ? " (strong request)" : "");
            d.opened = d.ask != DoorAsk::none;
            d.normal_helped |= d.ask == DoorAsk::normal;
            continue;
        }
        ++locked;
        if (d.ask == DoorAsk::none) {
            (void)i.invoke_void(kSetDoorFlags, d.id, false, kDoorScriptUnlock, int32_t{0}, int32_t{0});
            d.ask = DoorAsk::normal;
            d.asked_ms = now;
        } else if (now - d.asked_ms >= 2000u) { // did not help, or something has locked it again
            if (d.ask == DoorAsk::strong && !d.failed && !d.opened) {
                d.failed = true;
                logf(VISE_LOG_WARN, "load where saved: doors: 0x%016llX stays locked", id);
            }
            (void)i.invoke_void(kSetDoorFlags, d.id, true, kDoorLocked, int32_t{0}, int32_t{0});
            d.ask = DoorAsk::strong;
            d.asked_ms = now;
        }
    }
    if (const uint32_t say = nearby << 16 | exits << 8 | locked; say != g_doors.said) {
        g_doors.said = say;
        static const char* const where[] = {"inside only, no way out recognised", "to another interior", "to the street"};
        logf(VISE_LOG_INFO, "load where saved: doors: interior %d, %u door(s) near, %u exit(s) (%s), %u locked", g_doors.interior,
             nearby, exits, where[static_cast<int>(best)], locked);
    }
}

void doors_tick(double dt)
{
    if (!g_door_key)
        return;
    const bool loading = s.loading.load() != 0;
    const uint32_t epoch = g_load_epoch.load();
    if (loading || (g_doors.ph == DoorPhase::off && epoch != g_doors.epoch)) {
        g_doors.ph = DoorPhase::wait;
        g_doors.t = g_doors.next = 0.0;
    }
    if (loading || g_doors.ph == DoorPhase::off)
        return;
    g_doors.next -= dt;
    g_doors.t += dt;
    if (g_doors.next > 0.0)
        return;
    const auto i = inv();
    if (g_doors.ph == DoorPhase::wait) {
        g_doors.next = 0.25;
        if (call_bool(N::CAMERA::IS_SCREEN_FADED_OUT)) {
            g_doors.t = 0.0;
            return;
        }
        doors_release(false); // what was asked for in the world before this load
        if (g_doors.t < 1.5)
            return;
        // Only after a load this mod placed. Out of doors there is nothing to do, but the interior may come late.
        const bool placed = epoch != g_doors.epoch && s.enabled.load() && s.armed_ms.load() != 0 &&
                            s.blocked.load() != s.blocked_at_arm.load();
        const auto ped = vise::game::Player::local(i).ped();
        const int32_t interior =
            placed && ped.valid() && ped.exists() ? i.call<int32_t>(N::INTERIOR::GET_INTERIOR_FROM_ENTITY, ped.handle()) : 0;
        if (interior != 0 && !mission_active()) {
            g_doors = Doors{};
            g_doors.ph = DoorPhase::inside;
            g_doors.epoch = epoch;
            g_doors.interior = interior;
        } else if (interior != 0 || g_doors.t > 11.5) {
            g_doors.epoch = epoch;
            g_doors.ph = DoorPhase::off;
        }
        return;
    }
    g_doors.next = 1.0;
    g_doors.search_left -= 1.0;
    const auto ped = vise::game::Player::local(i).ped();
    if (!ped.valid() || !ped.exists())
        return;
    if (!s.enabled.load()) {
        doors_end(false, "exact load off");
        return;
    }
    if (i.call<bool>(N::PED::IS_PED_DEAD_OR_DYING, ped.handle(), true)) {
        doors_end(false, "the player died");
        return;
    }
    if (mission_active()) {
        doors_end(false, "a mission began");
        return;
    }
    const int32_t interior = i.call<int32_t>(N::INTERIOR::GET_INTERIOR_FROM_ENTITY, ped.handle());
    if (interior == 0) {
        if (++g_doors.outside >= 3)
            doors_end(true, "the player is out");
        return;
    }
    g_doors.outside = 0;
    const Vec3 me = ped.coords();
    const float dx = me.x - g_doors.at.x, dy = me.y - g_doors.at.y;
    if (g_doors.search_left <= 0.0 || interior != g_doors.interior || dx * dx + dy * dy > 4.0f * 4.0f) {
        g_doors.interior = interior;
        g_doors.search_left = 5.0;
        g_doors.at = me;
        doors_search(me);
    }
    doors_unlock();
}

// ---------------------------------------------------------------------------------------------
// The other story character comes back

void partner_start()
{
    if (!g_part_valid)
        return;
    g_pr = PartnerRestore{};
    g_pr.ph = PartnerPhase::wait;
    if (!cfg.partner_state)
        return;
    uint32_t keep = 0;
    for (int b = 0; b < 3; ++b)
        keep |= cfg.boost[b] ? 1u << b : 0u;
    CharBoosts& theirs = g_char_boosts[char_index(g_part_pending.character)];
    theirs = CharBoosts{};
    theirs.on = theirs.own = g_part_pending.boosts & keep; // switched on when the player switches to them
}

void partner_phase(PartnerPhase ph)
{
    g_pr.ph = ph;
    g_pr.t = 0.0;
}

// `metres` to the left of `heading`.
Vec3 beside(const Vec3& p, float heading, float metres)
{
    return Vec3{p.x - metres * std::cos(heading), p.y - metres * std::sin(heading), p.z};
}

// One attempt to put the partner into `seat`. The game ignores a ped sent to a seat that is taken, so a player who has
// moved over to the partner's place goes back to their own first. False: somebody else sits there.
bool send_partner_to_seat(const vise::game::Vehicle& veh, NativeHandle ped, int32_t seat)
{
    const auto i = inv();
    const auto in_seat = [&](int32_t n) { return i.call<NativeHandle>(N::VEHICLE::GET_PED_IN_VEHICLE_SEAT, veh.handle(), n); };
    const NativeHandle me = vise::game::Player::local(i).ped().handle();
    const int32_t mine = g.pending.seat;
    if (const NativeHandle there = in_seat(seat); there.valid() && !(there == ped)) {
        if (!(there == me) || mine == seat || mine < -1)
            return false;
        lock_seat(true);
        if (const NativeHandle in_mine = in_seat(mine); in_mine == ped) { // the two have changed places
            const Vec3 p = veh.coords();
            (void)i.invoke_void(N::TASK::CLEAR_PED_TASKS_IMMEDIATELY, ped, false, true);
            (void)vise::game::Ped(i, ped).set_coords_and_heading(beside(p, veh.heading_rad(), 2.5f), veh.heading_rad());
        } else if (in_mine.valid()) {
            return false;
        }
        (void)i.invoke_void(N::PED::SET_PED_INTO_VEHICLE, me, veh.handle(), mine);
        logf(VISE_LOG_INFO, "load where saved: player back from the partner's seat %d to seat %d", seat, mine);
    }
    (void)i.invoke_void(N::PED::SET_PED_INTO_VEHICLE, ped, veh.handle(), seat);
    return true;
}

void partner_tick(double dt)
{
    if (!partner_busy())
        return;
    g_pr.t += dt;
    g_pr.total += dt;
    if ((g_pr.next -= dt) > 0.0)
        return;
    g_pr.next = 0.25;
    const auto i = inv();
    const PartnerBlob& b = g_part_pending;
    const State& st = g.pending;
    const auto player = vise::game::Player::local(i);
    const auto me = player.ped();
    if (!me.valid() || !me.exists())
        return;
    const vise::game::Protagonist who(i);
    const char* const stop = !s.enabled.load()                              ? "exact load off"
                             : mission_active()                              ? "a mission began"
                             : who.get_character_hash() == b.character       ? "the player switched to them"
                             : i.call<bool>(N::PED::IS_PED_DEAD_OR_DYING, me.handle(), true) ? "the player died"
                                                                             : nullptr;
    if (stop) {
        g_join_wanted = false;
        lock_seat(false);
        g_pr.ph = PartnerPhase::done;
        logf(VISE_LOG_INFO, "load where saved: partner left to the game: %s", stop);
        return;
    }
    const NativeHandle character = who.query_perschar(b.character);
    const vise::game::Ped ped(i, who.get_perschar_ped(character));
    const bool here = ped.valid() && ped.exists();
    // Seated with the player, or afoot. On the water and in the air there is nowhere to stand.
    const bool afloat = (st.flags & kInVehicle) && (st.flags & (kAirborne | kOnWater));
    const auto veh = player.current_vehicle(false);
    const bool ride = (b.flags & kPartnerInVehicle) && veh.valid() && veh.handle() == g.veh && (g_pr.attempt == 0 || afloat);
    const int32_t seat = b.seat == -1 && (st.flags & kAirborne) ? st.seat : b.seat;
    const auto give_up = [&](const char* why) {
        g_join_wanted = false;
        logf(VISE_LOG_WARN, "load where saved: partner does not go along: %s", why);
        partner_phase(PartnerPhase::state);
        g_pr.attempt = 3;
    };

    switch (g_pr.ph) {
    case PartnerPhase::wait:
        // The vehicle first. A driver is not kept waiting until the player's seat is checked.
        if (main_restore_busy() && g_pr.total < 30.0 && !(partner_drives() && g.phase == Phase::seat && ride))
            return;
        if (!cfg.partner || !(b.flags & kPartnerAlong)) {
            partner_phase(PartnerPhase::state);
            return;
        }
        if (partner_along()) {
            logf(VISE_LOG_INFO, "load where saved: partner already goes along");
            partner_phase(PartnerPhase::settle);
            return;
        }
        // As the script checks before it lets them come: nobody with a better claim has them.
        if (character.valid() && i.call<bool>(N::PERSCHAR::_CAN_PERSCHAR_OWNERSHIP_BE_CLAIMED, character, kPartnerOwner))
            partner_phase(PartnerPhase::place);
        else if (g_pr.t > 45.0)
            give_up("the game needs them elsewhere");
        return;
    case PartnerPhase::place: {
        const Vec3 mine = me.coords();
        const float dx = b.x - mine.x, dy = b.y - mine.y;
        const bool own_place = g_pr.attempt == 0 && !(b.flags & (kPartnerBeside | kPartnerInVehicle)) && dx * dx + dy * dy < 25.0f * 25.0f;
        const float facing = me.heading_rad();
        const Vec3 at = own_place ? Vec3{b.x, b.y, b.z} : beside(mine, facing, veh.valid() ? 2.5f : 1.5f);
        if (!here) {
            if (g_pr.t > 20.0) {
                give_up("they did not appear");
                return;
            }
            (void)i.invoke_void(N::PERSCHAR::_SET_PERSCHAR_POSITION, character, at);
            (void)i.call<NativeHandle>(N::PERSCHAR::_FORCE_SPAWN_PERSCHAR, character);
            return;
        }
        if (ride) {
            g_pr.seat_tries = 0;
            partner_phase(PartnerPhase::seat);
            return;
        }
        if (afloat) {
            give_up("no seat for them and nowhere to stand");
            return;
        }
        (void)ped.set_coords_and_heading(at, own_place ? b.heading : facing);
        (void)i.invoke_void(N::TASK::CLEAR_PED_TASKS_IMMEDIATELY, ped.handle(), false, true);
        g_pr.offers = g_join_offers.load();
        g_pr.sent = g_join_sent.load();
        partner_phase(PartnerPhase::join);
        return;
    }
    case PartnerPhase::seat: {
        if (!here || !ride) {
            partner_phase(PartnerPhase::place);
            return;
        }
        if (const auto now = seat_of(veh, ped.handle()); now && *now == seat) {
            logf(VISE_LOG_INFO, "load where saved: partner in the vehicle, seat %d", seat);
            g_pr.offers = g_join_offers.load();
            g_pr.sent = g_join_sent.load();
            partner_phase(PartnerPhase::join);
            return;
        }
        if (g_pr.seat_tries++ >= 12 || !send_partner_to_seat(veh, ped.handle(), seat)) {
            logf(VISE_LOG_WARN, "load where saved: partner did not get into seat %d (%d attempt(s))", seat, g_pr.seat_tries);
            if (afloat)
                give_up("their seat is taken");
            else {
                g_pr.attempt = 1;
                partner_phase(PartnerPhase::place);
            }
            return;
        }
        return;
    }
    case PartnerPhase::join: {
        if (partner_along()) {
            g_join_wanted = false;
            logf(VISE_LOG_INFO, "load where saved: partner goes along again (attempt %d)", g_pr.attempt + 1);
            partner_phase(PartnerPhase::settle);
            return;
        }
        if (!here) {
            partner_phase(PartnerPhase::place);
            return;
        }
        const bool sent = g_join_sent.load() != g_pr.sent;
        if (g_queue_callback && !sent) {
            g_join_lo = ped.handle().lo;
            g_join_hi = ped.handle().hi;
            g_join_wanted = true;
        }
        if (g_pr.t < (sent ? 8.0 : 5.0))
            return;
        g_join_wanted = false;
        logf(VISE_LOG_INFO, "load where saved: partner did not join, attempt %d (prompt offered %u time(s), %s, %s, %s)", g_pr.attempt + 1,
             g_join_offers.load() - g_pr.offers, sent ? "answered" : "not answered", veh.valid() && seat_of(veh, ped.handle()) ? "seated" : "afoot",
             i.call<bool>(N::ENTITY::HAS_ENTITY_CLEAR_LOS_TO_ENTITY, me.handle(), ped.handle(), true, true) ? "in sight" : "out of sight");
        if (++g_pr.attempt < 3 && g_queue_callback)
            partner_phase(PartnerPhase::place);
        else
            give_up("they stand next to you, the game's own prompt takes them along");
        return;
    }
    case PartnerPhase::settle: {
        // Seated they stay; afoot although they rode along: into their seat.
        const auto now = veh.valid() && here ? seat_of(veh, ped.handle()) : std::nullopt;
        const bool rode = here && (b.flags & kPartnerInVehicle) && veh.valid() && veh.handle() == g.veh;
        if (!rode || (now && *now == seat)) {
            if (g_pr.t < 1.0)
                return;
            if (rode)
                logf(VISE_LOG_INFO, "load where saved: partner stays in seat %d, player in seat %d", seat,
                     seat_of(veh, me.handle()).value_or(-9));
            partner_phase(PartnerPhase::state);
            return;
        }
        if (g_pr.t > 5.0 || !send_partner_to_seat(veh, ped.handle(), seat)) {
            logf(VISE_LOG_WARN, "load where saved: partner did not get into seat %d after joining", seat);
            partner_phase(PartnerPhase::state);
        }
        return;
    }
    case PartnerPhase::state: {
        if (g_pr.t < 1.0)
            return;
        lock_seat(false);
        take_the_wheel(); // a driver who is not back
        const bool wanted = cfg.partner_state && (b.flags & kPartnerSeen);
        if (wanted && !here && g_pr.t < 20.0)
            return;
        g_pr.ph = PartnerPhase::done;
        if (!wanted || !here)
            return;
        for (int32_t z = 0; z < 6; ++z)
            if (cfg.armour && std::isfinite(b.armour[z]) && b.armour[z] > 0.0f &&
                b.armour[z] > i.call<float>(N::PED::_GET_PED_ARMOUR_ON_BODY_PART, ped.handle(), z))
                (void)ped.set_armour_zone(z, b.armour[z]);
        if (cfg.health && b.health > 0)
            (void)ped.set_health(std::min(b.health, ped.max_health()));
        if (cfg.outfit && b.head.count) { // looked at first, changed only if it differs
            g_partner_or = OutfitRestore{};
            g_partner_or.ph = OutPhase::verify;
            g_partner_or.t = 2.0;
        }
        logf(VISE_LOG_INFO, "load where saved: partner restored (health %d, boosts %u, %u outfit item(s))", b.health, b.boosts,
             b.head.count);
        return;
    }
    default:
        return;
    }
}

// ---------------------------------------------------------------------------------------------
// Camera, rounds in the weapon, roof, lights and doors

void details_start()
{
    const State& st = g.pending;
    g_details = Details{};
    g_details.camera = cfg.camera && (st.flags & kHasCamera) && std::isfinite(st.cam_heading) && std::isfinite(st.cam_pitch);
    g_details.clip = cfg.clip && cfg.weapon_in_hand && st.clip >= 0 && st.weapon != 0u && st.weapon != 0x5595784Fu;
    g_details.vehicle = cfg.vehicle_details && (st.flags & kHasVehicle) != 0u;
}

void vehicle_details(const vise::game::Vehicle& veh, const State& st)
{
    const auto i = inv();
    const NativeHandle h = veh.handle();
    if (st.roof <= 1u && roof_of(h) <= 1u && roof_of(h) != st.roof)
        (void)i.invoke_void(st.roof ? N::VEHICLE::LOWER_CONVERTIBLE_ROOF : N::VEHICLE::RAISE_CONVERTIBLE_ROOF, h, true);
    if (st.lights <= 2u && i.call<uint32_t>(N::VEHICLE::_GET_HEADLIGHT_STATE, h) != st.lights)
        (void)i.invoke_void(N::VEHICLE::_SET_HEADLIGHT_STATE_OF_VEHICLE, h, static_cast<int32_t>(st.lights), int32_t{0}, int32_t{0});
    const int32_t doors = (st.flags & kAirborne) || veh.speed() > 1.0f ? 0 : door_count(h);
    for (int32_t d = 0; d < doors; ++d)
        if (std::isfinite(st.door[d]) && st.door[d] > 0.15f && st.door[d] <= 1.0f &&
            !i.call<bool>(N::VEHICLE::IS_VEHICLE_DOOR_DAMAGED, h, d) &&
            i.call<float>(N::VEHICLE::GET_VEHICLE_DOOR_ANGLE_RATIO, h, d) < st.door[d] - 0.1f)
            (void)i.invoke_void(N::VEHICLE::SET_VEHICLE_DOOR_CONTROL, h, d, int32_t{0}, st.door[d]);
}

void details_tick(double dt)
{
    Details& d = g_details;
    if (!d.camera && !d.clip && !d.vehicle)
        return;
    const State& st = g.pending;
    d.t += dt;
    d.settled = main_restore_busy() ? 0.0 : d.settled + dt;
    if (!s.enabled.load() || d.t > 60.0 || mission_active()) {
        d = Details{};
        return;
    }
    const auto i = inv();
    const auto ped = vise::game::Player::local(i).ped();
    if (!ped.valid() || !ped.exists())
        return;
    // The camera turns with what the player sits in, so then it waits for the seat.
    if (d.camera && (seat_player(st) ? d.settled : d.t) > 0.15) {
        d.camera = false;
        (void)i.invoke_void(N::CAMERA::_CUT_GAMEPLAY_CAM_TO_RELATIVE_HEADING_AND_PITCH, st.cam_heading, st.cam_pitch);
    }
    if (d.clip && d.t > 0.5) {
        alignas(16) uint64_t guid[2]{};
        if (vise::game::Weapon(i).current_weapon(ped.handle()).value_or(0u) == st.weapon && held_weapon_guid(ped.handle(), &guid[0])) {
            d.clip = false;
            const int32_t most = i.call<int32_t>(N::WEAPON::GET_MAX_AMMO_IN_CLIP, ped.handle(), st.weapon);
            if (st.clip <= most && rounds_in_clip(ped.handle()) != st.clip)
                (void)i.invoke_void(N::WEAPON::SET_AMMO_IN_CLIP, ped.handle(), &guid[0], st.clip);
        } else if (d.t > 8.0) {
            d.clip = false; // another weapon by now
        }
    }
    if (d.vehicle && d.settled > 0.5) {
        d.vehicle = false;
        const vise::game::Vehicle veh(i, g.veh);
        if (veh.valid() && veh.exists())
            vehicle_details(veh, st);
    }
}

// ---------------------------------------------------------------------------------------------
// The screen stays black, and the player's hands off, until everything is in its place
//
// A fade request of the game has an owner; this one goes by the mod's own name and leaves the game's alone. It starts
// only after the game has shown the world, so nothing of the game's own load waits for it, and never lasts longer than
// kCoverMost.

constexpr uint32_t kCoverOwner = joaat("load_where_saved");
constexpr int32_t kFadeLayer = 21; // as every script passes it
constexpr double kCoverMost = 10.0;
constexpr const char* kCoveredControls[] = {
    "input_move_lr", "input_move_ud", "input_move_up_only", "input_move_down_only", "input_move_left_only", "input_move_right_only",
    "input_look_lr", "input_look_ud", "input_sprint", "input_jump", "input_duck", "input_enter", "input_veh_exit",
    "input_veh_accelerate", "input_veh_brake", "input_veh_move_lr", "input_veh_move_ud", "input_veh_handbrake", "input_veh_horn",
    "input_veh_attack", "input_veh_aim", "input_attack", "input_aim", "input_reload", "input_cover", "input_melee_attack_light",
    "input_melee_attack_heavy", "input_phone", "input_open_wheel_menu", "input_character_wheel", "input_select_weapon",
    "input_context", "input_context_y", "input_special_ability", "input_frontend_pause", "input_frontend_pause_alternate"};

struct Cover {
    bool on = false;
    double t = 0.0, ready = 0.0;
    uint32_t notice = 0;
};
Cover g_cover;

void cover_on()
{
    if (!cfg.cover || g_cover.on)
        return;
    g_cover = Cover{};
    g_cover.on = inv().invoke_void(N::CAMERA::_INITIATE_SCREEN_FADE_OUT, static_cast<int32_t>(kCoverOwner), int32_t{0}, int32_t{0},
                                   int32_t{0}, int32_t{0}, false, int32_t{0}, kFadeLayer);
    if (!g_cover.on || !g.ui_ok || !g.ui.notice_show)
        return;
    const bool russian = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN;
    const char* const text = russian ? "\xD0\x92\xD0\xBE\xD0\xB7\xD0\xB2\xD1\x80\xD0\xB0\xD1\x89\xD0\xB0\xD0\xB5\xD0\xBC "
                                       "\xD0\xB2\xD1\x81\xD0\xB5 \xD0\xBD\xD0\xB0 \xD1\x81\xD0\xB2\xD0\xBE\xD0\xB8 "
                                       "\xD0\xBC\xD0\xB5\xD1\x81\xD1\x82\xD0\xB0" // "Everything goes back to its place"
                                     : "Putting everything back";
    if (g.ui.notice_show(g.ui.ctx, VISE_GAMEUI_NOTICE_TIP, "", text, 0, static_cast<float>(kCoverMost), nullptr, 0, &g_cover.notice) != VISE_OK)
        g_cover.notice = 0;
}

void cover_off(int32_t ms)
{
    if (!g_cover.on)
        return;
    g_cover.on = false;
    (void)inv().invoke_void(N::CAMERA::_REVOKE_SCREEN_FADE_OUT, kCoverOwner, ms, kFadeLayer);
    if (g_cover.notice && g.ui_ok && g.ui.notice_cancel)
        (void)g.ui.notice_cancel(g.ui.ctx, g_cover.notice);
}

// ---------------------------------------------------------------------------------------------
// The vehicles of the list after the load: those far away, and stolen ones the game did not bring back

// A stolen vehicle the game has lost is made again, one at a time, when the player comes near its place.
struct VehicleMaker {
    enum class Step { idle, model, create, find } step = Step::idle;
    uint32_t id = 0;
    uint64_t model = 0;
    double t = 0.0;
};
VehicleMaker g_maker;
double g_known_next = 0.0;
constexpr double kKnownStep = 2.0;       // seconds between looks
constexpr uint8_t kWreckLooks = 3;
constexpr float kPlaceRadius = 250.0f;   // near enough for the vehicle to have to exist
constexpr uint64_t kVehicleStored = 0x9C2D28FB1F9C1F71ull; // i32 id, out[28 bytes] -> b: the game holds it somewhere (impound)
constexpr double kAbsentSaved = 20.0, kAbsentSeen = 8.0, kAbsentStolen = 6.0;

bool vehicle_stored(uint32_t id)
{
    alignas(16) uint64_t out[8]{};
    return inv().call<bool>(kVehicleStored, id, &out[0]);
}

void maker_stop()
{
    if (g_maker.model)
        (void)inv().invoke_void(N::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED, g_maker.model);
    g_maker = VehicleMaker{};
}

void maker_tick(double dt)
{
    if (g_maker.step == VehicleMaker::Step::idle)
        return;
    const auto i = inv();
    KnownVehicle* const v = known_find(g_maker.id);
    if (!v || v->h.valid()) { // gone from the list, or the game has made it after all
        maker_stop();
        return;
    }
    g_maker.t += dt;
    State like{};
    like.veh_model = v->r.model;
    like.vx = v->r.x;
    like.vy = v->r.y;
    like.vz = v->r.z;
    const auto lost = [&](const char* reason) {
        logf(VISE_LOG_WARN, "load where saved: stolen vehicle 0x%08X could not be made again: %s", g_maker.id, reason);
        known_remove(static_cast<uint32_t>(v - g_known));
        maker_stop();
    };
    switch (g_maker.step) {
    case VehicleMaker::Step::model:
        if (i.call<bool>(N::STREAMING::HAS_MODEL_LOADED, g_maker.model)) {
            // One like it may stand there already: the one made after an earlier load.
            if (const auto h = find_vehicle(like); h.valid() && vehicle_id(h) == 0u) {
                known_made(h, g_maker.id, 0u, 0.0f, 0.0f);
                maker_stop();
                return;
            }
            clear_spot(v->r.model, Vec3{v->r.x, v->r.y, v->r.z});
            g_maker.step = VehicleMaker::Step::create;
            g_maker.t = 0.0;
        } else if (g_maker.t > 10.0) {
            lost("its model did not load");
        }
        return;
    case VehicleMaker::Step::create: {
        const Vec3 at{v->r.x, v->r.y, stands_on_ground(v->r.model) ? v->r.z + 0.5f : v->r.z};
        const auto r = i.try_call<int32_t>(kCreateVehicle, v->r.model, at, v->r.heading);
        if (!r.has_value() || *r < 0 || g_maker.t > 5.0) {
            lost("the game did not take the request");
        } else if (*r == 1) {
            g_maker.step = VehicleMaker::Step::find;
            g_maker.t = 0.0;
        }
        return;
    }
    case VehicleMaker::Step::find:
        if (const auto h = find_vehicle(like); h.valid()) {
            place_vehicle(vise::game::Vehicle(i, h), v->r);
            known_made(h, g_maker.id, 0u, 0.0f, 0.0f);
            logf(VISE_LOG_INFO, "load where saved: stolen vehicle 0x%08X made again in its place (the game had lost it)", g_maker.id);
            maker_stop();
        } else if (g_maker.t > 5.0) {
            lost("it did not appear");
        }
        return;
    default:
        return;
    }
}

// Vehicles sent far away stand frozen, there is no ground under them yet. The vehicle script soon notices that the
// player is far from them and puts them away, with that place noted; whatever it leaves is let go here.
void parked_tick()
{
    const auto i = inv();
    const auto ped = vise::game::Player::local(i).ped();
    if (!g_parked_count || !ped.valid() || !ped.exists())
        return;
    const Vec3 me = ped.coords();
    for (uint32_t k = 0; k < g_parked_count;) {
        const Parked p = g_parked[k];
        const vise::game::Vehicle veh(i, p.h);
        const float dx = p.r.x - me.x, dy = p.r.y - me.y;
        const bool exists = veh.exists() && veh.model_hash() == p.r.model;
        if (exists && dx * dx + dy * dy > kUnfreezeRadius * kUnfreezeRadius) {
            ++k;
            continue;
        }
        if (exists) {
            veh.freeze_entity_position(false);
            place_vehicle(veh, p.r);
            logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X let go at its place (%.0f, %.0f), you are near", p.r.id, p.r.x, p.r.y);
        } else {
            logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X put away by the game at (%.0f, %.0f), %.0f m from you", p.r.id, p.r.x, p.r.y,
                 std::sqrt(dx * dx + dy * dy));
        }
        g_parked[k] = g_parked[--g_parked_count];
    }
}

void known_tick(double dt)
{
    if (!cfg.personal_vehicles)
        return;
    maker_tick(dt);
    g_known_next -= dt;
    if (g_known_next > 0.0)
        return;
    g_known_next = kKnownStep;
    if (s.loading.load() == 1)
        return;
    parked_tick();
    if (main_restore_busy() || g_xv.active || mission_active()) // a mission hides vehicles as it likes
        return;
    const auto i = inv();
    const auto ped = vise::game::Player::local(i).ped();
    if (!ped.valid() || !ped.exists())
        return;
    const Vec3 me = ped.coords();
    const auto away = [&me](const VehRec& r) {
        const float dx = r.x - me.x, dy = r.y - me.y;
        return std::sqrt(dx * dx + dy * dy);
    };
    // Those that exist: where they are now.
    bool look = false;
    for (uint32_t k = 0; k < g_known_count;) {
        KnownVehicle& v = g_known[k];
        const vise::game::Vehicle veh(i, v.h);
        if (v.h.valid() && veh.exists() && veh.model_hash() == v.r.model) {
            const uint32_t id = vehicle_id(v.h);
            if (v.made && id) { // the game has taken it over
                if (known_find(id)) {
                    known_remove(k);
                    continue;
                }
                v.r.id = id;
                v.made = false;
            }
            if (v.made || id == v.r.id) {
                const Vec3 p = veh.coords(), rot = veh.rotation_rad();
                const bool parked = is_parked(v.h);
                if (!i.call<bool>(N::VEHICLE::IS_VEHICLE_DRIVEABLE, v.h, false, false)) {
                    // A wreck only if it is seen as one near the player, more than once: far away the game gives the same
                    // answer for a sound vehicle, and forgetting it means that the next load leaves it next to the player.
                    const float dx = p.x - me.x, dy = p.y - me.y;
                    const bool in_sight = !parked && dx * dx + dy * dy < kSeenRadius * kSeenRadius;
                    if (!v.told) {
                        v.told = true;
                        logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X cannot be driven (body %.2f, engine %.2f) at (%.0f, %.0f, %.1f)%s", v.r.id,
                             veh.body_health(), veh.engine_health(), p.x, p.y, p.z, in_sight ? "" : "; far from you, its saved place is kept");
                    }
                    if (in_sight && ++v.wreck >= kWreckLooks) {
                        logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X is a wreck; forgotten", v.r.id);
                        known_remove(k);
                        continue;
                    }
                    if (!in_sight)
                        v.wreck = 0;
                    v.absent = 0.0;
                    ++k;
                    continue;
                }
                v.wreck = 0;
                v.told = false;
                if (!parked && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z)) {
                    v.r.x = p.x;
                    v.r.y = p.y;
                    v.r.z = p.z;
                    v.r.heading = veh.heading_rad();
                    v.r.rx = rot.x;
                    v.r.ry = rot.y;
                    v.r.rz = rot.z;
                }
                v.seen_ms = now_ms();
                v.absent = 0.0;
                ++k;
                continue;
            }
        }
        v.h = {};
        if (away(v.r) < kPlaceRadius)
            look = true;
        else
            v.absent = 0.0;
        ++k;
    }
    if (!look)
        return;
    // Those that ought to exist, the player being near their place.
    const auto set = i.try_call<uint64_t>(kCreateItemset, true);
    if (!set.has_value() || *set == 0)
        return;
    const int32_t n = i.call<int32_t>(kEntitiesNearPoint, me, kSeenRadius, *set, kEntityTypeVehicle);
    const int32_t size = n > 0 ? i.call<int32_t>(kItemsetSize, *set) : 0;
    for (int32_t k = 0; k < size && k < kMaxScanItems; ++k) {
        const NativeHandle h = i.call<NativeHandle>(kVehicleFromItem, i.call<uint64_t>(kItemsetItem, k, *set));
        if (!h.valid())
            continue;
        KnownVehicle* const v = known_find(vehicle_id(h));
        if (v && !v->h.valid()) {
            v->h = h;
            v->made = false;
            v->absent = 0.0;
        }
    }
    (void)i.invoke_void(kDestroyItemset, *set);
    for (uint32_t k = 0; k < g_known_count;) {
        KnownVehicle& v = g_known[k];
        if (v.h.valid() || away(v.r) >= kPlaceRadius) {
            ++k;
            continue;
        }
        v.absent += kKnownStep;
        const bool from_save = v.seen_ms == 0u || v.made;
        const bool remake = from_save && cfg.stolen_vehicles && g_load_ours && s.enabled.load() && !personal_vehicle(v.r.id) &&
                            !vehicle_stored(v.r.id);
        if (remake) {
            if (v.absent >= kAbsentStolen && g_maker.step == VehicleMaker::Step::idle) {
                g_maker.step = VehicleMaker::Step::model;
                g_maker.id = v.r.id;
                g_maker.model = v.r.model;
                (void)i.invoke_void(N::STREAMING::REQUEST_MODEL, v.r.model);
            }
        } else if (v.absent >= (from_save ? kAbsentSaved : kAbsentSeen)) {
            logf(VISE_LOG_INFO, "load where saved: vehicle 0x%08X is no longer at (%.0f, %.0f); forgotten", v.r.id, v.r.x, v.r.y);
            known_remove(k); // towed, sold or taken home by the game
            continue;
        }
        ++k;
    }
}

// ---------------------------------------------------------------------------------------------
// The bags go back on
//
// For each bag of the inventory without an object: the object is made as the game's scripts do it
// (OBJECT::_CREATE_KIT_OBJECT_ASYNC with the kind that belongs to the item), linked to the item that is already there, so
// that nothing in it is doubled or lost, and put on with TASK_CARRIABLE.
//
// The creating native returns a task that has to be kept alive, and takes a token only a script has. VISE does both
// for VISE::_CREATE_OBJECT, which ends in OBJECT::CREATE_OBJECT_NO_OFFSET; that takes the token of the same task type.
// So the mod asks VISE for a plain object and turns that one call into the other native.

std::atomic<uint32_t> g_kit_type{0}; // the kind for the very next CREATE_OBJECT_NO_OFFSET, 0 = leave it alone
Handler* g_create_kit = nullptr;

void on_create_object(NativeCtx* ctx)
{
    const uint32_t type = g_kit_type.exchange(0);
    if (!type || !g_create_kit || !ctx || ctx->arg_count != 11 || !ctx->args || !ctx->result || !static_cast<uint32_t>(ctx->args[10])) {
        g.orig_create_object(ctx);
        return;
    }
    // kind, place, rotation, script object, owner, task type
    alignas(32) uint64_t args[8]{type, ctx->args[1], ctx->args[2], 0u, 0u, 1u, 0u, static_cast<uint32_t>(ctx->args[10])};
    alignas(32) uint64_t result[4]{};
    NativeCtx call{args, result, 8, 0};
    g_create_kit(&call);
    ctx->result[0] = result[0];
}

struct BagJob {
    BagRec r;
    int tries = 0;
};
enum class BagPhase { idle, next, create, find, carry, verify };
struct Bags {
    BagPhase ph = BagPhase::idle;
    double t = 0.0, total = 0.0;
    bool listed[2]{}; // the player's bags, the partner's
    BagJob job[kMaxBags]{};
    uint32_t count = 0, at = 0;
    uint32_t character = 0; // who was played
    NativeHandle obj{};
    NativeHandle before[32]{}; // bags that lay around before
    uint32_t before_count = 0;
    Vec3 made_at{};
    int seen = 0;
};
Bags g_bags;
constexpr double kBagsSettle = 2.5, kBagsPartnerMost = 45.0;

bool bags_busy() { return g_bags.ph != BagPhase::idle; }

void bags_reset()
{
    g_kit_type = 0;
    g_bags = Bags{};
}

void bags_start()
{
    if (!cfg.bags)
        return;
    g_bags = Bags{};
    g_bags.character = g.pending.character;
    g_bags.ph = BagPhase::next;
}

// Objects that look like a bag around `at`.
uint32_t bags_near(const Vec3& at, uint64_t model, NativeHandle* out, uint32_t cap)
{
    const auto i = inv();
    const auto set = i.try_call<uint64_t>(kCreateItemset, true);
    if (!set.has_value() || *set == 0)
        return 0;
    uint32_t found = 0;
    const int32_t n = i.call<int32_t>(kEntitiesNearPoint, at, 30.0f, *set, kEntityTypeObject);
    const int32_t size = n > 0 ? i.call<int32_t>(kItemsetSize, *set) : 0;
    for (int32_t k = 0; k < size && k < kMaxScanItems && found < cap; ++k) {
        const NativeHandle h = i.call<NativeHandle>(kObjectFromItem, i.call<uint64_t>(kItemsetItem, k, *set));
        if (h.valid() && i.call<uint64_t>(N::ENTITY::GET_ENTITY_MODEL, h) == model)
            out[found++] = h;
    }
    (void)i.invoke_void(kDestroyItemset, *set);
    return found;
}

// Which bags of `character` have to be made. False = ask again later.
void bags_list(uint32_t character, NativeHandle ped, const char* who)
{
    const auto i = inv();
    static BagBlob on;
    std::memset(&on, 0, sizeof on);
    capture_bags(on, character, ped);
    const auto has = [&](const uint64_t* guid) {
        for (uint32_t k = 0; k < on.head.count; ++k)
            if (on.rec[k].guid[0] == guid[0] && on.rec[k].guid[1] == guid[1])
                return true;
        return false;
    };
    const auto add = [](const BagRec& r) {
        if (g_bags.count < kMaxBags)
            g_bags.job[g_bags.count++].r = r;
    };
    bool used[kMaxBags]{};
    // Without a record (a save of an older version) every bag of the inventory is meant, but only afoot: in a vehicle the
    // game may have put it away itself.
    const bool afoot = !i.call<NativeHandle>(N::PED::GET_VEHICLE_PED_IS_USING, ped, false).valid();
    const int32_t inv_id = inventory_of(character);
    alignas(16) uint64_t root[2]{};
    uint32_t items = 0;
    if (carry_root(inv_id, root)) {
        uint32_t slots[2 + kMaxBags] = {kBagSlotBack, kBagSlotHand};
        uint32_t slot_count = 2;
        for (uint32_t k = 0; g_bags_valid && k < g_bags_pending.head.count; ++k) { // a third bag has a slot of its own
            const BagRec& r = g_bags_pending.rec[k];
            if (r.character == character && r.slot && std::find(slots, slots + slot_count, r.slot) == slots + slot_count)
                slots[slot_count++] = r.slot;
        }
        for (uint32_t m = 0; m < slot_count; ++m)
            for (int32_t c = 0, n = children(inv_id, root, slots[m]); c < n; ++c) {
                ItemData d;
                uint32_t type = 0;
                if (!child(inv_id, root, slots[m], c, d) || !bag_item(d.item(), &type))
                    continue;
                ++items;
                BagRec r{};
                r.character = character;
                r.flags = kBagLinked;
                r.item = d.item();
                r.slot = slots[m];
                r.type = type;
                r.where = slots[m] == kBagSlotHand ? kBagPlaces[1] : kBagPlaces[0];
                r.model = kBagModels[0];
                r.guid[0] = d.cell[0];
                r.guid[1] = d.cell[1];
                r.contents = static_cast<uint32_t>(children(inv_id, r.guid_aligned().g, kBagContents));
                bool wanted = !g_bags_valid && afoot;
                bool recorded = false;
                for (int pass = 0; pass < 2 && g_bags_valid && !wanted; ++pass) // by its guid, else by the slot
                    for (uint32_t k = 0; k < g_bags_pending.head.count && !wanted; ++k) {
                        const BagRec& w = g_bags_pending.rec[k];
                        if (used[k] || w.character != character || !(w.flags & kBagLinked) ||
                            !(pass == 0 ? w.guid[0] == r.guid[0] && w.guid[1] == r.guid[1] : w.slot == r.slot && w.item == r.item))
                            continue;
                        used[k] = wanted = recorded = true;
                        r.where = w.where;
                    }
                // One the save does not mention was without its object already. The game no longer takes it away, so it
                // is put on as well; not in a vehicle, there it stays in the inventory until a load on foot.
                if (!recorded && !has(d.cell)) {
                    wanted = afoot;
                    logf(VISE_LOG_INFO, "load where saved: %sbag 0x%08X (%u thing(s) in it) is in the inventory without a record: %s", who,
                         r.item, r.contents, afoot ? "putting it on" : "left there, you are in a vehicle");
                }
                if (wanted && !has(d.cell))
                    add(r);
            }
    }
    for (uint32_t k = 0; g_bags_valid && k < g_bags_pending.head.count; ++k) {
        const BagRec& w = g_bags_pending.rec[k];
        if (w.character != character || used[k])
            continue;
        if (w.flags & kBagLinked)
            logf(VISE_LOG_WARN, "load where saved: %sa bag (item 0x%08X, %u thing(s) in it) is not in the inventory after the load", who,
                 w.item, w.contents);
        else if (!attached_at(ped, w.where).valid())
            add(w); // a bag with no item behind it: just the bag
    }
    logf(VISE_LOG_INFO, "load where saved: %sbags: %u saved, %u in the inventory, %u on them, %u to put on", who,
         g_bags_valid ? static_cast<uint32_t>(std::count_if(g_bags_pending.rec, g_bags_pending.rec + g_bags_pending.head.count,
                                                            [&](const BagRec& r) { return r.character == character; }))
                      : 0u,
         items, on.head.count, g_bags.count - g_bags.at);
}

void bags_tick(double dt)
{
    if (!bags_busy())
        return;
    const auto i = inv();
    Bags& b = g_bags;
    b.t += dt;
    b.total += dt;
    const auto go = [&b](BagPhase ph) {
        b.ph = ph;
        b.t = 0.0;
    };
    const auto me = vise::game::Player::local(i).ped();
    if (!me.valid() || !me.exists() || s.loading.load() == 1)
        return;
    if (mission_active() || vise::game::Protagonist(i).get_character_hash() != b.character) {
        logf(VISE_LOG_INFO, "load where saved: bags left to the game (a mission or a switch of characters)");
        b.ph = BagPhase::idle;
        return;
    }
    if (b.ph == BagPhase::next) {
        if (b.at < b.count) {
            go(BagPhase::create);
            return;
        }
        if (b.total < kBagsSettle || main_restore_busy())
            return;
        if (!b.listed[0]) {
            b.listed[0] = true;
            bags_list(b.character, me.handle(), "");
            return;
        }
        if (!b.listed[1]) {
            const uint32_t other = kCharacters[b.character == kCharacters[0] ? 1 : 0];
            const vise::game::Ped ped(i, partner_ped(other));
            const bool had = g_bags_valid && std::any_of(g_bags_pending.rec, g_bags_pending.rec + g_bags_pending.head.count,
                                                         [other](const BagRec& w) { return w.character == other; });
            if (partner_busy() || !ped.valid() || !ped.exists()) {
                if (b.total < kBagsPartnerMost && (had || partner_busy()))
                    return; // not back yet
            } else {
                bags_list(other, ped.handle(), "partner: ");
            }
            b.listed[1] = true;
            return;
        }
        b.ph = BagPhase::idle;
        return;
    }
    BagJob& job = b.job[b.at];
    const BagRec& r = job.r;
    const char* const who = r.character == b.character ? "" : "partner: ";
    const vise::game::Ped ped(i, r.character == b.character ? me.handle() : partner_ped(r.character));
    const int32_t inv_id = inventory_of(r.character);
    const auto failed = [&](const char* reason) {
        logf(VISE_LOG_WARN, "load where saved: %sbag 0x%08X is not back: %s", who, r.item, reason);
        if (b.obj.valid()) {
            alignas(16) uint64_t none[2]{}; // the item stays in the inventory
            if (r.flags & kBagLinked)
                (void)i.invoke_void(N::INVENTORY::_SET_ITEM_FOR_ENTITY, inv_id, b.obj, &none[0]);
            (void)vise::game::Object(i).delete_object(b.obj);
        }
        b.obj = {};
        ++b.at;
        go(BagPhase::next);
    };
    if (!ped.valid() || !ped.exists()) {
        failed("nobody to put it on");
        return;
    }
    switch (b.ph) {
    case BagPhase::create: {
        b.obj = {};
        b.seen = 0;
        b.made_at = ped.coords();
        b.before_count = bags_near(b.made_at, r.model, b.before, static_cast<uint32_t>(std::size(b.before)));
        g_kit_type = g_create_kit ? (r.type ? r.type : kBagPlain) : 0u;
        const auto made = i.try_call<int32_t>(kCreateObject, r.model, b.made_at, true);
        g_kit_type = 0;
        if (made.value_or(0) == 1)
            go(BagPhase::find);
        else if (b.t > 3.0)
            failed("the game did not take the request for the object");
        return;
    }
    case BagPhase::find: {
        NativeHandle near_[32];
        const uint32_t n = bags_near(b.made_at, r.model, near_, static_cast<uint32_t>(std::size(near_)));
        for (uint32_t k = 0; k < n && !b.obj.valid(); ++k)
            if (std::find(b.before, b.before + b.before_count, near_[k]) == b.before + b.before_count)
                b.obj = near_[k];
        if (!b.obj.valid()) {
            if (b.t > 6.0)
                failed("the object did not appear");
            return;
        }
        if (r.flags & kBagLinked) {
            const auto guid = r.guid_aligned();
            (void)i.invoke_void(N::INVENTORY::_SET_ITEM_FOR_ENTITY, inv_id, b.obj, &guid.g[0]);
        }
        (void)i.invoke_void(N::TASK::_REQUEST_CARRIABLE_CONFIG, kBagConfig, NativeHandle{});
        go(BagPhase::carry);
        return;
    }
    case BagPhase::carry:
        if (!i.call<bool>(N::TASK::_HAS_REQUESTED_CARRIABLE_CONFIG_LOADED, kBagConfig, NativeHandle{}) && b.t < 2.0)
            return;
        ++job.tries;
        b.seen = 0;
        (void)i.invoke_void(N::TASK::TASK_CARRIABLE, b.obj, kBagConfig, ped.handle(), r.where, int32_t{0});
        go(BagPhase::verify);
        return;
    case BagPhase::verify:
        if (!i.call<bool>(N::ENTITY::DOES_ENTITY_EXIST, b.obj)) {
            b.obj = {};
            failed("the object was removed");
            return;
        }
        if (attached_at(ped.handle(), r.where) == b.obj) {
            if (++b.seen < 10) // it stays there
                return;
            logf(VISE_LOG_INFO, "load where saved: %sbag 0x%08X is back %s (%u thing(s) in it, attempt %d)", who, r.item,
                 r.where == kBagPlaces[0] ? "on the back" : "in the hand", r.contents, job.tries);
            b.obj = {};
            ++b.at;
            go(BagPhase::next);
            return;
        }
        b.seen = 0;
        if (b.t < 2.5)
            return;
        if (job.tries >= 3)
            failed("it does not stay on");
        else
            go(BagPhase::carry);
        return;
    default:
        return;
    }
}

// What is still moving about, or nullptr.
const char* still_restoring()
{
    if (main_restore_busy())
        return "the player's vehicle";
    if (g.pending.flags & kAirborne) // it flies: the controls are needed now
        return nullptr;
    if (landing_record(g.veh))
        return "the player's vehicle";
    if (g_xv.active && kExtraVehiclesWindow - g_xv.left < 1.2)
        return "parked vehicles";
    if (partner_busy() && cfg.partner && (g_part_pending.flags & kPartnerAlong))
        return "the partner";
    if (g_or.ph == OutPhase::wait || g_or.ph == OutPhase::load)
        return "clothes";
    if (g_partner_or.ph == OutPhase::wait || g_partner_or.ph == OutPhase::load || (g_partner_or.ph == OutPhase::verify && g_partner_or.tries == 0))
        return "the partner's clothes";
    if (bags_busy() && (!g_bags.listed[0] || g_bags.at < g_bags.count))
        return "bags";
    return g_details.camera || g_details.vehicle ? "details" : nullptr;
}

void cover_tick(double dt)
{
    if (!g_cover.on)
        return;
    g_cover.t += dt;
    const char* const left = still_restoring();
    g_cover.ready = left ? 0.0 : g_cover.ready + dt;
    if (s.loading.load() == 1 || g_cover.ready > 0.25 || g_cover.t > kCoverMost) {
        cover_off(500);
        logf(VISE_LOG_INFO, "load where saved: screen shown after %.1f s%s%s", g_cover.t, left ? ", not waiting any longer for " : "", left ? left : "");
        return;
    }
    static const auto controls = [] {
        std::array<uint32_t, std::size(kCoveredControls)> h{};
        for (size_t k = 0; k < h.size(); ++k)
            h[k] = joaat(kCoveredControls[k]);
        return h;
    }();
    const auto i = inv();
    for (const uint32_t c : controls) // holds for one frame
        (void)i.invoke_void(N::PAD::DISABLE_CONTROL_ACTION, int32_t{0}, c, true);
}

void VISE_CALL on_tick(void*, double dt)
{
    if (!std::isfinite(dt) || dt < 0.0 || dt > 5.0)
        dt = 0.0;
    if (const auto v = inv().try_call<bool>(N::DLC::GET_IS_LOADING_SCREEN_ACTIVE)) {
        const int was = s.loading.exchange(*v ? 1 : 0);
        if (was == 1 && !*v)
            s.loading_off_ms = now_ms();
    }
    ui_setup();
    ui_poll();
    save_data_tick(dt);
    hold_tick(dt);
    repair_tick(); // before the restore seats the player
    restore_tick(dt);
    extras_tick(dt);
    landing_tick(dt);
    after_tick(dt);
    calm_tick(dt);
    partner_tick(dt);
    outfit_tick(dt);
    details_tick(dt);
    known_tick(dt);
    bags_tick(dt);
    doors_tick(dt);
    boosts_tick(dt);
    cover_tick(dt);
    if (g.rearm_weapon) {
        g.rearm_left -= dt;
        if (!s.enabled.load() || !g.pending_valid || g.rearm_left <= 0.0 || !window_open()) {
            g.rearm_weapon = false;
        } else {
            const auto i = inv();
            const auto ped = vise::game::Player::local(i).ped();
            if (ped.valid() && ped.exists()) {
                vise::game::Weapon w(i);
                const uint32_t cur = w.current_weapon(ped.handle()).value_or(0u);
                if ((cur == 0u || cur == 0x5595784Fu) && w.ped_has(ped.handle(), g.pending.weapon)) {
                    ensure_saved_weapon(i, ped.handle(), g.pending.weapon);
                    g.rearm_weapon = false;
                }
            }
        }
    }
    {
        static uint32_t cursor = 0;
        const uint32_t head = g_ev_head.load();
        if (head - cursor > kEvCap) {
            logf(VISE_LOG_INFO, "load where saved: ev: %u older event(s) overwritten", head - cursor - kEvCap);
            cursor = head - kEvCap;
        }
        int budget = 60;
        for (; cursor != head && budget > 0; ++cursor, --budget) {
            const Ev& e = g_ev[cursor % kEvCap];
            if (g_log_events <= 0)
                continue;
            switch (e.type) {
            case 1:
                if (g_log_events < 2 && !e.flag && !is_stash_slot(e.u1))
                    break; // a slot the mod does not touch: only in the full log
                logf(VISE_LOG_INFO, "load where saved: ev t=%llu slot-count inv=0x%08X slot=0x%08X real=%d hidden=%d [loading=%u window=%u blocked_gate=%u]",
                     (unsigned long long)e.ms, e.u0, e.u1, e.i0, e.flag, e.u2 & 1u, (e.u2 >> 1) & 1u, (e.u2 >> 2) & 1u);
                break;
            case 2: {
                static const char* const why_[] = {"BLOCKED", "argc!=10", "window closed", "too far from saved pos", "other ped"};
                logf(VISE_LOG_INFO, "load where saved: ev t=%llu spawn-query at (%.1f, %.1f, %.1f) ped=0x%08X -> %s (game result %d)",
                     (unsigned long long)e.ms, e.f0, e.f1, e.f2, e.u0, e.flag < 5 ? why_[e.flag] : "?", e.i0);
                break;
            }
            case 3:
                logf(VISE_LOG_INFO, "load where saved: ev t=%llu respawn-coords (%.1f, %.1f, %.1f) loading=%d loading_now=%d",
                     (unsigned long long)e.ms, e.f0, e.f1, e.f2, (int32_t)e.u0, e.flag);
                break;
            case 4:
                logf(VISE_LOG_INFO, "load where saved: ev t=%llu remove-item(s) #%d inv=0x%08X skipped=%d", (unsigned long long)e.ms,
                     e.i0, e.u0, e.flag);
                break;
            case 5:
                logf(VISE_LOG_INFO, "load where saved: ev t=%llu save callbacks, load kind %u: vehicles %s (script %s, %d of %u)",
                     (unsigned long long)e.ms, e.u0,
                     e.flag == 1 ? "AS SAVED" : e.flag == 2 ? "AS SAVED, stolen ones dropped" : "as the game does",
                     e.u2 ? "known" : "unknown",
                     e.i0, e.u1);
                break;
            default:
                break;
            }
        }
    }
    {
        static uint32_t last_sig = 0;
        static double quiet = 0.0;
        quiet += dt;
        const uint32_t sig = s.d_resp_calls.load() * 31u + s.d_resp_armed.load() * 17u + s.d_find_calls.load() * 7u +
                             s.blocked.load() * 101u + s.d_rej_window.load() + s.d_rej_far.load() + s.d_rej_ped.load();
        if (sig != last_sig && quiet >= 1.0) {
            last_sig = sig;
            quiet = 0.0;
            logf(VISE_LOG_INFO,
                 "load where saved: diag respawn calls=%u armed=%u at (%.1f, %.1f) | spawn queries=%u blocked=%u "
                 "rejected: window=%u argc=%u far=%u other_ped=%u, nearest %.1f m, last query at (%.1f, %.1f) | loading=%d window=%d",
                 s.d_resp_calls.load(), s.d_resp_armed.load(), s.d_rx.load(), s.d_ry.load(), s.d_find_calls.load(),
                 s.blocked.load(), s.d_rej_window.load(), s.d_rej_argc.load(), s.d_rej_far.load(), s.d_rej_ped.load(),
                 s.d_min_dist.load(), s.d_fx.load(), s.d_fy.load(), s.loading.load(), window_open() ? 1 : 0);
        }
    }
    static uint32_t seen_bags = 0;
    if (const uint32_t n = g_hidden_bags.load(); n != seen_bags) {
        seen_bags = n;
        logf(VISE_LOG_INFO, "load where saved: bags kept from the game's clean-up on load (%u scan(s))", n);
    }
    static uint64_t told_gone = 0;
    if (const uint32_t n = g_kept_longs.gone_count.load(); n && told_gone != g.generation && s.loading.load() == 0 && !window_open()) {
        told_gone = g.generation;
        uint32_t longs = 0;
        for (uint32_t k = 0; k < n; ++k) {
            const int32_t item = static_cast<int32_t>(g_kept_longs.gone[k].item);
            if (inv().call<bool>(N::WEAPON::_IS_WEAPON_A_LONGARM, item) || inv().call<bool>(N::WEAPON::_IS_WEAPON_LAUNCHER, item))
                ++longs;
        }
        logf(VISE_LOG_INFO, "load where saved: long guns: %u kept on the characters; %u other(s) in the inventories left to the game, which puts away the carried ones",
             g_kept_longs.count.load(), longs);
    }
    static uint32_t seen_kept = 0;
    static uint32_t seen_hidden = 0;
    const uint32_t k = g_kept_items.load();
    const uint32_t h = g_hidden_counts.load();
    if (k != seen_kept || h != seen_hidden) {
        seen_kept = k;
        seen_hidden = h;
        logf(VISE_LOG_INFO,
             "load where saved: carried items left alone on load (%u slot scan(s) hidden from the story stash, %u removal(s) skipped)",
             h, k);
    }
}

const char* why(vise_status_t st)
{
    switch (st) {
    case VISE_ERR_NOT_FOUND: return "the function starts with other bytes (not build 1.0.2.1)";
    case VISE_ERR_NOT_SUPPORTED: return "cannot hook it (see above)";
    case VISE_ERR_ALREADY_REGISTERED: return "another plugin hooks it";
    case VISE_ERR_UNAVAILABLE: return "busy, try again";
    default: return "error";
    }
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const vise::Host api(host);
    if (const auto st = api.check(); st != VISE_OK)
        return st;
    if (g.host)
        return VISE_ERR_ALREADY_REGISTERED;
    if (const auto st = vise::fill_info(info, "load-where-saved", kModVersion, "Load Where Saved contributors"); st != VISE_OK)
        return st;
    g.host = api;
    load_config();
    bind_save_hooks();
    if (!api.has_hooks()) {
        api.log(VISE_LOG_WARN, "load where saved: this VISE has no function hooks; off");
        return VISE_OK;
    }
    auto st = api.register_hook(kRespawnRva, &on_respawn_coords, &g.orig_respawn, &g.h_respawn, kRespawnStart);
    if (st != VISE_OK) {
        logf(VISE_LOG_WARN, "load where saved: no hook on _SAVE_GET_PLAYER_RESPAWN_COORDS: %s; off", why(st));
        return VISE_OK;
    }
    st = api.register_hook(kFindSpawnRva, &on_find_spawn, &g.orig_find, &g.h_find, kFindSpawnStart);
    if (st != VISE_OK) {
        logf(VISE_LOG_WARN, "load where saved: no hook on _FIND_SPAWN_POSITION_FOR_PED: %s; off", why(st));
        (void)api.unregister_hook(g.h_respawn);
        return VISE_OK;
    }
    const auto st_rm1 = api.register_hook(kRemoveItemsRva, &on_remove_items, &g.orig_rm1, &g.h_rm1, kRemoveStart);
    const auto st_rm2 = api.register_hook(kRemoveItemRva, &on_remove_item, &g.orig_rm2, &g.h_rm2, kRemoveStart);
    const auto st_cnt = api.register_hook(kSlotCountRva, &on_slot_count, &g.orig_count, &g.h_count, kSlotCountStart);
    const auto st_slot = api.register_hook(kSlotChildRva, &on_slot_child, &g.orig_slot_child, &g.h_slot_child, kSlotChildStart);
    g_child_hooked = st_slot == VISE_OK && st_rm1 == VISE_OK && st_rm2 == VISE_OK && st_cnt == VISE_OK;
    if (st_slot != VISE_OK)
        logf(VISE_LOG_WARN, "load where saved: long guns that hang nowhere stay in the inventory: %s", why(st_slot));
    if (st_rm1 != VISE_OK || st_rm2 != VISE_OK || st_cnt != VISE_OK)
        logf(VISE_LOG_WARN,
             "load where saved: carried items cannot be kept on load: inventory hooks failed (remove-items: %s, remove-item: %s, slot-count: %s)",
             st_rm1 == VISE_OK ? "ok" : why(st_rm1), st_rm2 == VISE_OK ? "ok" : why(st_rm2),
             st_cnt == VISE_OK ? "ok" : why(st_cnt));
    // Vehicles as saved. The one that acts comes last: without the other two it would find nothing to change.
    vise_target_image_info_v1 image{};
    image.size = sizeof image;
    auto st_veh = api.target_image(&image);
    g_image = st_veh == VISE_OK ? image.base_address : 0u;
    if (st_veh == VISE_OK)
        st_veh = api.register_hook(kRegStructRva, &on_reg_struct, &g.orig_reg_struct, &g.h_reg_struct, kRegStructStart);
    if (st_veh == VISE_OK)
        st_veh = api.register_hook(kRegCallbackRva, &on_reg_callback, &g.orig_reg_callback, &g.h_reg_callback, kRegCallbackStart);
    if (st_veh == VISE_OK)
        st_veh = api.register_hook(kRunCallbacksRva, &on_run_callbacks, &g_orig_run_callbacks, &g.h_run_callbacks, kRunCallbacksStart);
    if (st_veh != VISE_OK)
        logf(VISE_LOG_WARN, "load where saved: vehicles are left to the game: %s", why(st_veh));
    if (cfg.exit_doors && !bind_door_functions())
        logf(VISE_LOG_WARN, "load where saved: doors are left as the game sets them: the functions start with other bytes (not build 1.0.2.1)");
    if (!cfg.vehicle_damage) {
        const auto st_decor = api.register_hook(kDecorSetIntRva, &on_decor_set_int, &g.orig_decor, &g.h_decor, kDecorSetIntStart);
        if (st_decor != VISE_OK)
            logf(VISE_LOG_WARN, "load where saved: only the vehicle you saved at can be repaired: %s", why(st_decor));
    }
    Handler* const boost[3] = {&on_boost<0>, &on_boost<1>, &on_boost<2>};
    vise_status_t st_boost = VISE_OK;
    for (int b = 0; b < 3 && st_boost == VISE_OK; ++b)
        st_boost = api.register_hook(kBoostRva[b], boost[b], &g.orig_boost[b], &g.h_boost[b], kBoostStart);
    if (st_boost == VISE_OK)
        st_boost = api.register_hook(kConditionRva, &on_condition, &g.orig_condition, &g.h_condition, kConditionStart);
    if (st_boost != VISE_OK)
        logf(VISE_LOG_WARN, "load where saved: boosts are not kept: %s", why(st_boost));
    if (cfg.vehicle_damage && !bind_part_functions())
        logf(VISE_LOG_WARN, "load where saved: vehicle damage is not kept: the functions start with other bytes");
    // Without these the partner is still put next to the player, whose press of the prompt then takes them along.
    auto st_prompt = !cfg.partner || bind_prompt_functions() ? VISE_OK : VISE_ERR_NOT_FOUND;
    if (cfg.partner && st_prompt == VISE_OK)
        st_prompt = api.register_hook(kPromptGroupRva, &on_prompt_group, &g.orig_prompt_group, &g.h_prompt_group, kPromptGroupStart);
    if (cfg.partner && st_prompt == VISE_OK)
        st_prompt = api.register_hook(kPromptOptionRva, &on_prompt_option, &g.orig_prompt_option, &g.h_prompt_option, kPromptOptionStart);
    if (cfg.partner && st_prompt == VISE_OK)
        st_prompt = api.register_hook(kPromptGrantRva, &on_prompt_grant, &g.orig_prompt_grant, &g.h_prompt_grant, kPromptGrantStart);
    if (st_prompt != VISE_OK) {
        g_queue_callback = nullptr;
        logf(VISE_LOG_WARN, "load where saved: the partner has to be taken along by hand: %s", why(st_prompt));
    }
    auto st_bags = cfg.bags ? VISE_OK : VISE_ERR_UNAVAILABLE;
    bool bags_kept = false;
    if (cfg.bags) {
        if (same_code(kCreateKitRva, kCreateKitStart, sizeof kCreateKitStart))
            st_bags = api.register_hook(kCreateObjectRva, &on_create_object, &g.orig_create_object, &g.h_create_object, kCreateObjectStart);
        else
            st_bags = VISE_ERR_NOT_FOUND;
        if (st_bags == VISE_OK)
            g_create_kit = reinterpret_cast<Handler*>(g_image + kCreateKitRva);
        else
            logf(VISE_LOG_WARN, "load where saved: bags come back in the plain look: %s", why(st_bags));
        auto st_child = same_code(kItemInfoRva, kItemInfoStart, sizeof kItemInfoStart) ? VISE_OK : VISE_ERR_NOT_FOUND;
        if (st_child == VISE_OK) {
            g_item_info = reinterpret_cast<Handler*>(g_image + kItemInfoRva);
            st_child = api.register_hook(kItemChildRva, &on_item_child, &g.orig_item_child, &g.h_item_child, kItemChildStart);
        }
        bags_kept = st_child == VISE_OK;
        if (!bags_kept)
            logf(VISE_LOG_WARN, "load where saved: the game can still delete bags on load: %s", why(st_child));
    }
    (void)api.register_tick(&on_tick, nullptr, &g.tick);
    logf(VISE_LOG_INFO, "load where saved %s: ready (exact load %s, log_events %d, hooks: spawn ok, inventory %s, vehicles %s, boosts %s, partner %s, bags %s)",
         kModVersion, s.enabled.load() ? "on" : "off", g_log_events,
         (st_rm1 == VISE_OK && st_rm2 == VISE_OK && st_cnt == VISE_OK && st_slot == VISE_OK) ? "ok" : "PARTIAL",
         st_veh == VISE_OK ? "ok" : "OFF", st_boost == VISE_OK ? "ok" : "OFF",
         st_prompt == VISE_OK ? "ok" : "BY HAND", !cfg.bags ? "off" : !bags_kept ? "NOT KEPT" : st_bags == VISE_OK ? "ok" : "PLAIN");
    char off[400]{};
    size_t len = 0;
    for (const ConfigKey& k : kConfigKeys)
        if (!*k.value && len < sizeof off)
            len += static_cast<size_t>(std::snprintf(off + len, sizeof off - len, " %s", k.name));
    logf(VISE_LOG_INFO, "load where saved: switched off in the ini:%s", len ? off : " nothing");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (g.host.get() != host)
        return;
    // The host removed the hooks already; the detours only touch static state that stays valid.
    (void)g.host.unregister_tick(g.tick);
    if (g.ui_ok && g.row && g.ui.settings_row_remove)
        (void)g.ui.settings_row_remove(g.ui.ctx, g.row);
    if (g.ui_ok && g.section && g.ui.settings_section_remove)
        (void)g.ui.settings_section_remove(g.ui.ctx, g.section);
    g.tick = {};
    g.host = vise::Host(nullptr);
}
