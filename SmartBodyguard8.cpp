#include "script.h"
#include "natives.h"
#include "main.h"
#include <windows.h>
#include <vector>
#include <cmath>
#include <cstdlib>

struct Guard { Ped ped; };

static std::vector<Guard> g_guards;
static std::vector<Vehicle> g_chaseCars;
static bool g_initialized = false;
static DWORD g_startTime = 0;
static DWORD g_lastEnemyScan = 0;
static DWORD g_lastMaintain = 0;
static DWORD g_lastChaseTask = 0;
static DWORD g_lastFollowWarp = 0;
static DWORD g_lastVehManage = 0;
static Vehicle g_lastPlayerVeh = 0;

static const int SQUAD_SIZE = 8;

static bool IsGuard(Ped p) {
    for (size_t i = 0; i < g_guards.size(); ++i)
        if (g_guards[i].ped == p) return true;
    return false;
}

static float Dist3(Vector3 a, Vector3 b) {
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return sqrtf(dx*dx + dy*dy + dz*dz);
}

static void WarpGuardToPlayer(Ped guard, Ped playerPed, int idx) {
    Vector3 pos = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(
        playerPed,
        (float)((idx % 4) - 1.5f) * 1.2f,
        -2.0f - (float)(idx / 4) * 1.4f,
        0.0f
    );
    ENTITY::SET_ENTITY_COORDS(guard, pos.x, pos.y, pos.z, false, false, false, true);
}

static void SetupGuard(Ped ped, Ped playerPed, Player playerId) {
    PED::SET_PED_MAX_HEALTH(ped, 10000);
    ENTITY::SET_ENTITY_HEALTH(ped, 10000, 0);
    PED::SET_PED_ARMOUR(ped, 100);
    ENTITY::SET_ENTITY_INVINCIBLE(ped, true);
    PED::SET_PED_CAN_RAGDOLL(ped, false);
    PED::SET_PED_SUFFERS_CRITICAL_HITS(ped, false);
    PED::SET_PED_DIES_WHEN_INJURED(ped, false);
    PED::SET_PED_ACCURACY(ped, 100);
    PED::SET_PED_COMBAT_ABILITY(ped, 2);
    PED::SET_PED_COMBAT_RANGE(ped, 2);
    PED::SET_PED_COMBAT_MOVEMENT(ped, 2);
    PED::SET_PED_FLEE_ATTRIBUTES(ped, 0, false);
    PED::SET_PED_COMBAT_ATTRIBUTES(ped, 46, true);
    PED::SET_PED_COMBAT_ATTRIBUTES(ped, 1, true);
    PED::SET_PED_COMBAT_ATTRIBUTES(ped, 5, true);
    PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(ped, true);
    PED::SET_PED_CAN_BE_TARGETTED(ped, false);
    PED::SET_PED_CAN_BE_TARGETTED_BY_PLAYER(ped, playerId, false);
    PED::SET_CAN_ATTACK_FRIENDLY(ped, false, false);

    Hash rel = PED::GET_PED_RELATIONSHIP_GROUP_HASH(playerPed);
    PED::SET_PED_RELATIONSHIP_GROUP_HASH(ped, rel);

    int group = PLAYER::GET_PLAYER_GROUP(playerId);
    PED::SET_PED_AS_GROUP_MEMBER(ped, group);

    char wname[] = "WEAPON_CARBINERIFLE";
    Hash wh = MISC::GET_HASH_KEY(wname);
    WEAPON::GIVE_WEAPON_TO_PED(ped, wh, 9999, false, true);
    WEAPON::SET_CURRENT_PED_WEAPON(ped, wh, true);
}

static bool SpawnGuard(Ped playerPed, Player playerId, int idx) {
    char mname[] = "s_m_y_swat_01";
    Hash mh = MISC::GET_HASH_KEY(mname);
    if (!STREAMING::IS_MODEL_IN_CDIMAGE(mh) || !STREAMING::IS_MODEL_VALID(mh)) {
        char m2[] = "s_m_m_highsec_01";
        mh = MISC::GET_HASH_KEY(m2);
    }
    if (!STREAMING::HAS_MODEL_LOADED(mh)) {
        STREAMING::REQUEST_MODEL(mh);
        return false;
    }

    Vector3 pos = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(
        playerPed,
        (float)((idx % 4) - 1.5f) * 1.2f,
        -2.0f - (float)(idx / 4) * 1.4f,
        0.0f
    );
    float heading = ENTITY::GET_ENTITY_HEADING(playerPed);

    Ped ped = PED::CREATE_PED(4, mh, pos.x, pos.y, pos.z, heading, false, false);
    STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED(mh);
    if (!ENTITY::DOES_ENTITY_EXIST(ped)) return false;

    SetupGuard(ped, playerPed, playerId);
    Guard g; g.ped = ped;
    g_guards.push_back(g);
    return true;
}

