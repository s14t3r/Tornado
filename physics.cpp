// Physics companion for the ViceLua tornado controls.
// ViceHook exposes the nearby entity query to native plugins, but not to Lua.
#include "natives.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {
HMODULE module_handle = nullptr;
struct State {
    bool active = false;
    int intensity = 3;
    bool peds = true, vehicles = true, objects = true;
    Vector3 center{};
    float size = 1.0f;
    float density = 1.4f;
    float height_scale = 1.5f;
    bool bright = true;
    float deform_scale = 18.0f;
} state;
struct Track { Entity entity; int kind; float distance2; };
std::vector<Track> tracks;
std::vector<Entity> pool;
ULONGLONG last_state = 0, last_scan = 0, last_status = 0;
ULONGLONG last_fx_retry = 0, last_lightning = 0, flash_until = 0;
Vector3 strike_pos{};
unsigned strike_index = 0;
ULONGLONG last_probe = 0;
bool supported = true;
bool world_ready = false;
int probe_kind = VH_WORLD_PEDS;
unsigned ready_mask = 0;
// Three staggered helical trails outside the core and a separate low bank.
// 24 dense plumes, interleaved with six heavier factory smoke plumes.
constexpr int core_count = 30;
constexpr int strand_count = 3;
constexpr int veil_count = strand_count * 9;
constexpr int bank_begin = core_count + veil_count;
constexpr int bank_count = 8;
constexpr int cap_count = 3;
constexpr int dust_count = 4;
constexpr int cap_begin = bank_begin + bank_count;
constexpr int dust_begin = cap_begin + cap_count;
std::array<int, dust_begin + dust_count> fx{};
std::array<bool, dust_begin + dust_count> fallback_fx{};
std::array<int, 3> failed_scans{};
std::array<bool, 3> nearby_logged{};
float visual_scale = 0, visual_height = 0;
Vector3 last_fx_center{};
unsigned fx_phase = 0;
ULONGLONG visual_start = 0;
int weather_level = 0;
ULONGLONG last_weather_check = 0;
int weather_reassertions = 0;
int next_scan_kind = VH_WORLD_PEDS;
bool fx_logged = false;

using Clock = std::chrono::steady_clock;
struct Timing {
    long long total_us = 0, max_us = 0;
    int calls = 0;
    void add(Clock::time_point started) {
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(
            Clock::now() - started).count();
        total_us += us;
        max_us = std::max(max_us, us);
        ++calls;
    }
    double average_ms() const {
        return calls ? static_cast<double>(total_us) / calls / 1000.0 : 0.0;
    }
    double maximum_ms() const { return static_cast<double>(max_us) / 1000.0; }
};
Timing scan_time, lift_time, visual_time;
ULONGLONG timing_window = 0;
int fallback_scans = 0;
int distant_phase = 0;
Entity magneto_held{};
ULONGLONG last_magneto_held = 0;
constexpr ULONGLONG magneto_hold_timeout_ms = 550;
constexpr ULONGLONG magneto_group_timeout_ms = 650;

// Sort once per heartbeat. Scans can test thousands of handles, and the
// empty group path needs no allocation or search.
struct MagnetoGroup {
    std::array<Entity, 32> held{};
    size_t count = 0;
    ULONGLONG renewed = 0;
    static bool less(Entity x, Entity y) {
        return x.a < y.a || (x.a == y.a && x.b < y.b);
    }
    bool contains(Entity e, ULONGLONG now) const {
        return count && now >= renewed && now - renewed <= magneto_group_timeout_ms &&
               std::binary_search(held.begin(), held.begin() + count, e, less);
    }
} magneto_group;

bool magneto_holds(Entity e, ULONGLONG now) {
    const bool single = last_magneto_held && e == magneto_held &&
                        now >= last_magneto_held &&
                        now - last_magneto_held <= magneto_hold_timeout_ms;
    return single || magneto_group.contains(e, now);
}

constexpr int max_tracked = 64;
constexpr int max_pool = 8192;
constexpr float radius[] = {0, 6, 10, 14};
constexpr float lift[] = {0, 6, 12, 20};
constexpr float swirl[] = {0, 8, 16, 26};
constexpr float max_height[] = {0, 12, 20, 30};

