// Optional ViceHook script for the Ocean Beach benchmark. See docs/city-benchmark.md.
#include <windows.h>
#include <cmath>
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

// Ocean Beach landmarks from GTA VI Landmarks Data (gtadb.org, CC BY 4.0).
// The streamed road node provides the actual three-dimensional position.
static constexpr Vector3 south{1965.9f,-292.3f,0};
static constexpr Vector3 north{1813.8f,1305.5f,0};
static constexpr uint64_t coquette = 0x96F79E5E3405B7E9ull;

static float distance(Vector3 a, Vector3 b) {
    return std::hypot(a.x-b.x,a.y-b.y);
}

static bool road(Vector3 landmark, Vector3& node, float& heading) {
    STREAMING::SET_FOCUS_POS_AND_VEL(landmark,{});
    const auto until = GetTickCount64()+15000;
    bool ok = false;
    do {
        STREAMING::REQUEST_COLLISION_AT_COORD(landmark);
        WAIT(0);
        ok = (PATHFIND::GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(landmark,
            reinterpret_cast<Any>(&node),reinterpret_cast<Any>(&heading),1,3.f,FALSE) & 255)
            && std::isfinite(node.z) && distance(landmark,node)<150.f;
    } while (!ok && GetTickCount64()<until);
    STREAMING::CLEAR_FOCUS();
    return ok;
}

static bool drive(Moving begin) {
    const Ped ped = PLAYER::PLAYER_PED_ID();
    if (getGameVersion()!=1794606036 || !ped.valid() ||
        !(PLAYER::IS_PLAYER_PLAYING(PLAYER::GET_PLAYER_INDEX()) & 255)) {
        showNotification("City benchmark: load a save and enter the world first.");
        return false;
    }
    Vector3 start{}, target{};
    float heading{};
    if (!road(north,target,heading) || !road(south,start,heading)) {
        showNotification("City benchmark: could not resolve the Ocean Beach road.");
        return false;
    }
    // Model IDs in this build are 64-bit, including the streaming natives.
    vh::invoke<void>(0x9DB903CF05D701C5ull,coquette,FALSE);
    auto until = GetTickCount64()+15000;
    while (!(vh::invoke<uint64_t>(0x622A2E49ED7C4747ull,coquette)&255) && GetTickCount64()<until) WAIT(0);
    Vehicle car{};
    const bool spawned = (vh::invoke<uint64_t>(0x622A2E49ED7C4747ull,coquette)&255)
        && spawnVehicle(coquette,start,heading,&car) && car.valid();
    vh::invoke<void>(0xD742B065B5269106ull,coquette);
    if (!spawned) { showNotification("City benchmark: car unavailable."); return false; }
    PED::SET_PED_INTO_VEHICLE(ped,car,-1);
    until = GetTickCount64()+15000;
    bool ready = false;
    do {
        WAIT(0);
        ready = (PED::IS_PED_IN_VEHICLE(ped,car,FALSE,FALSE,FALSE)&255)
             && (ENTITY::HAS_COLLISION_LOADED_AROUND_ENTITY(car)&255);
    } while (!ready && GetTickCount64()<until);
    bool started=false, arrived=false;
    if (ready) {
        // This SDK declares the model argument as a 32-bit Hash. The title uses its full model key.
        vh::invoke<void>(0x9A6288581D5D55D0ull,ped,car,target,32.f,0,coquette,786603,6.f,0.f);
        until = GetTickCount64()+25000;
        while (GetTickCount64()<until) {
            WAIT(0);
            if (!(PED::IS_PED_IN_VEHICLE(ped,car,FALSE,FALSE,FALSE)&255)) break;
            const auto pos=ENTITY::GET_ENTITY_COORDS(car,TRUE);
            if (!started && ENTITY::GET_ENTITY_SPEED(car)>1.f && distance(pos,start)>2.f) {
                begin();
                started=true;
                until=GetTickCount64()+240000;
            }
            if (started && distance(pos,target)<15.f) { arrived=true; break; }
        }
        TASK::CLEAR_PED_TASKS(ped,FALSE,FALSE);
    }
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
            begin=moving;
            end=finished;
        }
        if (!begin) continue;
        const bool arrived=drive(begin);
        const int saved=end(arrived);
        showNotification(saved ? "Ocean Beach complete: results in data/benchmarks." :
                                 "City benchmark ended without a valid result.");
        std::lock_guard guard(request_lock);
        moving=nullptr;
        finished=nullptr;
    }
}

BOOL APIENTRY DllMain(HMODULE module,DWORD reason,LPVOID) {
    if (reason==DLL_PROCESS_ATTACH) { DisableThreadLibraryCalls(module); scriptRegister(module,script); }
    if (reason==DLL_PROCESS_DETACH) scriptUnregister(module);
    return TRUE;
}