static void EnsureGuards(Ped playerPed, Player playerId) {
    for (int i = (int)g_guards.size() - 1; i >= 0; --i) {
        Ped p = g_guards[i].ped;
        if (!ENTITY::DOES_ENTITY_EXIST(p) || PED::IS_PED_DEAD_OR_DYING(p, true)) {
            g_guards.erase(g_guards.begin() + i);
        }
    }
    if ((int)g_guards.size() < SQUAD_SIZE) {
        SpawnGuard(playerPed, playerId, (int)g_guards.size());
    }
}

static void MaintainGuards(Ped playerPed, Player playerId) {
    int group = PLAYER::GET_PLAYER_GROUP(playerId);
    Hash rel = PED::GET_PED_RELATIONSHIP_GROUP_HASH(playerPed);
    for (size_t i = 0; i < g_guards.size(); ++i) {
        Ped p = g_guards[i].ped;
        if (!ENTITY::DOES_ENTITY_EXIST(p)) continue;
        ENTITY::SET_ENTITY_INVINCIBLE(p, true);
        PED::SET_PED_MAX_HEALTH(p, 10000);
        if (ENTITY::GET_ENTITY_HEALTH(p) < 9000)
            ENTITY::SET_ENTITY_HEALTH(p, 10000, 0);
        PED::SET_PED_ARMOUR(p, 100);
        PED::SET_PED_DIES_WHEN_INJURED(p, false);
        PED::SET_PED_SUFFERS_CRITICAL_HITS(p, false);
        PED::SET_CAN_ATTACK_FRIENDLY(p, false, false);
        PED::SET_PED_RELATIONSHIP_GROUP_HASH(p, rel);
        PED::SET_PED_AS_GROUP_MEMBER(p, group);
    }
}

static void CleanupChaseCars(Ped playerPed) {
    for (size_t c = 0; c < g_chaseCars.size(); ++c) {
        Vehicle veh = g_chaseCars[c];
        if (ENTITY::DOES_ENTITY_EXIST(veh)) {
            for (size_t i = 0; i < g_guards.size(); ++i) {
                Ped gp = g_guards[i].ped;
                if (ENTITY::DOES_ENTITY_EXIST(gp) && PED::IS_PED_IN_VEHICLE(gp, veh, false)) {
                    WarpGuardToPlayer(gp, playerPed, (int)i);
                }
            }
            VEHICLE::DELETE_VEHICLE(&veh);
        }
    }
    g_chaseCars.clear();
}

static Vehicle SpawnChaseCar(Ped playerPed, Vehicle playerVeh) {
    char mname[] = "KURUMA2";
    Hash mh = MISC::GET_HASH_KEY(mname);
    if (!STREAMING::IS_MODEL_VALID(mh)) return 0;
    if (!STREAMING::HAS_MODEL_LOADED(mh)) {
        STREAMING::REQUEST_MODEL(mh);
        return 0;
    }

    Vector3 pos = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(playerVeh, 4.0f, -8.0f, 0.0f);
    float heading = ENTITY::GET_ENTITY_HEADING(playerVeh);
    Vehicle veh = VEHICLE::CREATE_VEHICLE(mh, pos.x, pos.y, pos.z, heading, false, false, false);
    STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED(mh);
    if (!ENTITY::DOES_ENTITY_EXIST(veh)) return 0;

    VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY(veh);
    VEHICLE::SET_VEHICLE_ENGINE_ON(veh, true, true, false);
    ENTITY::SET_ENTITY_INVINCIBLE(veh, true);
    return veh;
}

