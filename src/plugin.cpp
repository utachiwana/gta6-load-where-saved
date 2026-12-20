// Load Where Saved 1.0.0 - a VISE plugin for GTA VI 1.0.2.1 (Xbox Series build).
//
// With "Exact load" on, loading a story save puts the player back exactly as they were when the
// save was made: same spot and facing, no respawn anim scene, same health, weapon in hand, time,
// weather, and the vehicle they were in (or had just left) back in its place.
// With it off the game loads exactly as it does without the mod.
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

#include <vise.hpp>
#include <vise_game.hpp>
#include <vise_natives.hpp>
#include <vise_story.hpp>
#include <vise/game_ui.hpp>

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

using vise::NativeHandle;
using vise::Vec3;
namespace N = vise::natives;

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
// Natives not wrapped by the SDK (signatures from VISE docs and the game's own scripts).
constexpr uint64_t kCreateVehicle = 0x5649534543525631ull;        // VISE::_CREATE_VEHICLE u64,v3,f32->i32
constexpr uint64_t kEntitiesNearPoint = N::ENTITY::_GET_ENTITIES_NEAR_POINT; // v3,f32,set,i32->i32
constexpr uint64_t kCreateItemset = N::ITEMSETS::CREATE_ITEMSET;           // b->set
constexpr uint64_t kDestroyItemset = N::ITEMSETS::DESTROY_ITEMSET;         // set->
constexpr uint64_t kItemsetSize = N::ITEMSETS::GET_ITEMSET_SIZE;           // set->i32
constexpr uint64_t kItemsetItem = N::ITEMSETS::GET_INDEXED_ITEM_IN_ITEMSET; // i32,set->item
constexpr uint64_t kVehicleFromItem = N::MISC::_GET_VEHICLE_FROM_INDEXED_ITEM; // item->h
constexpr int32_t kEntityTypeVehicle = 2;

// ---------------------------------------------------------------------------------------------
// The state kept in the save

constexpr char kBlobName[] = "load-where-saved";
constexpr uint32_t kMagic = 0x3153574Cu; // "LWS1"
constexpr uint16_t kVersion = 1;

enum : uint32_t { kInVehicle = 1u, kHasVehicle = 2u, kHasWeather = 4u };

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
};
#pragma pack(pop)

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

uint32_t state_crc(const State& s)
{
    const auto* b = reinterpret_cast<const uint8_t*>(&s);
    constexpr size_t off = offsetof(State, crc) + sizeof(uint32_t);
    return crc32(b + off, sizeof(State) - off);
}

bool state_ok(const State& s)
{
    return s.magic == kMagic && s.version == kVersion && s.size == sizeof(State) && s.crc == state_crc(s) &&
           std::isfinite(s.px) && std::isfinite(s.py) && std::isfinite(s.pz);
}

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

enum class Phase { idle, wait_ready, settle, vehicle_model, vehicle_create, vehicle_find, done };

struct Plugin {
    vise::Host host{nullptr};
    vise_handle_t tick{}, h_respawn{}, h_find{}, h_rm1{}, h_rm2{}, h_count{};
    Handler* orig_respawn = nullptr;
    Handler* orig_find = nullptr;
    Handler* orig_rm1 = nullptr;
    Handler* orig_rm2 = nullptr;
    Handler* orig_count = nullptr;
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
    Vec3 veh_target{};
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
    uint8_t type; // 1 slot count, 2 spawn query, 3 respawn coords, 4 item removal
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
    s.blocked_at_arm = s.blocked.load();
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
    return s.enabled.load() && s.loading.load() != 0 && window_open() && is_player_inv(inv_id);
}

void on_slot_count(NativeCtx* ctx)
{
    g.orig_count(ctx);
    if (!ctx || ctx->arg_count != 3 || !ctx->args || !ctx->result)
        return;
    const uint32_t inv_id = static_cast<uint32_t>(ctx->args[0]);
    const int32_t real = static_cast<int32_t>(*ctx->result);
    const bool hide = stash_phase(inv_id) && is_stash_slot(static_cast<uint32_t>(ctx->args[2])) && real > 0;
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

void on_remove_items(NativeCtx* ctx)
{
    const bool mine = ctx && ctx->arg_count == 2 && ctx->args && ctx->result;
    const bool keep = mine && stash_phase(static_cast<uint32_t>(ctx->args[0]));
    if (mine && is_player_inv(static_cast<uint32_t>(ctx->args[0])))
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
    const bool keep = mine && stash_phase(static_cast<uint32_t>(ctx->args[0]));
    if (mine && is_player_inv(static_cast<uint32_t>(ctx->args[0])))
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
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || p.z > 1000.0f)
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
    const auto in_now = player.current_vehicle(false);
    const auto veh = in_now.valid() ? in_now : player.current_vehicle(true);
    if (veh.valid() && veh.exists()) {
        const Vec3 v = veh.coords();
        const float dx = v.x - p.x, dy = v.y - p.y;
        if (in_now.valid() || dx * dx + dy * dy < 60.0f * 60.0f) { // only the car at hand
            st.flags |= kHasVehicle;
            if (in_now.valid())
                st.flags |= kInVehicle;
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
            const auto driver = veh.ped_in_seat(-1);
            st.seat = (in_now.valid() && !(driver == ped.handle())) ? 0 : -1;
        }
    }
    st.crc = state_crc(st);
    return true;
}