// Track only cars that actually received lift. Separate from the rotating
// nearby scans so a pool refresh does not briefly undo the deformation scale.
struct LiftDamage {
    struct Item { Entity car; float scale; bool seen; };
    std::array<Item,max_tracked*2> items{};
    size_t count=0;
    Item* find(Entity car) {
        for (size_t i=0;i<count;++i) if (items[i].car==car) return &items[i];
        return nullptr;
    }
    void keep(Entity car) {
        if (auto* item=find(car)) item->seen=true;
    }
    void handoff(Entity car) {
        if (auto* item=find(car)) *item=items[--count];
    }
    template<class Write>
    void boost(Entity car,float scale,Write write) {
        Item* item=find(car);
        if (!item) {
            if (count==items.size()) return;
            item=&items[count++];
            *item={car,1.0f,false};
        }
        item->seen=true;
        if (item->scale!=scale) {
            item->scale=scale;
            write(car,item->scale);
        }
    }
    template<class Write>
    void finish(ULONGLONG now,Write write,bool release_all=false) {
        for (size_t i=0;i<count;) {
            auto& item=items[i];
            // Magneto resets the scale on pickup and controls it until drop.
            const bool held = magneto_holds(item.car, now);
            if (held || !item.seen || release_all) {
                if (!held) write(item.car,1.0f);
                items[i]=items[--count];
            } else {
                item.seen=false;
                ++i;
            }
        }
    }
} lift_damage;

void set_car_scale(Entity car,float scale) {
    if (ENTITY::DOES_ENTITY_EXIST(car) && ENTITY::IS_ENTITY_A_VEHICLE(car))
        VEHICLE::_0x900563B76B45FEF7(car,scale);
}

uint32_t joaat32(const char* name) {
    uint32_t hash = 0;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(name); *p; ++p) {
        unsigned char c = *p >= 'A' && *p <= 'Z' ? *p + ('a' - 'A') : *p;
        hash += c;
        hash += hash << 10;
        hash ^= hash >> 6;
    }
    hash += hash << 3;
    hash ^= hash >> 11;
    hash += hash << 15;
    return hash;
}

void stop_visuals() {
    if (!visual_start) return;
    for (int& handle : fx) {
        if (handle) GRAPHICS::STOP_PARTICLE_FX_LOOPED(handle, FALSE);
        handle = 0;
    }
    visual_scale = visual_height = 0;
    visual_start = 0;
    flash_until = 0;
    last_fx_retry = 0;
    fx_logged = false;
    fallback_fx.fill(false);
}

constexpr float pi = 3.14159265f;
float smooth(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x*x*(3.0f-2.0f*x);
}

// The base is the lift center. The bend increases gradually towards the top.
Vector3 world_axis(Vector3 base, float height, float width, float seconds, float t) {
    return {base.x + width*t*(0.27f + 0.065f*std::sin(0.36f*seconds-2*t)),
            base.y + width*t*0.10f*std::sin(0.51f*seconds-3*t),
            base.z + height*t};
}

float distance_squared(Vector3 a, Vector3 b) {
    const float x = a.x-b.x, y = a.y-b.y, z = a.z-b.z;
    return x*x + y*y + z*z;
}

struct Plume {
    Vector3 at;
    float scale;
    float alpha;
};

// The native effects also respond to the game's lighting. Tint once on
// creation and let the engine light the smoke and the lightning flashes.
Vector3 smoke_colour(size_t i) {
    if (i < core_count) return {0.36f,0.40f,0.44f};
    if (i >= bank_begin)
        return (i & 1) ? Vector3{0.66f,0.61f,0.55f} : Vector3{0.51f,0.52f,0.51f};
    constexpr Vector3 shades[]={{0.47f,0.52f,0.58f},{0.70f,0.74f,0.78f},{0.87f,0.89f,0.92f}};
    return shades[(i-core_count)%strand_count];
}