static void ManageVehicle(Ped playerPed, Vehicle playerVeh, DWORD now) {
    for (int i = (int)g_chaseCars.size() - 1; i >= 0; --i) {
        if (!ENTITY::DOES_ENTITY_EXIST(g_chaseCars[i])) {
            g_chaseCars.erase(g_chaseCars.begin() + i);
        }
    }

    int maxP = VEHICLE::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(playerVeh);
    for (int seat = 0; seat < maxP; ++seat) {
        if (!VEHICLE::IS_VEHICLE_SEAT_FREE(playerVeh, seat)) continue;
        for (size_t i = 0; i < g_guards.size(); ++i) {
            Ped gp = g_guards[i].ped;
            if (!ENTITY::DOES_ENTITY_EXIST(gp)) continue;
            if (PED::IS_PED_IN_ANY_VEHICLE(gp, false)) continue;
            PED::SET_PED_INTO_VEHICLE(gp, playerVeh, seat);
            break;
        }
    }

    for (size_t i = 0; i < g_guards.size(); ++i) {
        Ped gp = g_guards[i].ped;
        if (!ENTITY::DOES_ENTITY_EXIST(gp)) continue;
        if (PED::IS_PED_IN_VEHICLE(gp, playerVeh, false)) continue;

        bool inChase = false;
        for (size_t c = 0; c < g_chaseCars.size(); ++c) {
            if (ENTITY::DOES_ENTITY_EXIST(g_chaseCars[c]) &&
                PED::IS_PED_IN_VEHICLE(gp, g_chaseCars[c], false)) {
                inChase = true; break;
            }
        }
        if (inChase) continue;

        if (PED::IS_PED_IN_ANY_VEHICLE(gp, false)) {
            WarpGuardToPlayer(gp, playerPed, (int)i);
            continue;
        }

        bool placed = false;
        for (size_t c = 0; c < g_chaseCars.size(); ++c) {
            Vehicle cc = g_chaseCars[c];
            if (!ENTITY::DOES_ENTITY_EXIST(cc)) continue;
            int mp = VEHICLE::GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(cc);
            for (int s = 0; s < mp; ++s) {
                if (VEHICLE::IS_VEHICLE_SEAT_FREE(cc, s)) {
                    PED::SET_PED_INTO_VEHICLE(gp, cc, s);
                    placed = true;
                    break;
                }
            }
            if (placed) break;
        }

        if (!placed) {
            Vehicle car = SpawnChaseCar(playerPed, playerVeh);
            if (car != 0) {
                PED::SET_PED_INTO_VEHICLE(gp, car, -1);
                g_chaseCars.push_back(car);
            }
        }
    }

    if (now - g_lastChaseTask > 1200) {
        g_lastChaseTask = now;
        for (size_t c = 0; c < g_chaseCars.size(); ++c) {
            Vehicle cc = g_chaseCars[c];
            if (!ENTITY::DOES_ENTITY_EXIST(cc)) continue;
            Ped driver = VEHICLE::GET_PED_IN_VEHICLE_SEAT(cc, -1);
            if (driver == 0 || !ENTITY::DOES_ENTITY_EXIST(driver)) {
                for (size_t i = 0; i < g_guards.size(); ++i) {
                    Ped gp = g_guards[i].ped;
                    if (ENTITY::DOES_ENTITY_EXIST(gp) && !PED::IS_PED_IN_ANY_VEHICLE(gp, false)) {
                        PED::SET_PED_INTO_VEHICLE(gp, cc, -1);
                        driver = gp;
                        break;
                    }
                }
            }
            if (driver != 0 && ENTITY::DOES_ENTITY_EXIST(driver)) {
                AI::TASK_VEHICLE_ESCORT(driver, cc, playerVeh, -1, 30.0f, 1074528293, 10.0f, 0.0f);
            }
        }
    }
}

