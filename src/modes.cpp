// SA.Randomizer - activation modes (see modes.h).
#include "modes.h"
#include "chaos.h"
#include "common.h"
#include "zones.h"
#include <cmath>
#include <cstdio>

namespace Modes {
namespace {

int   g_mode = M_Time;
wchar_t g_ini[MAX_PATH];
Rng   g_rng;
float g_rouletteMinutes = 2.0f;

const char* const ModeName[ModeCount] = {"time", "events", "contamination", "roulette", "sandbox"};
const char* const ModeHint[ModeCount] = {
    "the entropy rises with play time, zones start on their own",
    "your actions start the zones: crashes, shots, stars, falls, speed",
    "each area of the map has its entropy: it grows where you stay",
    "every few minutes pick a zone with 1 / 2 / 3",
    "nothing on its own: start zones from Tools (or F12)",
};

bool AutoZones(int m) { return m == M_Time || m == M_Contamination; }

void RiseWithTime(float dt, float& entropy, float speedMinutes) {
    if (speedMinutes <= 0.0f) return;
    entropy += dt * 100.0f / (speedMinutes * 60.0f);
    if (entropy > 100.0f) entropy = 100.0f;
}

uintptr_t Player() { return Mem<uintptr_t>(Addr::PlayerPed); }
uintptr_t PlayerVehicle(uintptr_t ped) { return (Mem<uint32_t>(ped + 0x46C) & 0x100) ? Mem<uintptr_t>(ped + 0x58C) : 0; }
bool PlayerPos(uintptr_t e, float& x, float& y) {
    const uintptr_t m = Mem<uintptr_t>(e + 0x14);   // CMatrix: position at +0x30, else CPlacement at +0x04
    x = m ? Mem<float>(m + 0x30) : Mem<float>(e + 0x04);
    y = m ? Mem<float>(m + 0x34) : Mem<float>(e + 0x08);
    return std::isfinite(x) && std::isfinite(y);
}

// ---- events ----------------------------------------------------------------------------------------------------
enum Ev { E_Crash, E_Hurt, E_Shots, E_Wanted, E_Fall, E_Speed, EvCount };
struct EvInfo { const char* name; float entropy; int zones[3]; };
const EvInfo EvTable[EvCount] = {
    {"CRASH", 4.0f, {Z_Vehicles, Z_Deform, Z_Physics}},
    {"HURT", 2.0f, {Z_Peds, Z_Weapons, Z_Hud}},
    {"SHOTS", 2.0f, {Z_Weapons, Z_Peds, Z_Audio}},
    {"WANTED", 5.0f, {Z_Traffic, Z_Peds, Z_Audio}},
    {"FALL", 4.0f, {Z_Physics, Z_Collision, Z_Camera}},
    {"SPEED", 3.0f, {Z_Camera, Z_Lod, Z_Visual}},
};
struct EvState {
    uintptr_t ped = 0, veh = 0;
    float vehHealth = -1, pedHealth = -1, fall = 0, speed = 0;
    int   slot = -1, ammo = -1, shots = 0, wanted = 0;
    bool  fell = false;
    float cool[EvCount] = {};
} g_ev;
const char* g_lastEvent = nullptr;
float g_lastEventAge = 0;

void Fire(int ev, float& entropy) {
    if (g_ev.cool[ev] > 0.0f) return;
    g_ev.cool[ev] = 10.0f;
    const EvInfo& info = EvTable[ev];
    entropy += info.entropy;
    if (entropy > 100.0f) entropy = 100.0f;
    const int z = Chaos::StartAmong(info.zones, 3, entropy * 0.01f);
    g_lastEvent = info.name;
    g_lastEventAge = 0.0f;
    Log("event %s: %s", info.name, z >= 0 ? ZoneLabel[z] : "no zone free");
}

void EventsTick(float dt, float& entropy) {
    entropy -= dt * 2.0f / 60.0f;   // calm play calms it down: 2 % a minute
    if (entropy < 0.0f) entropy = 0.0f;
    g_lastEventAge += dt;
    for (float& c : g_ev.cool) if (c > 0.0f) c -= dt;
    const uintptr_t ped = Player();
    if (!ped) return;
    if (ped != g_ev.ped) { g_ev = EvState{}; g_ev.ped = ped; }
    const uintptr_t veh = PlayerVehicle(ped);

    // a crash: the car loses health fast
    if (veh) {
        const float h = Mem<float>(veh + 0x4C0);   // CVehicle::m_fHealth
        if (veh == g_ev.veh && g_ev.vehHealth >= 0.0f && g_ev.vehHealth - h >= 40.0f) Fire(E_Crash, entropy);
        g_ev.vehHealth = h;
    } else g_ev.vehHealth = -1.0f;
    g_ev.veh = veh;

    // hurt
    const float ph = Mem<float>(ped + 0x540);   // CPed::m_fHealth
    if (g_ev.pedHealth >= 0.0f && g_ev.pedHealth - ph >= 15.0f) Fire(E_Hurt, entropy);
    g_ev.pedHealth = ph;

    // shots: the total ammo of the weapon in hand goes down
    const int slot = Mem<uint8_t>(ped + 0x718);   // CPed::m_nActiveWeaponSlot
    if (slot >= 0 && slot < 13) {
        const int ammo = Mem<int>(ped + 0x5A0 + slot * 0x1C + 0x0C);   // CWeapon::m_nTotalAmmo
        if (slot == g_ev.slot && g_ev.ammo >= 0 && ammo < g_ev.ammo && g_ev.ammo - ammo <= 50) g_ev.shots += g_ev.ammo - ammo;
        g_ev.slot = slot;
        g_ev.ammo = ammo;
        if (g_ev.shots >= 12) { g_ev.shots = 0; Fire(E_Shots, entropy); }
    }

    // wanted stars
    if (const uintptr_t w = Mem<uintptr_t>(Addr::PlayerWanted)) {
        const int lvl = Mem<int>(w + Addr::WantedLevelOfs);
        if (lvl > g_ev.wanted && lvl <= 6) Fire(E_Wanted, entropy);
        g_ev.wanted = lvl;
    }

    // a long fall on foot (move speed is in metres per 1/50 s: -0.3 = 15 m/s)
    if (!veh) {
        const float vz = Mem<float>(ped + 0x4C);
        if (vz < -0.3f) {
            g_ev.fall += dt;
            if (g_ev.fall > 1.0f && !g_ev.fell) { g_ev.fell = true; Fire(E_Fall, entropy); }
        } else if (vz > -0.1f) { g_ev.fall = 0.0f; g_ev.fell = false; }
    }

    // speed: 4 s above about 135 km/h
    if (veh) {
        const float vx = Mem<float>(veh + 0x44), vy = Mem<float>(veh + 0x48), vz = Mem<float>(veh + 0x4C);
        if (vx * vx + vy * vy + vz * vz > 0.75f * 0.75f) {
            g_ev.speed += dt;
            if (g_ev.speed >= 4.0f) { g_ev.speed = 0.0f; Fire(E_Speed, entropy); }
        }
    }
}

// ---- contamination ---------------------------------------------------------------------------------------------
// The map (-3000..3000) cut into 500 m squares. The square the player is in rises at the time mode's pace; every
// square pulls its neighbours up towards it, slowly. Nothing comes down but F10.
constexpr int Grid = 12;
constexpr float Cell = 6000.0f / Grid;
float g_area[Grid][Grid];
float g_spreadIn = 1.0f, g_lastSet = -1.0f;

void ContaminationTick(float dt, float& entropy, float speedMinutes) {
    const uintptr_t ped = Player();
    float x, y;
    if (!ped || !PlayerPos(ped, x, y)) return;
    int cx = int((x + 3000.0f) / Cell), cy = int((y + 3000.0f) / Cell);
    cx = cx < 0 ? 0 : cx >= Grid ? Grid - 1 : cx;
    cy = cy < 0 ? 0 : cy >= Grid ? Grid - 1 : cy;
    float& here = g_area[cx][cy];
    if (g_lastSet >= 0.0f && std::fabs(entropy - g_lastSet) > 0.01f) here = entropy;   // set from the menu
    RiseWithTime(dt, here, speedMinutes);
    g_spreadIn -= dt;
    if (g_spreadIn <= 0.0f) {
        g_spreadIn = 1.0f;
        float next[Grid][Grid];
        for (int i = 0; i < Grid; ++i)
            for (int j = 0; j < Grid; ++j) {
                float v = g_area[i][j];
                const int di[4] = {-1, 1, 0, 0}, dj[4] = {0, 0, -1, 1};
                for (int k = 0; k < 4; ++k) {
                    const int a = i + di[k], b = j + dj[k];
                    if (a < 0 || b < 0 || a >= Grid || b >= Grid) continue;
                    const float n = g_area[a][b];
                    if (n > v) v += (n - v) * 0.004f;   // about 4 minutes to get two thirds of the way
                }
                next[i][j] = v;
            }
        for (int i = 0; i < Grid; ++i) for (int j = 0; j < Grid; ++j) g_area[i][j] = next[i][j];
    }
    entropy = here;
    g_lastSet = entropy;
}

// ---- roulette --------------------------------------------------------------------------------------------------
float g_rouletteIn = 0.0f, g_pickLeft = 0.0f;
int   g_pick[3], g_pickCount = 0;
bool  g_keyWas[3];

bool FocusOk() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

void RouletteTick(float dt, float& entropy, float speedMinutes) {
    RiseWithTime(dt, entropy, speedMinutes);
    if (!g_pickCount) {
        g_rouletteIn -= dt;
        if (g_rouletteIn > 0.0f) return;
        g_rouletteIn = g_rouletteMinutes * 60.0f;
        g_pickCount = Chaos::PickZones(g_pick, 3, g_rng.Next());
        g_pickLeft = 10.0f;
        for (int k = 0; k < 3; ++k) g_keyWas[k] = (GetAsyncKeyState('1' + k) & 0x8000) != 0;
        return;
    }
    int chosen = -1;
    const bool focus = FocusOk();
    for (int k = 0; k < g_pickCount; ++k) {
        const bool d = focus && (GetAsyncKeyState('1' + k) & 0x8000) != 0;
        if (d && !g_keyWas[k]) chosen = k;
        g_keyWas[k] = d;
    }
    g_pickLeft -= dt;
    if (chosen < 0 && g_pickLeft <= 0.0f) chosen = g_rng.Int(g_pickCount);
    if (chosen < 0) return;
    const int z = g_pick[chosen];
    g_pickCount = 0;
    const bool ok = Chaos::ForceZone(z, entropy * 0.01f);
    Log("roulette: %s%s", ZoneLabel[z], ok ? "" : " (already running)");
}

}  // namespace

void Init(const wchar_t* ini) {
    wcscpy_s(g_ini, ini);
    g_mode = int(GetPrivateProfileIntW(L"General", L"Mode", 0, ini));
    if (g_mode < 0 || g_mode >= ModeCount) g_mode = M_Time;
    g_rouletteMinutes = float(GetPrivateProfileIntW(L"General", L"RouletteMinutes", 2, ini));
    if (g_rouletteMinutes < 0.5f) g_rouletteMinutes = 0.5f;
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    g_rng.Seed(uint32_t(t.QuadPart) ^ 0x6D6F6465u);
    g_rouletteIn = g_rouletteMinutes * 60.0f;
    Chaos::SetAuto(AutoZones(g_mode));
    Log("mode %s", ModeName[g_mode]);
}

int Get() { return g_mode; }

void Set(int m) {
    if (m < 0 || m >= ModeCount || m == g_mode) return;
    g_mode = m;
    Chaos::SetAuto(AutoZones(m));
    g_pickCount = 0;
    g_rouletteIn = g_rouletteMinutes * 60.0f;
    g_lastSet = -1.0f;
    wchar_t buf[8];
    swprintf_s(buf, L"%d", m);
    WritePrivateProfileStringW(L"General", L"Mode", buf, g_ini);
    Log("mode %s (menu)", ModeName[m]);
}

const char* Name(int m) { return m >= 0 && m < ModeCount ? ModeName[m] : "?"; }
const char* Hint(int m) { return m >= 0 && m < ModeCount ? ModeHint[m] : ""; }

void Tick(float dt, float& entropy, float speedMinutes) {
    switch (g_mode) {
    case M_Events: EventsTick(dt, entropy); break;
    case M_Contamination: ContaminationTick(dt, entropy, speedMinutes); break;
    case M_Roulette: RouletteTick(dt, entropy, speedMinutes); break;
    case M_Sandbox: break;   // the entropy stays where the menu puts it
    default: RiseWithTime(dt, entropy, speedMinutes); break;
    }
}

void Reset() {
    for (auto& row : g_area) for (float& v : row) v = 0.0f;
    g_lastSet = -1.0f;
    g_pickCount = 0;
    g_rouletteIn = g_rouletteMinutes * 60.0f;
    g_ev = EvState{};
}

bool Roulette(int zones[3], int& count, float& left) {
    if (g_mode != M_Roulette || !g_pickCount) return false;
    for (int k = 0; k < g_pickCount; ++k) zones[k] = g_pick[k];
    count = g_pickCount;
    left = g_pickLeft;
    return true;
}

bool LastEvent(const char*& name, float& age) {
    if (g_mode != M_Events || !g_lastEvent) return false;
    name = g_lastEvent;
    age = g_lastEventAge;
    return true;
}

}  // namespace Modes