Plume plume_at(size_t i, float seconds, float width, float height, float scale) {
    // Keep the dark center continuous. Adjacent sources follow almost the
    // same curve, with closer vertical spacing near the narrow touchdown.
    float t, angle, r, puff, alpha;
    const float index = static_cast<float>(i);
    if (i < core_count) {
        const float level = (index + 0.5f) / core_count;
        const float wave = seconds * 3.5f - 5.2f * level;
        const float u = level + 0.28f * std::sin(wave) / core_count;
        t = u * (0.76f + 0.24f * u);
        // Lower the entire column smoothly so the smoke stays connected.
        const float first_wave=seconds*3.5f-2.6f/core_count;
        const float first_u=(0.5f+0.28f*std::sin(first_wave))/core_count;
        const float first_t=first_u*(0.76f+0.24f*first_u);
        const float foot=std::min(first_t,(0.39f+0.12f*std::sin(first_wave))/height);
        t=foot+(t-first_t)*(1-foot)/(1-first_t);
        angle = seconds * 1.85f - 5.5f * t;
        r = width * (0.023f + 0.018f * t + 0.034f * t * t);
        puff = 1.23f + 0.65f * level + 0.34f * level * level * level;
        // Keep neighboring plumes overlapping when Height stretches the
        // column independently of Size. Keep the low bank at street level.
        puff *= 1.0f + 0.40f * std::max(0.0f, height / (width*2.27f) - 1.0f);
        alpha = 0.79f - 0.16f * level;
    } else if (i < bank_begin) {
        // Stagger the three strands by a third of one vertical interval.
        // The two lighter strands periodically billow beyond the core.
        const int strand = (static_cast<int>(i) - core_count) % strand_count;
        const float offset = strand * (2.0f*pi/strand_count);
        const float level = (index - core_count + 0.5f) / veil_count;
        const float roll = std::sin(seconds*1.68f - 11.0f*level + offset);
        t = level*(0.81f + 0.19f*level) +
            0.22f * std::min({level, 1.0f-level, 0.045f}) * roll;
        angle = seconds*1.36f + offset - 5.5f*t + 0.10f*roll;
        const float flare = smooth((t-0.68f)/0.47f);
        const float skirt = smooth((0.13f-t)*8.0f);
        const float edge = (0.18f + 0.135f*t + 0.14f*t*t*t + 0.53f*flare + 0.12f*skirt)
                         * (0.65f + 0.265f*state.density);
        r = width * edge * (0.89f + strand*0.135f + 0.075f*roll);
        puff = 0.95f + 0.69f*level + 0.12f*std::sin(index*2.4f);
        alpha = 0.66f - strand*0.085f;
    } else if (i < cap_begin) {
        // Broad low wisps move out and back in as they rise and fall.
        // The skirt is tied to the street even with a very tall column.
        const float band = index - bank_begin;
        const float curl = std::sin(seconds*2.17f - 2.37f*band);
        const float rise = 0.5f + 0.5f*curl;
        t = (0.16f + std::min(width*0.072f,2.5f)*rise) / height;
        angle = seconds*1.69f + band*(2.0f*pi/bank_count) + 0.10f*curl;
        r = width * (0.31f + 0.115f*rise) * (0.65f + 0.265f*state.density);
        puff = (i & 1) ? 1.18f : 1.42f;
        alpha = (i & 1) ? 0.52f : 0.63f;
    } else if (i < dust_begin) {
        const float band = index - cap_begin;
        angle = seconds * 0.51f + band * 2.0f * pi / cap_count;
        t = 0.875f + band * 0.058f + 0.013f * std::sin(angle);
        r = width * (0.13f + band * 0.10f);
        puff = 1.02f + 0.20f * band;
        alpha = 0.85f;
    } else {
        const float band = index - dust_begin;
        const float eddy = std::sin(seconds * 2.35f + band*1.9f);
        t = (0.16f + 0.075f*eddy) / height;
        angle = seconds*2.26f + band*(2.0f*pi/dust_count) + 0.11f*eddy;
        r = width * (0.11f + 0.07f*band + 0.035f*eddy);
        puff = 0.68f + 0.06f*band;
        alpha = 0.80f;
    }
    auto centre=world_axis(state.center,height,width,seconds,t);
    centre.x+=std::cos(angle)*r;
    centre.y+=std::sin(angle)*r;
    return {centre,puff*scale,alpha};
}

int start_effect(const char* effect, const Plume& p, const char* alternate) {
    for (const char* asset : {"core", alternate}) {
        if (!asset) break;
        GRAPHICS::USE_PARTICLE_FX_ASSET(static_cast<int>(joaat32(asset)));
        const int handle = vh::invoke<int>(0x98DF1D7AC33CD18Cull, joaat32(effect), p.at,
            Vector3{}, p.scale, FALSE, FALSE, FALSE, FALSE, 0);
        if (handle > 0) return handle;
    }
    return 0;
}

constexpr bool factory_plume(size_t i) { return i < core_count && i % 5 == 2; }

// Prefer a second, known working smoke effect if an optional asset is
// unavailable. Split replacements across the two outer smoke types.
template<class Start>
int start_plume(size_t i, const Plume& p, bool& fallback, Start start) {
    constexpr auto plane = "veh_engine_smoke_plane";
    constexpr auto heli = "veh_engine_smoke_heli";
    constexpr auto prop = "veh_engine_smoke_plane_prop";
    constexpr auto dirt = "veh_air_downwash_dirt";
    constexpr auto dust = "ent_amb_wind_dust_lrg";
    const auto outer = (i & 1) ? heli : prop;
    const auto other = (i & 1) ? prop : heli;
    int handle;
    if (factory_plume(i))
        handle = start("ent_amb_smoke_factory_stack_thick_lrg", p, "ent_core_amb");
    else if (i < core_count)
        handle = start(plane, p, nullptr);
    else if (i < cap_begin)
        handle = start(outer, p, nullptr);
    else if (i < dust_begin)
        handle = start("env_cloud", p, "code_core");
    else
        handle = start((i & 1) ? dust : dirt, p, nullptr);
    fallback = !handle;
    if (handle) return handle;
    if (i >= dust_begin) return start((i & 1) ? dirt : dust, p, nullptr);
    if (i < core_count || i >= cap_begin) {
        handle = start(outer, p, nullptr);
        if (handle) return handle;
    }
    handle = start(other, p, nullptr);
    if (!handle && (factory_plume(i) || i >= core_count)) handle = start(plane, p, nullptr);
    return handle;
}