static void ScanEnemies(Ped playerPed) {
    int peds[256];
    int count = PED::GET_PED_NEARBY_PEDS(playerPed, peds, -1);
    Vector3 ppos = ENTITY::GET_ENTITY_COORDS(playerPed, true);

    std::vector<Ped> hostiles;
    for (int i = 0; i < count && (int)hostiles.size() < 32; ++i) {
        Ped p = peds[i];
        if (p == playerPed) continue;
        if (!ENTITY::DOES_ENTITY_EXIST(p)) continue;
        if (PED::IS_PED_DEAD_OR_DYING(p, true)) continue;
        if (IsGuard(p)) continue;

        Vector3 pos = ENTITY::GET_ENTITY_COORDS(p, true);
        if (Dist3(pos, ppos) > 80.0f) continue;

        bool hostile = false;
        int rel = PED::GET_RELATIONSHIP_BETWEEN_PEDS(p, playerPed);
        if (rel >= 4) hostile = true;
        if (PED::IS_PED_IN_COMBAT(p, playerPed)) hostile = true;
        if (PED::IS_PED_IN_COMBAT(playerPed, p)) hostile = true;
        if (PED::IS_PED_SHOOTING(p)) hostile = true;
        if (!hostile) continue;

        hostiles.push_back(p);
    }
    if (hostiles.empty()) return;

    for (size_t i = 0; i < g_guards.size(); ++i) {
        Ped gp = g_guards[i].ped;
        if (!ENTITY::DOES_ENTITY_EXIST(gp)) continue;

        bool isDriver = false;
        for (size_t c = 0; c < g_chaseCars.size(); ++c) {
            Vehicle cc = g_chaseCars[c];
            if (ENTITY::DOES_ENTITY_EXIST(cc) && VEHICLE::GET_PED_IN_VEHICLE_SEAT(cc, -1) == gp) {
                isDriver = true; break;
            }
        }
        if (isDriver) continue;

        bool busy = false;
        for (size_t h = 0; h < hostiles.size(); ++h) {
            if (PED::IS_PED_IN_COMBAT(gp, hostiles[h])) { busy = true; break; }
        }
        if (busy) continue;

        Vector3 gpos = ENTITY::GET_ENTITY_COORDS(gp, true);
        Ped best = 0; float bestD = 9999.0f;
        for (size_t h = 0; h < hostiles.size(); ++h) {
            Vector3 epos = ENTITY::GET_ENTITY_COORDS(hostiles[h], true);
            float d = Dist3(gpos, epos);
            if (d < bestD) { bestD = d; best = hostiles[h]; }
        }
        if (best != 0) AI::TASK_COMBAT_PED(gp, best, 0, 16);
    }
}

static void FollowOnFoot(Ped playerPed, Player playerId, DWORD now) {
    if (now - g_lastFollowWarp < 500) return;
    g_lastFollowWarp = now;

    int group = PLAYER::GET_PLAYER_GROUP(playerId);
    Vector3 ppos = ENTITY::GET_ENTITY_COORDS(playerPed, true);

    for (size_t i = 0; i < g_guards.size(); ++i) {
        Ped gp = g_guards[i].ped;
        if (!ENTITY::DOES_ENTITY_EXIST(gp)) continue;

        if (PED::IS_PED_IN_ANY_VEHICLE(gp, false)) {
            WarpGuardToPlayer(gp, playerPed, (int)i);
        }

        PED::SET_PED_AS_GROUP_MEMBER(gp, group);

        Vector3 gpos = ENTITY::GET_ENTITY_COORDS(gp, true);
        if (Dist3(gpos, ppos) > 30.0f) {
            WarpGuardToPlayer(gp, playerPed, (int)i);
        }
    }
}

void ScriptMain() {
    srand(GetTickCount());
    while (true) {
        DWORD now = GetTickCount();
        Player playerId = PLAYER::PLAYER_ID();
        Ped playerPed = PLAYER::PLAYER_PED_ID();

        if (!ENTITY::DOES_ENTITY_EXIST(playerPed) || !PLAYER::IS_PLAYER_PLAYING(playerId)) {
            WAIT(100);
            continue;
        }

        if (g_startTime == 0) g_startTime = now;
        if (!g_initialized) {
            if (now - g_startTime > 1500) g_initialized = true;
            WAIT(50);
            continue;
        }

        EnsureGuards(playerPed, playerId);

        if (now - g_lastMaintain > 900) {
            g_lastMaintain = now;
            MaintainGuards(playerPed, playerId);
        }

        Vehicle playerVeh = PED::IS_PED_IN_ANY_VEHICLE(playerPed, false)
            ? PED::GET_VEHICLE_PED_IS_IN(playerPed, false)
            : 0;

        if (playerVeh != g_lastPlayerVeh) {
            if (playerVeh == 0) CleanupChaseCars(playerPed);
            g_lastPlayerVeh = playerVeh;
        }

        if (playerVeh != 0) {
            if (now - g_lastVehManage > 450) {
                g_lastVehManage = now;
                ManageVehicle(playerPed, playerVeh, now);
            }
        } else {
            if (!g_chaseCars.empty()) CleanupChaseCars(playerPed);
            FollowOnFoot(playerPed, playerId, now);
        }

        if (now - g_lastEnemyScan > 400) {
            g_lastEnemyScan = now;
            ScanEnemies(playerPed);
        }

        WAIT(0);
    }
}

BOOL APIENTRY DllMain(HMODULE hInstance, DWORD reason, LPVOID reserved) {
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        scriptRegister(hInstance, ScriptMain);
        break;
    case DLL_PROCESS_DETACH:
        scriptUnregister(hInstance);
        break;
    }
    return TRUE;
}
