#ifdef NDEBUG
#undef NDEBUG
#endif
#include "physics.cpp"
#include <cassert>
#include <string>

int main() {
    assert(joaat32("core") == 0xC27BFEA1u);
    assert(joaat32("am_convection") == 0xF54C62EEu);
    on_state("jamie.tornado.state", "\"1,3,1,0,1,10.000,20.000,5.000,2.5,1.8\"", nullptr);
    assert(state.active && state.intensity == 3 && state.peds &&
           !state.vehicles && state.objects && state.center.x == 10.0f &&
           state.center.y == 20.0f && state.center.z == 5.0f &&
           state.size == 2.5f && state.density == 1.8f);
    on_state("jamie.tornado.state", "\"1,4,1,1,1,0,0,0,1.0,1.0\"", nullptr);
    assert(state.intensity == 3);
    on_state("jamie.tornado.state", "\"1,3,1,1,1,0,0,0,99.0,1.0\"", nullptr);
    assert(state.size == 2.5f);
    on_state("jamie.tornado.state", "\"1,3,1,1,1,0,0,0,2.5,5.0\"", nullptr);
    assert(state.density == 1.8f);
    Entity held{};
    assert(parse_magneto_held("\"0123456789abcdef,fedcba9876543210\"", held));
    assert(held.a == 0x0123456789abcdefull && held.b == 0xfedcba9876543210ull);
    assert(!parse_magneto_held("\"0,0\"", held));
    assert(!parse_magneto_held("\"0000000000000000,0000000000000000\"", held));
    assert(!parse_magneto_held("\"0123456789abcdef,ggdcba9876543210\"", held));
    on_magneto_held("jamie.magneto.held",
        "\"0123456789abcdef,fedcba9876543210\"", nullptr);
    const Entity other{0x0123456789abcdefull, 0x1111111111111111ull};
    assert(magneto_held == held && last_magneto_held != 0);
    assert(magneto_holds(held, last_magneto_held));
    assert(magneto_holds(held, last_magneto_held + 549));
    assert(!magneto_holds(other, last_magneto_held + 100));
    assert(!magneto_holds(held, last_magneto_held + 551));
    on_magneto_held("jamie.magneto.held", "\"bad\"", nullptr);
    assert(magneto_held == held);
    on_mods_reloading("mods_reloading", "{}", nullptr);
    assert(!magneto_holds(held, GetTickCount64()));
    int changes=0;
    float held_scale=1,other_scale=1;
    auto record=[&](Entity e,float value) {
        assert(e==held || e==other);
        ++changes;
        (e==held ? held_scale : other_scale)=value;
    };
    lift_damage.boost(held,18,record);
    lift_damage.boost(other,8,record);
    lift_damage.finish(GetTickCount64(),record);
    assert(changes==2 && held_scale==18 && other_scale==8);
    lift_damage.keep(other);
    lift_damage.boost(held,18,record);
    lift_damage.finish(GetTickCount64(),record);
    assert(changes==2);
    on_magneto_held("jamie.magneto.held","\"0123456789abcdef,fedcba9876543210\"",nullptr);
    lift_damage.finish(GetTickCount64(),record);
    assert(changes==3 && other_scale==1 && held_scale==18 && lift_damage.count==0);
    lift_damage.boost(other,12,record);
    assert(other_scale==12);
    lift_damage.finish(GetTickCount64(),record,true);
    assert(other_scale==1 && lift_damage.count==0);
    constexpr auto group_event = "jamie.magneto.groupholds";
    constexpr auto pair = "\"0123456789ABCDEFFedcba98765432100123456789abcdef1111111111111111\"";
    MagnetoGroup parsed{};
    assert(!parse_magneto_group(nullptr, parsed));
    assert(!parse_magneto_group("", parsed));
    assert(!parse_magneto_group("\"0\"", parsed));
    assert(!parse_magneto_group("\"0123456789abcdef,fedcba9876543210\"", parsed));
    assert(!parse_magneto_group("\"00000000000000000000000000000000\"", parsed));
    assert(!parse_magneto_group("\"0123456789abcdef1111111111111111x", parsed));
    assert(parse_magneto_group(pair, parsed) && parsed.count == 2);
    assert(parsed.held[0] == other && parsed.held[1] == held);
    std::string full = "\"";
    for (unsigned i = 32; i > 0; --i) {
        char handle[33];
        std::snprintf(handle, sizeof(handle), "%016X%016X", i, 0u);
        full += handle;
    }
    full += '"';
    assert(parse_magneto_group(full.c_str(), parsed) && parsed.count == 32);
    parsed.renewed = 1200;
    for (unsigned i = 1; i <= 32; ++i) {
        assert(parsed.contains(Entity{i,0}, 1850));
        assert(!parsed.contains(Entity{i,1}, 1850));
        assert(!parsed.contains(Entity{i,0}, 1851));
    }
    assert(!parsed.contains(Entity{1,0}, 1199));
    full.insert(1, "0123456789abcdef1111111111111111");
    assert(!parse_magneto_group(full.c_str(), parsed));
    assert(parsed.count == 32 && parsed.renewed == 1200);

    // Group and single holds expire independently. Neither may restore the
    // deformation scale after Magneto takes over a tracked vehicle.
    on_mods_reloading("mods_reloading", "{}", nullptr);
    lift_damage.boost(held,25,record);
    lift_damage.boost(other,16,record);
    assert(lift_damage.count==2);
    on_magneto_group(group_event, pair, nullptr);
    const auto renewed = magneto_group.renewed;
    assert(renewed && magneto_holds(held, renewed) && magneto_holds(other, renewed));
    assert(!magneto_holds(Entity{other.a, 1}, renewed));
    assert(magneto_holds(other, renewed+650) && !magneto_holds(other, renewed+651));
    assert(lift_damage.count==0);
    lift_damage.finish(renewed, record, true);
    assert(held_scale==25 && other_scale==16);
    on_magneto_group(group_event,
        "\"0123456789abcdef11111111111111110123456789abcdef111111111111111x\"", nullptr);
    assert(magneto_group.count==2 && magneto_group.renewed==renewed);
    on_magneto_group(group_event, "\"0123456789abcdef1111111111111111\"", nullptr);
    assert(magneto_group.count==1 && !magneto_holds(held, magneto_group.renewed));
    on_magneto_held("jamie.magneto.held","\"0123456789abcdef,fedcba9876543210\"",nullptr);
    assert(magneto_holds(held, last_magneto_held) && magneto_holds(other, last_magneto_held));
    on_magneto_group(group_event, "\"\"", nullptr);
    assert(magneto_group.count==0 && !magneto_holds(other, last_magneto_held));
    assert(magneto_holds(held, last_magneto_held));
    on_magneto_group(group_event, pair, nullptr);
    on_mods_reloading("mods_reloading", "{}", nullptr);
    assert(magneto_group.count==0 && !last_magneto_held);
    assert(state.height_scale == 1.5f);
    on_state("jamie.tornado.state", "\"1,3,1,0,1,10,20,5,2.5,1.8,2.6,0\"", nullptr);
    assert(state.height_scale == 2.6f);
    on_state("jamie.tornado.state", "\"1,3,1,0,1,10,20,5,2.5,1.8,4.0,1\"", nullptr);
    assert(state.height_scale == 2.6f);
    static_assert(fx.size() == 72 && core_count == 30 && strand_count == 3 && veil_count == 27);
    static_assert(bank_count == 8 && cap_count == 3 && dust_count == 4);
    for (const bool optional_assets : {false, true}) {
        int factory = 0, clouds = 0, plane = 0, heli = 0, prop = 0, dust = 0;
        auto start = [&](const char* name, const Plume&, const char* alt) {
            if (alt && !optional_assets) return 0;
            if (!std::strcmp(name,"ent_amb_smoke_factory_stack_thick_lrg")) ++factory;
            else if (!std::strcmp(name,"env_cloud")) ++clouds;
            else if (!std::strcmp(name,"veh_engine_smoke_plane")) ++plane;
            else if (!std::strcmp(name,"veh_engine_smoke_heli")) ++heli;
            else if (!std::strcmp(name,"veh_engine_smoke_plane_prop")) ++prop;
            else if (!std::strcmp(name,"ent_amb_wind_dust_lrg") ||
                     !std::strcmp(name,"veh_air_downwash_dirt")) ++dust;
            else assert(false);
            return 1;
        };
        for (size_t i = 0; i < fx.size(); ++i) {
            bool fallback = false;
            assert(start_plume(i, {}, fallback, start));
            assert(fallback == (!optional_assets &&
                (factory_plume(i) || (i >= cap_begin && i < dust_begin))));
        }
        assert(factory == (optional_assets ? 6 : 0) && clouds == (optional_assets ? 3 : 0));
        assert(plane == 24 && heli <= 24 && prop <= 24 && dust == 4);
        assert(plane + heli + prop + factory + clouds + dust == 72);
    }
    assert(smoke_colour(0).x < smoke_colour(core_count).x);
    assert(smoke_colour(core_count).x < smoke_colour(core_count+1).x);
    assert(smoke_colour(core_count+1).x < smoke_colour(core_count+2).x);
    assert(smoke_colour(bank_begin).x != smoke_colour(bank_begin+1).x);
    on_state("jamie.tornado.state", "\"1,3,1,0,1,10,20,5,2.5,1.8,1.5,1,65,0\"", nullptr);
    assert(!state.bright);
    assert(state.deform_scale==1);
    on_state("jamie.tornado.state", "\"1,3,1,1,1,10,20,5,2.5,1.8,1.5,1,65,0,64\"", nullptr);
    assert(state.deform_scale==64);
    on_state("jamie.tornado.state", "\"1,3,1,1,1,10,20,5,2.5,1.8,1.5,1,65,0,65\"", nullptr);
    assert(state.deform_scale==64);
    on_state("jamie.tornado.state", "\"1,3,1,1,1,10,20,5,2.5,1.8,3.0,0,0,1,18\"", nullptr);
    assert(state.bright && state.deform_scale==18 && state.height_scale==3.0f);
    for (int step = 0; step < 600; ++step) {
        const float time = step * 0.05f;
        for (size_t i = 0; i < fx.size(); ++i) {
            const auto p = plume_at(i, time, 14, 31.8f, 1.4f);
            assert(std::isfinite(p.at.x) && std::isfinite(p.at.y) &&
                   std::isfinite(p.at.z) && p.scale > 0 && p.alpha > 0 && p.alpha <= 1);
            const auto t = (p.at.z - state.center.z) / 31.8f;
            if (i < cap_begin) {
                assert(t > 0 && t < 1);
                if (i == 0) assert(t < 0.035f);
                if (i == core_count - 1) assert(t > 0.94f);
                if (i > 0 && i < core_count) {
                    const auto prev = plume_at(i-1, time, 14, 31.8f, 1.4f);
                    const float sep = std::hypot(p.at.x - prev.at.x, p.at.y - prev.at.y,
                                                 p.at.z - prev.at.z);
                    assert(p.at.z > prev.at.z && p.scale > prev.scale);
                    // No clumping into bands. Separation is bounded in 3D,
                    // so it remains bounded for projections around the axis.
                    assert(sep < 0.55f * (prev.scale + p.scale));
                }
                const auto next = plume_at(i, time + 0.01f, 14, 31.8f, 1.4f);
                assert(std::hypot(next.at.x - p.at.x, next.at.y - p.at.y) < 0.35f);
                if (i >= core_count && i < bank_begin) {
                    // Every three consecutive strands surround the center.
                    // Compute each azimuth relative to the local bending axis.
                    const auto axis = world_axis(state.center,31.8f,14,time,t);
                    const float dx=p.at.x-axis.x, dy=p.at.y-axis.y;
                    assert(std::hypot(dx,dy)>2.0f && std::hypot(dx,dy)<18.0f);
                    const auto adjacent = plume_at((i-core_count)%strand_count==2 ? i-2 : i+1,
                                                   time,14,31.8f,1.4f);
                    const float near_t=(adjacent.at.z-state.center.z)/31.8f;
                    const auto near_axis=world_axis(state.center,31.8f,14,time,near_t);
                    const float ex=adjacent.at.x-near_axis.x, ey=adjacent.at.y-near_axis.y;
                    assert(dx*ey-dy*ex>0 && dx*ex+dy*ey<0);
                }
                if (i >= bank_begin) {
                    const auto large=plume_at(i,time,42,286.2f,4.8f);
                    const auto short_funnel=plume_at(i,time,42,76.32f,4.8f);
                    const float rise=large.at.z-state.center.z;
                    assert(rise>0.15f && rise<2.67f);
                    assert(std::abs(large.at.z-short_funnel.at.z)<0.001f);
                }
            } else if (i < dust_begin) assert(t > 0.85f && t < 1.03f);
            else assert(t > 0 && t < 0.04f);
            if (i == 0 || i >= dust_begin) {
                const auto large = plume_at(i, time, 42, 286.2f, 4.8f);
                const float rise = large.at.z - state.center.z;
                assert(rise > 0 && rise < (i == 0 ? 0.52f : 0.26f));
            }
        }
        const auto foot = plume_at(1, time, 14, 36, 1.4f);
        const auto top = plume_at(core_count-1, time, 14, 36, 1.4f);
        assert(top.scale > foot.scale);
        // Maximum stretch and minimum thickness are the worst case for
        // gaps. Account for the alternating update cadence at 30 FPS.
        for (const float size : {0.5f, 1.0f, 3.0f}) {
            const float scale = size*(0.92f + 0.7f*0.34f);
            auto prev = plume_at(0, time, 14*size, 95.4f*size, scale);
            for (int i = 1; i < core_count; ++i) {
                const auto p = plume_at(i, time + (i % 2)/30.0f, 14*size, 95.4f*size, scale);
                const float spacing = std::sqrt(distance_squared(prev.at,p.at));
                assert(p.at.z > prev.at.z && spacing < 0.55f*(prev.scale+p.scale));
                prev = p;
            }
        }
    }
    const auto first = plume_at(core_count + 3, 0, 14, 31.8f, 1.4f);
    const auto later = plume_at(core_count + 3, 0.4f, 14, 31.8f, 1.4f);
    assert(std::hypot(first.at.x - later.at.x, first.at.y - later.at.y) > 0.5f);
    for (int level = 1; level <= 3; ++level) {
        const float reach = radius[level], height = max_height[level];
        auto v = swirl_velocity(reach, 0, 0, reach, height, 1, level);
        assert(v.x < 0 && v.y > 0 && v.z > 0);
        v = swirl_velocity(0, 0, 0, reach, height, 1, level);
        assert(std::isfinite(v.x) && v.z > 0);
        v = swirl_velocity(0, reach, height + 1, reach, height, 1, level);
        assert(v.x < 0 && v.y < 0 && v.z < 0);
    }
    std::puts("Tornado protocol, single/group Magneto exclusion, 72 emitters, smoke coverage, rotation and lift checks passed");
    return 0;
}