void visuals(ULONGLONG now) {
    if (!visual_start) visual_start = now;
    const float seconds = static_cast<float>(now - visual_start) * 0.001f;
    const float height = max_height[state.intensity] * state.size * 1.06f * state.height_scale;
    const float width = radius[state.intensity] * state.size;
    const float scale = state.size * (0.92f + state.density * 0.34f);
    const bool resize = std::abs(visual_scale - scale) > 0.001f ||
                        std::abs(visual_height - height) > 0.001f;
    const bool retry = !last_fx_retry || now - last_fx_retry >= 3000;
    // Reuse every loop. Refresh alternating strands on consecutive frames
    // while keeping low smoke and dust locked to the moving ground contact.
    const bool move_all = resize || retry ||
        distance_squared(last_fx_center,state.center) > 0.25f*scale*scale;
    last_fx_center=state.center;
    fx_phase ^= 1u;
    if (retry) last_fx_retry = now;
    for (size_t i = 0; i < fx.size(); ++i) {
        if (retry && fx[i] && !GRAPHICS::DOES_PARTICLE_FX_LOOPED_EXIST(fx[i])) fx[i] = 0;
        const bool create = !fx[i];
        if (create && !retry) continue;
        if (!move_all && (i < bank_begin || (i >= cap_begin && i < dust_begin)) &&
            (i & 1u) != fx_phase) continue;
        const Plume p = plume_at(i, seconds, width, height, scale);
        if (create) {
            fx[i] = start_plume(i, p, fallback_fx[i], start_effect);
            if (!fx[i]) continue;
            fx_logged = false;
            GRAPHICS::SET_PARTICLE_FX_LOOPED_ALPHA(fx[i], p.alpha);
            // Keep the top visible from the menu's 150 m placement distance.
            GRAPHICS::SET_PARTICLE_FX_LOOPED_FAR_CLIP_DIST(fx[i],420.0f);
            if (i < cap_begin) {
                const auto rgb=smoke_colour(i);
                GRAPHICS::SET_PARTICLE_FX_LOOPED_COLOUR(fx[i],rgb.x,rgb.y,rgb.z,FALSE);
            }
            continue; // start_effect already placed it at p.at
        }
        if (resize) GRAPHICS::SET_PARTICLE_FX_LOOPED_SCALE(fx[i], p.scale);
        GRAPHICS::SET_PARTICLE_FX_LOOPED_OFFSETS(fx[i], p.at, Vector3{});
    }
    visual_scale = scale;
    visual_height = height;
    if (!fx_logged) {
        int count = 0, fallback = 0, clouds = 0, factory = 0;
        for (size_t i = 0; i < fx.size(); ++i) if (fx[i]) {
            ++count;
            if (fallback_fx[i]) ++fallback;
            if (i >= cap_begin && i < dust_begin && !fallback_fx[i]) ++clouds;
            if (factory_plume(i) && !fallback_fx[i]) ++factory;
        }
        char message[128];
        std::snprintf(message, sizeof(message),
            "TornadoPhysics 0.2.13: %d of %zu emitters started, %d cloud, %d factory, %d fallback",
            count, fx.size(), clouds, factory, fallback);
        logLine(message);
        fx_logged = true;
    }
    if (state.intensity > 1) {
        constexpr ULONGLONG gaps[] = {4400, 6250, 5100, 7150, 4800, 5600};
        const ULONGLONG period = gaps[strike_index % 6] + (state.intensity == 2 ? 1700 : 0);
        if (!last_lightning) last_lightning = now;
        if (now - last_lightning >= period) {
            last_lightning = now;
            ++strike_index;
            flash_until = now + (state.bright ? 350 : 160);
            strike_pos = {state.center.x + width*0.25f, state.center.y,
                          state.center.z + height*0.70f};
            MISC::FORCE_LIGHTNING_FLASH();
        }
    } else {
        last_lightning = flash_until = 0;
    }
    if (now < flash_until) {
        const float decay = std::min(1.0f, static_cast<float>(flash_until-now)/260.0f);
        GRAPHICS::DRAW_LIGHT_WITH_RANGE(strike_pos, 202, 222, 255,
            width*3.3f, state.bright ? 930.0f*decay : 350.0f);
        if (state.bright) GRAPHICS::DRAW_LIGHT_WITH_RANGE(
            Vector3{state.center.x,state.center.y,state.center.z+width*0.50f},
            190,212,255,width*2.4f,620.0f*decay);
    }
}