// The standing vehicle of `model` closest to `at` within `radius` (moving traffic is skipped), or
// an invalid handle. `dist` receives its distance.
NativeHandle find_vehicle(uint64_t model, Vec3 at, float radius, float* dist = nullptr)
{
    const auto i = inv();
    const auto set = i.try_call<uint64_t>(kCreateItemset, true);
    if (!set.has_value() || *set == 0)
        return {};
    NativeHandle found{};
    float best = radius * radius + 1.0f;
    const int32_t n = i.call<int32_t>(kEntitiesNearPoint, at, radius, *set, kEntityTypeVehicle);
    const int32_t size = n > 0 ? i.call<int32_t>(kItemsetSize, *set) : 0;
    for (int32_t k = 0; k < size && k < 256; ++k) {
        const uint64_t item = i.call<uint64_t>(kItemsetItem, k, *set);
        const NativeHandle h = i.call<NativeHandle>(kVehicleFromItem, item);
        if (!h.valid())
            continue;
        const vise::game::Vehicle v(i, h);
        if (v.model_hash() != model || v.speed() > 1.0f)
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

// ---------------------------------------------------------------------------------------------
// Save data: read at each load, written for the next save

// The key that opens the pause menu went down this frame (keyboard or a controller's Menu/Start),
// with the game window in front.
bool pause_key_pressed()
{
    bool down = false;
    DWORD pid = 0;
    const HWND fg = GetForegroundWindow();
    if (fg && GetWindowThreadProcessId(fg, &pid) && pid == GetCurrentProcessId()) {
        for (int k = 0; k < g.pause_key_count && !down; ++k)
            down = (GetAsyncKeyState(g.pause_keys[k]) & 0x8000) != 0;
        if (!down && g.xinput) {
            struct { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } xs{};
            for (DWORD pad = 0; pad < 4 && !down; ++pad)
                down = g.xinput(pad, &xs) == ERROR_SUCCESS && (xs.buttons & 0x0010u) != 0; // START
        }
    }
    const bool edge = down && !g.pause_was_down;
    g.pause_was_down = down;
    return edge;
}

// Takes the state now and makes it the payload the next save writes.
bool store_state()
{
    State now{};
    if (!capture(now))
        return false;
    return g.ui.save_data_set(g.ui.ctx, kBlobName, g.generation, reinterpret_cast<const char*>(&now),
                              sizeof now) == VISE_OK;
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
         g.hold ? "on" : "unavailable, every 2 s instead", g.pause_key_count, g.xinput ? " + controller Start" : "");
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
        g.pending_valid = st == VISE_OK && present == 1 && size == sizeof(State) && state_ok(loaded);
        g.pending = loaded;
        g.pending_gen = gen;
        g.phase = g.pending_valid ? Phase::wait_ready : Phase::idle;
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
    const bool restoring = g.phase != Phase::idle && g.phase != Phase::done; // keep the loaded state
    const bool world_up = s.loading.load() != 1 && !call_bool(N::CAMERA::IS_SCREEN_FADED_OUT);

    // Manual saves: the pause menu saves while the world is frozen, so the frame its key goes down
    // holds exactly what the save will hold.
    if (pause_key_pressed() && world_up && !restoring) {
        if (store_state())
            logf(VISE_LOG_INFO, "load where saved: state taken as the pause menu opens");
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
            logf(VISE_LOG_WARN, "load where saved: VISE cannot hold game saves here; taking the state every 2 s");
        } else if (queued & 7u) {
            if (!restoring && world_up && store_state())
                logf(VISE_LOG_INFO, "load where saved: state taken for the game's %s",
                     (queued & 4u) ? "autosave" : "story save");
            (void)g.hold(0u); // release: VISE replays the request on its next tick
            g.hold_cooldown = 1.5;
        }
        return;
    }
    // Fallback without the save hold.
    g.capture_timer += dt;
    if (g.capture_timer >= 2.0 && world_up && !restoring) {
        g.capture_timer = 0.0;
        (void)store_state();
    }
}

// ---------------------------------------------------------------------------------------------
// Restore after a load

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

void restore_ped(const State& st)
{
    const auto i = inv();
    const auto ped = vise::game::Player::local(i).ped();
    ped.set_heading_rad(st.heading);
    if (st.health > 0 && st.health <= ped.max_health())
        ped.set_health(st.health);
    ensure_saved_weapon(i, ped.handle(), st.weapon);
    g.rearm_weapon = (st.weapon != 0u && st.weapon != 0x5595784Fu);
    g.rearm_left = g.rearm_weapon ? 3.0 : 0.0;
    const vise::game::World world(i);
    if (st.clock_h >= 0 && st.clock_h < 24 && st.clock_m >= 0 && st.clock_m < 60)
        world.set_clock_time(st.clock_h, st.clock_m, st.clock_s >= 0 && st.clock_s < 60 ? st.clock_s : 0);
    if ((st.flags & kHasWeather) && st.weather_next != 0)
        world.set_curr_weather_state(st.weather_prev, st.weather_next, st.weather_blend, false);
}

