// Optional ViceHook script for the Ocean Beach benchmark. See docs/city-drive.md.
//
// The game streams collision and road nodes around the player, not around a focus point, so the player is moved
// to the start first (held frozen until the ground there has loaded) and only then is the road looked up. Moving
// only the streaming focus unloaded the player's surroundings and never resolved the distant road.
#include <windows.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include "natives.h"

using Moving = void (*)();
using Finished = int (*)(int);
static std::mutex request_lock;
static Moving moving;
static Finished finished;

extern "C" __declspec(dllexport) int CityDriveRequestV1(Moving begin, Finished end) {
    std::lock_guard guard(request_lock);
    if (moving || !begin || !end) return 0;
    moving = begin;
    finished = end;
    return 1;
}

// Ocean Beach landmarks from GTA VI Landmarks Data (gtadb.org, CC BY 4.0), south to north. The car drives through
// each in turn; each is snapped to its nearest road node once the car is close enough for that road to be loaded.
static constexpr Vector3 route[] = {
    {1965.9f, -292.3f, 0},   // start
    {1910.5f, 395.6f, 0},    // Shore Dr
    {1813.8f, 1305.5f, 0},   // finish
};
static constexpr int route_len = sizeof route / sizeof *route;
static constexpr uint64_t coquette = 0x96F79E5E3405B7E9ull;
static constexpr int drive_style = 786603;   // obeys traffic, keeps its lane
static constexpr float cruise = 32.f;        // m/s
static constexpr float snap_within = 180.f;  // road nodes are loaded around the car
static constexpr float pass_within = 25.f;   // an intermediate point is passed
static constexpr float arrive_within = 15.f;