void on_state(const char*, const char* json, void*) {
    if (!json) return;
    int on, level, peds, vehicles, objects;
    float x, y, z, size, density, height_scale = 1.5f;
    // Positions 12 and 13 are reserved for compatibility with older senders.
    int reserved12=0, reserved13=0, bright=1, deform=1;
    // vh.emit serializes the Lua string as a JSON string. Its only characters
    // here are digits, signs, dots and commas. Never parse arbitrary Lua code.
    const int fields = sscanf_s(json, "\"%d,%d,%d,%d,%d,%f,%f,%f,%f,%f,%f,%d,%d,%d,%d\"",
                    &on, &level, &peds, &vehicles, &objects,
                    &x, &y, &z, &size, &density, &height_scale, &reserved12, &reserved13, &bright, &deform);
    if ((fields != 10 && fields != 12 && fields != 14 && fields != 15) ||
        deform<1 || deform>64 ||
        reserved13<0 || reserved13>100 || (bright!=0 && bright!=1) ||
        !std::isfinite(height_scale) || height_scale<0.8f || height_scale>3.0f ||
        (reserved12!=0 && reserved12!=1) ||
        (on != 0 && on != 1) || level < 1 || level > 3 ||
        !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
        !std::isfinite(size) || size < 0.5f || size > 3.0f ||
        !std::isfinite(density) || density < 0.7f || density > 2.0f) return;
    state = {on != 0, level, peds != 0, vehicles != 0, objects != 0,
             {x, y, z}, size, density, height_scale, bright!=0,static_cast<float>(deform)};
    last_state = GetTickCount64();
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool decode_handle(const char* first, const char* second, Entity& out) {
    Entity parsed{};
    for (int i = 0; i < 16; ++i) {
        const int a = hex_digit(first[i]);
        const int b = hex_digit(second[i]);
        if (a < 0 || b < 0) return false;
        parsed.a = (parsed.a << 4) | static_cast<uint64_t>(a);
        parsed.b = (parsed.b << 4) | static_cast<uint64_t>(b);
    }
    if (!parsed.valid()) return false;
    out = parsed;
    return true;
}

bool parse_magneto_held(const char* json, Entity& out) {
    // vh.emit serializes its string payload as a JSON string.
    if (!json || std::strlen(json) != 35 || json[0] != '"' ||
        json[17] != ',' || json[34] != '"') return false;
    return decode_handle(json + 1, json + 18, out);
}

bool parse_magneto_group(const char* json, MagnetoGroup& out) {
    if (!json || json[0] != '"') return false;
    constexpr size_t stride = 32;
    const size_t limit = out.held.size() * stride + 2;
    const size_t length = strnlen_s(json, limit + 1);
    if (length < 2 || length > limit || json[length-1] != '"' ||
        (length - 2) % stride != 0) return false;
    MagnetoGroup next{};
    next.count = (length - 2) / stride;
    for (size_t i = 0; i < next.count; ++i) {
        const auto* pair = json + 1 + stride*i;
        if (!decode_handle(pair, pair+16, next.held[i])) return false;
    }
    std::sort(next.held.begin(), next.held.begin()+next.count, MagnetoGroup::less);
    out = next;
    return true;
}

void on_magneto_held(const char*, const char* json, void*) {
    Entity held;
    if (!parse_magneto_held(json, held)) return;
    magneto_held = held;
    last_magneto_held = GetTickCount64();
    lift_damage.handoff(held);
}

void on_magneto_group(const char*, const char* json, void*) {
    // A malformed update must neither drop existing holds nor renew them.
    if (!parse_magneto_group(json, magneto_group)) return;
    if (!magneto_group.count) return;
    magneto_group.renewed = GetTickCount64();
    for (size_t i = 0; i < magneto_group.count; ++i)
        lift_damage.handoff(magneto_group.held[i]);
}

void on_mods_reloading(const char*, const char*, void*) {
    magneto_held = {};
    last_magneto_held = 0;
    magneto_group = {};
}

bool scan() {
    // Rotate the three world pools to avoid scanning them all in one frame.
    const int kind = next_scan_kind;
    next_scan_kind = kind == VH_WORLD_OBJECTS ? VH_WORLD_PEDS : kind + 1;
    tracks.erase(std::remove_if(tracks.begin(), tracks.end(), [kind](const Track& entry) {
        return entry.kind == kind;
    }), tracks.end());
    if ((kind == VH_WORLD_PEDS && !state.peds) ||
        (kind == VH_WORLD_VEHICLES && !state.vehicles) ||
        (kind == VH_WORLD_OBJECTS && !state.objects)) {
        failed_scans[kind - VH_WORLD_PEDS] = 0;
        return true;
    }
    const Entity player = PLAYER::PLAYER_PED_ID();
    const Entity player_vehicle = player.valid() ? PED::GET_VEHICLE_PED_IS_USING(player, FALSE) : Entity{};
    const ULONGLONG now = GetTickCount64();
    const float height = max_height[state.intensity] * state.size;
    const float reach = radius[state.intensity] * state.size;
    const float reach2 = reach * reach;
    const float upper_z = state.center.z + height + 10.0f;
    auto accept = [&](Entity e) {
        if (!e.valid() || e == player || e == player_vehicle || magneto_holds(e, now) ||
            !ENTITY::DOES_ENTITY_EXIST(e)) return;
        Vector3 p = ENTITY::GET_ENTITY_COORDS(e, TRUE);
        float dx = p.x - state.center.x, dy = p.y - state.center.y;
        float distance2 = dx * dx + dy * dy;
        if (distance2 > reach2 ||
            p.z < state.center.z - 5 ||
            p.z > upper_z)
            return;
        if (ENTITY::IS_ENTITY_DEAD(e) || ENTITY::IS_ENTITY_A_MISSION_ENTITY(e))
            return;
        if (kind == VH_WORLD_PEDS &&
            (PED::IS_PED_A_PLAYER(e) || PED::IS_PED_IN_ANY_VEHICLE(e, TRUE, TRUE, TRUE)))
            return;
        tracks.push_back({e, kind, distance2});
    };

    // The game's spatial query searches only around the funnel. Each item is
    // converted to the native 16-byte entity handle before calling natives.
    const Vector3 query_center{state.center.x, state.center.y,
                               state.center.z + height * 0.5f + 2.5f};
    const float query_radius = std::hypot(reach, height * 0.5f + 7.5f) + 2.0f;
    const int itemset = ITEMSET::CREATE_ITEMSET(TRUE);
    bool use_pool = !itemset || !ITEMSET::IS_ITEMSET_VALID(itemset);
    int returned = 0, items = 0, converted = 0;
    if (!use_pool) {
        returned = ENTITY::_GET_ENTITIES_NEAR_POINT(
            query_center, query_radius, itemset, kind + 1);
        items = ITEMSET::GET_ITEMSET_SIZE(itemset);
        if (returned < 0 || items < 0 || items > 4096) use_pool = true;
        else {
            // Rotate a bounded window through dense itemsets. Every entity
            // remains eligible across scans without a long single-frame pass.
            static std::array<int, 3> item_cursor{};
            const int index = kind - VH_WORLD_PEDS;
            const int limit = std::min(items, 384);
            const int start = items > limit ? item_cursor[index] % items : 0;
            for (int i = 0; i < limit; ++i) {
                const int item_index = items > limit ? (start + i) % items : i;
                const int item = ITEMSET::GET_INDEXED_ITEM_IN_ITEMSET(item_index, itemset);
                const Entity e = MISC::_GET_ENTITY_FROM_ITEM(item);
                if (e.valid()) {
                    ++converted;
                    accept(e);
                }
            }
            item_cursor[index] = items > limit ? (start + limit) % items : 0;
            if (items > 0 && converted == 0) use_pool = true;
            if (kind == VH_WORLD_PEDS && items == 0 && player.valid()) {
                const Vector3 p = ENTITY::GET_ENTITY_COORDS(player, TRUE);
                const float dx = p.x - query_center.x, dy = p.y - query_center.y;
                const float dz = p.z - query_center.z;
                if (dx * dx + dy * dy + dz * dz < query_radius * query_radius)
                    use_pool = true;
            }
        }
        ITEMSET::DESTROY_ITEMSET(itemset);
    } else if (itemset) ITEMSET::DESTROY_ITEMSET(itemset);
    const int index = kind - VH_WORLD_PEDS;
    if (!nearby_logged[index]) {
        nearby_logged[index] = true;
        char message[120];
        std::snprintf(message, sizeof(message),
            "TornadoPhysics 0.2.13 nearby kind %d: query %d items %d converted %d%s",
            kind, returned, items, converted, use_pool ? " fallback" : "");
        logLine(message);
    }
    if (use_pool) {
        ++fallback_scans;
        pool.resize(max_pool);
        const int found = worldGetAll(kind, pool.data(), max_pool);
        if (found < 0) return ++failed_scans[index] < 10;
        for (int i = 0; i < std::min(found, max_pool); ++i) accept(pool[i]);
    }
    failed_scans[index] = 0;
    if (tracks.size() > max_tracked) {
        std::partial_sort(tracks.begin(), tracks.begin() + max_tracked,
                          tracks.end(), [](const Track& a, const Track& b) {
                              return a.distance2 < b.distance2;
                          });
        tracks.resize(max_tracked);
    } else {
        std::sort(tracks.begin(), tracks.end(), [](const Track& a, const Track& b) {
            return a.distance2 < b.distance2;
        });
    }
    return true;
}

Vector3 swirl_velocity(float dx, float dy, float z, float reach, float height,
                       float size_scale, int level) {
    const float r = std::hypot(dx, dy);
    const float t = std::clamp(z / height, 0.0f, 1.0f);
    const float strength = std::clamp(1.0f - 0.78f * r / reach, 0.17f, 1.0f);
    const float up = std::clamp((height - z) * 1.4f, -4.0f,
                                lift[level] * strength * size_scale);
    if (r < 0.05f) return {0.6f * size_scale, 0.0f, up};
    // Pull debris in at touchdown, then widen its orbit as it rises.
    // Limiting angular speed near the axis avoids slinging objects across it.
    const float orbit = reach * (0.15f + 0.29f * t * t);
    const float inward = std::clamp((r - orbit) * 1.9f, -reach * 0.3f, reach * 0.92f);
    const float around = std::min(r * (2.9f - 1.35f * t), swirl[level] * strength * size_scale);
    return {(-dy * around - dx * inward) / r, (dx * around - dy * inward) / r, up};
}

int lift_tracked() {
    distant_phase = (distant_phase + 1) % 3;
    const int level = state.intensity;
    const Entity player = PLAYER::PLAYER_PED_ID();
    const Entity player_vehicle = player.valid() ? PED::GET_VEHICLE_PED_IS_USING(player, FALSE) : Entity{};
    const ULONGLONG now = GetTickCount64();
    int held_count = 0;
    const float reach = radius[level] * state.size;
    const float outer_reach = reach * 1.4f;
    const float outer_reach2 = outer_reach * outer_reach;
    const float height = max_height[level] * state.size;
    const float top_z = state.center.z + height;
    const float size_scale = std::sqrt(state.size);
    for (size_t i = 0; i < tracks.size(); ++i) {
        // Nearby entities receive fresh velocity every frame. More distant
        // ones retain their velocity and get refreshed every third frame.
        const Track& entry = tracks[i];
        Entity e = entry.entity;
        if ((entry.kind == VH_WORLD_PEDS && !state.peds) ||
            (entry.kind == VH_WORLD_VEHICLES && !state.vehicles) ||
            (entry.kind == VH_WORLD_OBJECTS && !state.objects)) continue;
        if (e == player || e == player_vehicle) continue;
        if (magneto_holds(e, now)) {
            ++held_count;
            continue;
        }
        if (i >= 24 && static_cast<int>((i - 24) % 3) != distant_phase) {
            if (entry.kind==VH_WORLD_VEHICLES) lift_damage.keep(e);
            continue;
        }
        if (!ENTITY::DOES_ENTITY_EXIST(e)) continue;
        Vector3 p = ENTITY::GET_ENTITY_COORDS(e, TRUE);
        float dx = p.x - state.center.x, dy = p.y - state.center.y;
        const float distance2 = dx * dx + dy * dy;
        if (distance2 > outer_reach2 || p.z < state.center.z - 8 ||
            p.z > top_z + 10 || ENTITY::IS_ENTITY_DEAD(e)) continue;
        if (entry.kind==VH_WORLD_VEHICLES) {
            if (ENTITY::IS_ENTITY_A_MISSION_ENTITY(e)) continue;
            lift_damage.boost(e,state.deform_scale,set_car_scale);
        }
        ENTITY::SET_ENTITY_VELOCITY(e, swirl_velocity(dx, dy, p.z - state.center.z,
                                    reach, height, size_scale, level));
        if (entry.kind != VH_WORLD_PEDS)
            ENTITY::SET_ENTITY_ANGULAR_VELOCITY(e, Vector3{.5f, .5f, 2.0f});
    }
    lift_damage.finish(now,set_car_scale);
    return static_cast<int>(tracks.size()) - held_count;
}

void script_main() {
    logLine("TornadoPhysics 0.2.13 started");
    if (!eventSubscribe(module_handle, "jamie.tornado.state", on_state, nullptr))
        supported = false;
    // The optional Magneto sender may not be installed or active.
    eventSubscribe(module_handle, "jamie.magneto.held", on_magneto_held, nullptr);
    eventSubscribe(module_handle, "jamie.magneto.groupholds", on_magneto_group, nullptr);
    eventSubscribe(module_handle, "mods_reloading", on_mods_reloading, nullptr);
    unloadHandlerRegister(module_handle, [] {
        lift_damage.finish(GetTickCount64(),set_car_scale,true);
        stop_visuals();
    });
    for (;;) {
        ULONGLONG now = GetTickCount64();
        if (supported && !world_ready && now - last_probe >= 1000) {
            last_probe = now;
            pool.resize(max_pool);
            const int found = worldGetAll(probe_kind, pool.data(), max_pool);
            const unsigned bit = 1u << (probe_kind - VH_WORLD_PEDS);
            if (found >= 0) ready_mask |= bit;
            else ready_mask &= ~bit;
            probe_kind = probe_kind == VH_WORLD_OBJECTS ? VH_WORLD_PEDS : probe_kind + 1;
            if (ready_mask == 0x7) {
                world_ready = true;
                logLine("TornadoPhysics 0.2.13: world pools ready");
            }
        }
        if (now - last_status >= 1000) {
            last_status = now;
            eventEmit("jamie.tornado.status", !supported ? "\"unavailable\"" :
                world_ready ? "\"ready:0.2.13\"" : "\"warming\"");
        }
        if (supported && world_ready && state.active && now - last_state < 1000) {
            if (!timing_window) timing_window = now;
            if (weather_level != state.intensity) {
                weather_level = state.intensity;
                last_weather_check = 0;
            }
            if (!last_weather_check || now - last_weather_check >= 250) {
                last_weather_check = now;
                static constexpr const char* weather[] = {
                    "", "am_clear", "am_thunder_storm", "am_convection"
                };
                const uint32_t wanted = joaat32(weather[state.intensity]);
                if (static_cast<uint32_t>(MISC::GET_PREV_WEATHER_TYPE_HASH_NAME()) != wanted ||
                    static_cast<uint32_t>(MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME()) != wanted) {
                    MISC::SET_WEATHER_TYPE(wanted, TRUE, TRUE, FALSE, 0.0f, 2, FALSE);
                    ++weather_reassertions;
                }
            }
            auto started = Clock::now();
            visuals(now);
            visual_time.add(started);
            bool scan_ok = true;
            if (now - last_scan >= 130) {
                last_scan = now;
                started = Clock::now();
                scan_ok = scan();
                scan_time.add(started);
                if (!scan_ok) {
                    lift_damage.finish(now,set_car_scale,true);
                    tracks.clear();
                    world_ready = false;
                    ready_mask = 0;
                    last_probe = 0;
                    eventEmit("jamie.tornado.status", "\"unavailable\"");
                }
            }
            if (scan_ok) {
                started = Clock::now();
                const int count = lift_tracked();
                lift_time.add(started);
                if (now - last_scan < 17) {
                    char text[32];
                    std::snprintf(text, sizeof(text), "%d", count);
                    eventEmit("jamie.tornado.count", text);
                }
            }
            if (now - timing_window >= 10000) {
                char message[240];
                std::snprintf(message, sizeof(message),
                    "TornadoPhysics 0.2.13 timing ms: scan %.2f avg %.2f max (%d, %d pool fallback), lift %.2f avg %.2f max (%d), visuals %.2f avg %.2f max (%d), weather %d reassert",
                    scan_time.average_ms(), scan_time.maximum_ms(), scan_time.calls,
                    fallback_scans,
                    lift_time.average_ms(), lift_time.maximum_ms(), lift_time.calls,
                    visual_time.average_ms(), visual_time.maximum_ms(), visual_time.calls,
                    weather_reassertions);
                logLine(message);
                scan_time = {}; lift_time = {}; visual_time = {};
                fallback_scans = 0;
                weather_reassertions = 0;
                timing_window = now;
            }
        } else {
            lift_damage.finish(now,set_car_scale,true);
            tracks.clear();
            failed_scans.fill(0);
            stop_visuals();
            last_lightning = 0;
            weather_level = 0;
            last_weather_check = 0;
            weather_reassertions = 0;
            timing_window = 0;
        }
        WAIT(0);
    }
}
}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        module_handle = module;
        scriptRegister(module, script_main);
    } else if (reason == DLL_PROCESS_DETACH) {
        scriptUnregister(module);
    }
    return TRUE;
}