void finish_vehicle(NativeHandle h, const State& st)
{
    const auto i = inv();
    vise::game::Vehicle veh(i, h);
    veh.set_heading_rad(st.vheading);
    veh.set_on_ground_properly();
    if (st.veh_body >= 0.0f && st.veh_body <= 1.0f)
        veh.set_body_health(st.veh_body);
    if (st.veh_engine >= 0.0f && st.veh_engine <= 1.0f)
        veh.set_engine_health(st.veh_engine);
    if (st.veh_petrol >= 0.0f && st.veh_petrol <= 1.0f)
        veh.set_petrol_level_fraction(st.veh_petrol);
    if (st.flags & kInVehicle)
        veh.warp_ped_into(vise::game::Player::local(i).ped().handle(), st.seat);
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
        if (dx * dx + dy * dy > 15.0f * 15.0f) {
            logf(VISE_LOG_INFO, "load where saved: the mod state is from another save (%.0f m off); ignored",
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
        g.phase = Phase::settle;
        g.timer = 0.0;
        return;
    }
    case Phase::settle:
        if (g.timer < 1.0)
            return;
        {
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
        logf(VISE_LOG_INFO, "load where saved: restored facing, health %d, weapon 0x%08X, time %02d:%02d",
             st.health, st.weapon, st.clock_h, st.clock_m);
        if (!(st.flags & kHasVehicle) || st.veh_model == 0) {
            g.phase = Phase::done;
            return;
        }
        g.veh_target = Vec3{st.vx, st.vy, st.vz};
        // The game brings the player's own vehicle back near the spawn (parking spot). Use that very
        // vehicle - it carries its own inventory (stowed long guns, items) - and drive it back into
        // place; make a new one only when none is around.
        {
            float d = 0.0f;
            if (const auto h = find_vehicle(st.veh_model, g.veh_target, 300.0f, &d); h.valid()) {
                if (d > 2.0f)
                    vise::game::Vehicle(i, h).set_coords_and_heading(Vec3{st.vx, st.vy, st.vz + 0.3f}, st.vheading);
                finish_vehicle(h, st);
                logf(VISE_LOG_INFO, "load where saved: the vehicle (%s) is back in place%s",
                     d > 2.0f ? "found nearby, moved" : "already there",
                     (st.flags & kInVehicle) ? ", player in it" : "");
                g.phase = Phase::done;
                return;
            }
        }
        (void)i.invoke_void(N::STREAMING::REQUEST_MODEL, st.veh_model);
        g.phase = Phase::vehicle_model;
        g.timer = 0.0;
        return;
    case Phase::vehicle_model: {
        if (i.call<bool>(N::STREAMING::HAS_MODEL_LOADED, st.veh_model)) {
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
        const Vec3 at{st.vx, st.vy, st.vz + 0.5f};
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
        if (const auto h = find_vehicle(st.veh_model, g.veh_target, 8.0f); h.valid()) {
            finish_vehicle(h, st);
            (void)i.invoke_void(N::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED, st.veh_model);
            logf(VISE_LOG_INFO, "load where saved: vehicle back in place%s",
                 (st.flags & kInVehicle) ? ", player in it" : "");
            g.phase = Phase::done;
        } else if (g.timer > 5.0) {
            logf(VISE_LOG_WARN, "load where saved: the vehicle did not appear");
            (void)i.invoke_void(N::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED, st.veh_model);
            g.phase = Phase::done;
        }
        return;
    }
    default:
        return;
    }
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
    restore_tick(dt);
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
    if (const auto st = vise::fill_info(info, "load-where-saved", "1.0.0", "Load Where Saved contributors"); st != VISE_OK)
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
    if (st_rm1 != VISE_OK || st_rm2 != VISE_OK || st_cnt != VISE_OK)
        logf(VISE_LOG_WARN,
             "load where saved: carried items cannot be kept on load: inventory hooks failed (remove-items: %s, remove-item: %s, slot-count: %s)",
             st_rm1 == VISE_OK ? "ok" : why(st_rm1), st_rm2 == VISE_OK ? "ok" : why(st_rm2),
             st_cnt == VISE_OK ? "ok" : why(st_cnt));
    (void)api.register_tick(&on_tick, nullptr, &g.tick);
    logf(VISE_LOG_INFO, "load where saved 1.0.0: ready (exact load %s, log_events %d, hooks: spawn ok, inventory %s)",
         s.enabled.load() ? "on" : "off", g_log_events,
         (st_rm1 == VISE_OK && st_rm2 == VISE_OK && st_cnt == VISE_OK) ? "ok" : "PARTIAL");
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