static void log(const char* fmt, ...) {
    char line[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(line, sizeof line, fmt, args);
    va_end(args);
    logLine(line);
}

// The SDK declares model arguments as 32-bit hashes; this build's model natives take the full 64-bit key.
static void request_model(uint64_t key) { vh::invoke<void>(0x9DB903CF05D701C5ull, key, FALSE); }
static bool model_loaded(uint64_t key) { return (vh::invoke<uint64_t>(0x622A2E49ED7C4747ull, key) & 255) != 0; }
static void release_model(uint64_t key) { vh::invoke<void>(0xD742B065B5269106ull, key); }

static float flat(Vector3 a, Vector3 b) { return std::hypot(a.x - b.x, a.y - b.y); }
static bool yes(BOOL b) { return (b & 255) != 0; }

static bool ground_at(float x, float y, float* z) {
    alignas(16) float found[4]{}, normal[4]{};
    if (!yes(MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD(Vector3{x, y, 1000.f},
            reinterpret_cast<Any>(found), reinterpret_cast<Any>(normal))))
        return false;
    *z = found[0];
    return std::isfinite(*z);
}

// The game writes a full 16-byte vector and a full cell for the heading: buffers sized for that.
static bool road_node(Vector3 near_to, Vector3* node, float* heading) {
    alignas(16) float pos[8]{}, hdg[4]{};
    if (!yes(PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(near_to,
            reinterpret_cast<Any>(pos), reinterpret_cast<Any>(hdg), 1, 3.f, FALSE)))
        return false;
    const Vector3 n{pos[0], pos[1], pos[2]};
    if (!std::isfinite(n.x) || !std::isfinite(n.y) || !std::isfinite(n.z) || flat(near_to, n) > 150.f) return false;
    *node = n;
    if (heading) *heading = hdg[0];
    return true;
}

static void place(const Ped& ped, Vector3 at) { ENTITY::SET_ENTITY_COORDS(ped, at, FALSE, FALSE, FALSE, FALSE, -1.f); }

// Move the frozen player over (x, y) at a few heights until the ground's collision has streamed in, then put them on it.
static bool teleport_player(const Ped& ped, float x, float y, float* ground) {
    static constexpr float heights[] = {40.f, 140.f, 8.f, 280.f, 450.f};
    ENTITY::FREEZE_ENTITY_POSITION(ped, TRUE);
    const auto until = GetTickCount64() + 15000;
    bool found = false;
    while (!found && GetTickCount64() < until) {
        for (float h : heights) {
            const auto step = GetTickCount64() + 800;
            while (GetTickCount64() < step) {
                place(ped, Vector3{x, y, h});
                STREAMING::REQUEST_COLLISION_AT_COORD(Vector3{x, y, h});
                if (ground_at(x, y, ground)) { found = true; break; }
                WAIT(0);
            }
            if (found) break;
        }
    }
    if (!found) return false;
    // Held just above it until the game says the collision around the player has loaded.
    const auto settle = GetTickCount64() + 3000;
    do {
        place(ped, Vector3{x, y, *ground + 1.f});
        STREAMING::REQUEST_COLLISION_AT_COORD(Vector3{x, y, *ground});
        WAIT(0);
        float again;
        if (ground_at(x, y, &again) && std::fabs(again - *ground) > 0.3f) *ground = again;
    } while (!yes(ENTITY::HAS_COLLISION_LOADED_AROUND_ENTITY(ped)) && GetTickCount64() < settle);
    return true;
}

static void release_player(const Ped& ped) {
    ENTITY::FREEZE_ENTITY_POSITION(ped, FALSE);
    ENTITY::SET_ENTITY_VELOCITY(ped, Vector3{});
}

static void give_goal(const Ped& ped, const Vehicle& car, Vector3 to) {
    PED::SET_DRIVER_ABILITY(ped, 1.f);
    TASK::TASK_VEHICLE_DRIVE_TO_COORD(ped, car, to, cruise, 1, 0, drive_style, arrive_within * 0.5f, -1.f);
    TASK::SET_DRIVE_TASK_DRIVING_STYLE(ped, Hash(drive_style));
    TASK::SET_DRIVE_TASK_CRUISE_SPEED(ped, cruise);
}

static bool drive(Moving begin) {
    const Ped ped = PLAYER::PLAYER_PED_ID();
    if (getGameVersion() != 1794606036 || !ped.valid() || !yes(PLAYER::IS_PLAYER_PLAYING(PLAYER::GET_PLAYER_INDEX()))) {
        showNotification("City benchmark: load a save and enter the world first.");
        return false;
    }
    if (yes(PED::IS_PED_IN_ANY_VEHICLE(ped, FALSE, FALSE, FALSE))) {
        TASK::CLEAR_PED_TASKS_IMMEDIATELY(ped, FALSE, FALSE);
        WAIT(0);
    }

    showNotification("City benchmark: moving to Ocean Beach...");
    logLine("CityDrive: teleporting the player to the start");
    float ground = 0;
    if (!teleport_player(ped, route[0].x, route[0].y, &ground)) {
        release_player(ped);
        logLine("CityDrive: the ground at the start never loaded");
        showNotification("City benchmark: the start area did not load.");
        return false;
    }
    log("CityDrive: at the start, ground %.1f", ground);

    // Road nodes stream in with the player there now.
    Vector3 start{};
    float heading = 0;
    auto until = GetTickCount64() + 10000;
    bool have_road = false;
    while (!(have_road = road_node(Vector3{route[0].x, route[0].y, ground}, &start, &heading)) && GetTickCount64() < until)
        WAIT(0);
    if (!have_road) {
        release_player(ped);
        logLine("CityDrive: no road node at the start");
        showNotification("City benchmark: could not resolve the Ocean Beach road.");
        return false;
    }
    log("CityDrive: start road %.1f %.1f %.1f heading %.1f", start.x, start.y, start.z, heading);

    request_model(coquette);
    until = GetTickCount64() + 15000;
    while (!model_loaded(coquette) && GetTickCount64() < until) {
        WAIT(50);
        request_model(coquette);
    }
    Vehicle car{};
    const bool spawned = model_loaded(coquette) &&
        spawnVehicle(coquette, Vector3{start.x, start.y, start.z + 0.5f}, heading, &car) && car.valid();
    release_model(coquette);
    if (!spawned) {
        release_player(ped);
        logLine("CityDrive: the vehicle did not spawn");
        showNotification("City benchmark: car unavailable.");
        return false;
    }
    VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(car, FALSE, 0, FALSE);
    release_player(ped);
    PED::SET_PED_INTO_VEHICLE(ped, car, -1);
    until = GetTickCount64() + 15000;
    bool ready = false;
    do {
        WAIT(0);
        ready = yes(PED::IS_PED_IN_VEHICLE(ped, car, FALSE, FALSE, FALSE)) && yes(ENTITY::HAS_COLLISION_LOADED_AROUND_ENTITY(car));
    } while (!ready && GetTickCount64() < until);
    if (!ready) {
        logLine("CityDrive: the player was not seated");
        showNotification("City benchmark: could not seat the player.");
        ENTITY::SET_ENTITY_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&car));
        return false;
    }
    VEHICLE::SET_VEHICLE_ENGINE_ON(car, TRUE, TRUE, FALSE);

    int leg = 1;
    bool snapped = false;
    Vector3 target{route[leg].x, route[leg].y, start.z};
    give_goal(ped, car, target);
    logLine("CityDrive: AI drive assigned; waiting for movement");
    showNotification("City benchmark: driving the Ocean Beach route.");

    bool started = false, arrived = false;
    auto still_since = GetTickCount64();
    int retries = 0;
    until = GetTickCount64() + 30000;
    while (GetTickCount64() < until) {
        WAIT(0);
        if (!yes(PED::IS_PED_IN_VEHICLE(ped, car, FALSE, FALSE, FALSE)) || yes(PED::IS_PED_DEAD_OR_DYING(ped, TRUE))) {
            logLine("CityDrive: the player left the car");
            break;
        }
        const Vector3 pos = ENTITY::GET_ENTITY_COORDS(car, TRUE);
        const float speed = ENTITY::GET_ENTITY_SPEED(car);
        if (!started && speed > 1.f && flat(pos, start) > 2.f) {
            begin();
            logLine("CityDrive: vehicle moving; capture started");
            started = true;
            until = GetTickCount64() + 300000;
        }
        if (!snapped && flat(pos, route[leg]) < snap_within) {
            Vector3 node{};
            if (road_node(Vector3{route[leg].x, route[leg].y, pos.z}, &node, nullptr)) {
                target = node;
                snapped = true;
                give_goal(ped, car, target);
                log("CityDrive: waypoint %d snapped to %.1f %.1f %.1f", leg, node.x, node.y, node.z);
            }
        }
        const bool last = leg == route_len - 1;
        if (snapped && flat(pos, target) < (last ? arrive_within : pass_within)) {
            if (last) { arrived = started; break; }
            ++leg;
            snapped = false;
            target = Vector3{route[leg].x, route[leg].y, pos.z};
            give_goal(ped, car, target);
            log("CityDrive: passed waypoint %d", leg - 1);
        }
        // Standing still for long (not a red light): give the task again, a few times at most.
        if (speed > 0.5f) still_since = GetTickCount64();
        else if (GetTickCount64() - still_since > 30000) {
            if (++retries > 3) { logLine("CityDrive: the car stopped moving"); break; }
            log("CityDrive: standing still, task given again (%d)", retries);
            give_goal(ped, car, target);
            still_since = GetTickCount64();
        }
    }
    if (!started) logLine("CityDrive: the car never started moving");
    TASK::CLEAR_PED_TASKS(ped, FALSE, FALSE);
    ENTITY::SET_ENTITY_AS_NO_LONGER_NEEDED(reinterpret_cast<Any>(&car));
    return arrived;
}

static void script() {
    for (;;) {
        WAIT(0);
        Moving begin;
        Finished end;
        {
            std::lock_guard guard(request_lock);
            begin = moving;
            end = finished;
        }
        if (!begin) continue;
        logLine("CityDrive: request received");
        const bool arrived = drive(begin);
        const int saved = end(arrived);
        logLine(saved ? "CityDrive: results saved" : "CityDrive: run ended without a result");
        showNotification(saved ? "Ocean Beach complete: results in data/benchmarks." :
                                 "City benchmark ended without a valid result.");
        std::lock_guard guard(request_lock);
        moving = nullptr;
        finished = nullptr;
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(module); scriptRegister(module, script); }
    if (reason == DLL_PROCESS_DETACH) scriptUnregister(module);
    return TRUE;
}
