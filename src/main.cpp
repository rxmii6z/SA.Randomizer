// SA.Randomizer - random values in the game's memory, zone after zone (GTA San Andreas 1.0 US).
//
// Zones of the game's globals (camera, physics, traffic, audio...: see zones.h and tools/zonemap.py) are picked
// by weight from the ini and corrupted for a while (chaos.cpp). Every change goes through the undo journal: F10
// puts everything back, F11 pauses, F12 starts a zone now. Nothing runs in cutscenes, menus or loading, and the
// save never sees a change. An "entropy" level (0..100) rises with play time and drives how many zones run at
// once, how hard and how long. Values written just before a crash or a freeze get a point, and are banned once
// they have enough (a banned value is sometimes tried again: it gets a point back if it survives).
#include "common.h"
#include "undo.h"
#include "chaos.h"
#include "safety.h"
#include "menu.h"
#include "hud.h"
#include "modes.h"
#include "survival.h"
#include <cstdio>
#include <cstdarg>
#include <cmath>
#include <cstring>

void AddrName(uintptr_t a, char* out, size_t n) {
    HMODULE m = nullptr;
    char path[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(a), &m) && m) {
        GetModuleFileNameA(m, path, MAX_PATH);
        const char* s = strrchr(path, 0x5C);
        snprintf(out, n, "%08X %s+%X", unsigned(a), s ? s + 1 : path, unsigned(a - reinterpret_cast<uintptr_t>(m)));
    } else snprintf(out, n, "%08X ?", unsigned(a));
}
bool IsCode(uintptr_t a) {
    MEMORY_BASIC_INFORMATION mi;
    if (a < 0x10000 || !VirtualQuery(reinterpret_cast<void*>(a), &mi, sizeof mi) || mi.State != MEM_COMMIT) return false;
    return (mi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

uint32_t g_runSeed = 0;
float g_playSeconds = 0.0f, g_fullSeconds = 0.0f;

namespace {

HMODULE g_self;
wchar_t g_logPath[MAX_PATH];
bool    g_log = true;

// ---- settings ----------------------------------------------------------------------------------------------
float g_speedMinutes = 60.0f;   // minutes of play to reach 100 % (0 = entropy never rises)
float g_entropy = 0.0f;
float g_startEntropy = 0.0f;
uint32_t g_seed = 0;
bool  g_showMeter = true, g_showNames = true;
int   g_keyReset = VK_F10, g_keyPause = VK_F11, g_keyForce = VK_F12, g_keyBlame = VK_F8, g_keyMenu = VK_F6;
wchar_t g_ini[MAX_PATH];

// ---- engine state ------------------------------------------------------------------------------------------
Rng    g_rng;
bool   g_paused = false;
bool   g_wasCutscene = false;
LARGE_INTEGER g_freq, g_last;

float E01() { return g_entropy * 0.01f; }

void StopAll() { Chaos::StopAll(); }

bool Playing() {
    return Mem<int>(Addr::GameState) == 9 && Mem<uint8_t>(Addr::MenuActive) == 0 &&
           Mem<uint8_t>(Addr::CutsceneRun) == 0 && Mem<void*>(Addr::PlayerPed) != nullptr;
}

bool KeyPressed(int vk) {   // edge-triggered
    static bool was[256];
    if (vk <= 0 || vk > 255) return false;
    const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool hit = down && !was[vk];
    was[vk] = down;
    return hit;
}

HWND g_gameWnd = nullptr;   // the game's window, seen in front once: the watchdog asks Windows if it hangs
bool FocusOk() {   // keys only while the game window is in front
    DWORD pid = 0;
    const HWND w = GetForegroundWindow();
    GetWindowThreadProcessId(w, &pid);
    if (pid != GetCurrentProcessId()) return false;
    g_gameWnd = w;
    return true;
}

// ---- freeze watchdog: when the game loop stops for 3 s, log where the main thread is and blacklist ---------
volatile LONG g_tickCount = 0;
volatile bool g_tickPlaying = false;
HANDLE g_mainThread = nullptr;
DWORD WINAPI Watchdog(LPVOID) {
    LONG last = -1; int still = 0; bool reported = false;
    for (;;) {
        Sleep(500);
        const LONG now = g_tickCount;
        if (now != last) { last = now; still = 0; reported = false; continue; }
        // the game loop also stops while its window is in the background (alt-tab): not a freeze. But after 5 s
        // without answering, Windows puts a "not responding" ghost window in front of a hung game: it is not
        // the game's window any more, and that is a freeze (2026-12-12: hung, nothing logged)
        if (!FocusOk() && !(g_gameWnd && IsHungAppWindow(g_gameWnd))) { still = 0; continue; }
        if (!g_tickPlaying || !g_mainThread || reported || ++still < 6) continue;
        reported = true;
        char lines[4][1400];
        for (int s = 0; s < 4; ++s) {
            CONTEXT ctx{}; ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
            uint32_t stack[512]; int got = 0;
            if (SuspendThread(g_mainThread) != DWORD(-1)) {
                if (GetThreadContext(g_mainThread, &ctx)) {
                    SIZE_T rd = 0;
                    ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(uintptr_t(ctx.Esp)), stack, sizeof stack, &rd);
                    got = int(rd / 4);
                }
                ResumeThread(g_mainThread);
            }
            char nm[160]; AddrName(ctx.Eip, nm, sizeof nm);
            int len = snprintf(lines[s], sizeof lines[s], "  sample %d: eip %s | stack:", s, nm);
            int shown = 0;
            for (int k = 0; k < got && shown < 14 && len < 1200; ++k)
                if (IsCode(stack[k])) { AddrName(stack[k], nm, sizeof nm); len += snprintf(lines[s] + len, sizeof lines[s] - len, " %s;", nm); ++shown; }
            Sleep(300);
        }
        Log("FREEZE: game loop stopped for 3 s");
        for (auto& l : lines) Log("%s", l);
        Chaos::OnFreeze();
        const LONG at = g_tickCount;
        Sleep(2000);
        Log(g_tickCount != at ? "  the game runs again" : "  still frozen");
    }
}

// Counts a repair: true on the 3rd within 2 s of the first; mark = the writes made before that first one
struct Burst {
    int n = 0;
    float window = 0.0f;
    uint32_t mark = 0;
    void Age(float dt) { if (window > 0.0f) window -= dt; else n = 0; }
    bool Hit() {
        if (n == 0) { mark = Chaos::Written(); window = 2.0f; }
        if (++n < 3) return false;
        n = 0; window = 0.0f;
        return true;
    }
};

void EngineTick() {
    InterlockedIncrement(&g_tickCount);
    if (!g_mainThread) {
        g_mainThread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, GetCurrentThreadId());
        CreateThread(nullptr, 0, Watchdog, nullptr, 0, nullptr);
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = g_last.QuadPart ? float(double(now.QuadPart - g_last.QuadPart) / double(g_freq.QuadPart)) : 0.0f;
    g_last = now;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.25f) dt = 0.25f;   // loading hitch, breakpoint...

    Menu::Tick();
    if (Menu::Open()) { g_tickPlaying = false; return; }   // the game is paused under it: zones wait too

    if (FocusOk()) {
        const bool run = Survival::Active();
        if (KeyPressed(g_keyReset)) {
            if (run) { if (!Survival::Joker()) Log("survival: no joker left"); }   // a repair costs points, 3 per run
            else { StopAll(); Modes::Reset(); g_entropy = 0.0f; Log("reset (F10)"); }
        }
        if (KeyPressed(g_keyPause) && !run) {   // no pause in a run: the chaos would wait forever
            g_paused = !g_paused; if (g_paused) StopAll(); Log(g_paused ? "paused" : "resumed");
        }
        if (KeyPressed(g_keyForce) && !g_paused && Playing()) Chaos::Force(E01());
        if (KeyPressed(g_keyBlame)) {
            // nothing left to undo: the broken state is not a value of ours (a NaN rotation...): repair the player
            if (Chaos::AnyActive()) { Chaos::Blame(); Survival::Blamed(); }
            else {
                const bool player = RepairPlayer();
                RepairCamera(true);
                Log("F8: nothing left to undo: %s, camera restored", player ? "the player was repaired" : "player fine");
            }
        }
    }

    const bool cut = Mem<uint8_t>(Addr::CutsceneRun) != 0;
    if (cut && !g_wasCutscene) { StopAll(); Log("cutscene: everything undone"); }
    g_wasCutscene = cut;
    g_tickPlaying = !g_paused && Playing();
    if (g_paused || !Playing()) return;

    static bool s_wasRun = false;
    if (Survival::Active()) Survival::Tick(dt, g_entropy);   // fixed rules: its own clock and score
    else Modes::Tick(dt, g_entropy, g_speedMinutes);
    if (s_wasRun && !Survival::Active()) g_entropy = g_startEntropy;   // the run is over: back to the player's mode
    s_wasRun = Survival::Active();
    Chaos::Tick(dt, E01());
    g_playSeconds += dt;
    if (g_entropy >= 99.5f) g_fullSeconds += dt;
    static float s_heldNote = 0.0f;   // in the journal every 10 s: a game killed from outside still says how long
    if ((s_heldNote += dt) >= 10.0f) { s_heldNote = 0.0f; Chaos::NoteHeld(); }
    if (Chaos::AnyActive()) SafetyNet();
    // A repair needed 3 times within 2 s: a value written before the first time keeps breaking it, and the
    // repair alone would go on forever (2026-12-13: camera NaN every frame, then the ambience audio read the
    // NaN camera and crashed). The writes before that first time are blamed and undone.
    static Burst s_playerBurst, s_cameraBurst, s_throwBurst;
    static int s_playerFixes = 0, s_cameraFixes = 0, s_rescues = 0;   // each its own log cap
    s_playerBurst.Age(dt); s_cameraBurst.Age(dt); s_throwBurst.Age(dt);
    if (RepairPlayer()) {
        if (++s_playerFixes <= 20) Log("player rotation or forces were not finite: rebuilt (%d)", s_playerFixes);
        if (s_playerBurst.Hit() && Chaos::AnyActive()) Chaos::BlameBefore(s_playerBurst.mark, "player not finite");
    }
    if (RepairCamera(false)) {
        if (++s_cameraFixes <= 20) Log("camera matrix was not finite: restored (%d)", s_cameraFixes);
        if (s_cameraBurst.Hit() && Chaos::AnyActive()) Chaos::BlameBefore(s_cameraBurst.mark, "camera not finite");
    }
    if (PlayerGuard()) {
        if (++s_rescues <= 20) Log("player thrown out of the map: put back (%d)", s_rescues);
        if (s_throwBurst.Hit()) {
            if (Chaos::AnyActive()) Chaos::BlameBefore(s_throwBurst.mark, "player thrown out");
            else { RepairCamera(true); Log("player thrown out again and again with nothing left to undo: camera restored"); }
            s_rescues = 0;
        }
    }
}

// ---- hooks -------------------------------------------------------------------------------------------------
using VoidFn = void(__cdecl*)();
constexpr uintptr_t SITE_GameProcess = 0x53E981, EXPECT_GameProcess = 0x53BEE0;   // in the main loop, once per tick
constexpr uintptr_t SITE_Render2d = 0x53EB12, EXPECT_Render2d = 0x53E230;
VoidFn g_origGameProcess = nullptr, g_origRender2d = nullptr;

bool HookCall(uintptr_t site, void* hook, void** origOut, uintptr_t expected) {
    auto* p = reinterpret_cast<uint8_t*>(site);
    if (p[0] != 0xE8) { Log("HookCall %08X: not a call (0x%02X)", unsigned(site), p[0]); return false; }
    const uintptr_t target = site + 5 + *reinterpret_cast<int32_t*>(p + 1);
    if (target != expected) Log("HookCall %08X: target %08X, expected %08X (another mod, chaining)", unsigned(site), unsigned(target), unsigned(expected));
    *origOut = reinterpret_cast<void*>(target);
    DWORD old;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    *reinterpret_cast<int32_t*>(p + 1) = int32_t(reinterpret_cast<uintptr_t>(hook) - (site + 5));
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    return true;
}

// The save never sees a glitch: originals are put back for the time of the save, then the glitches return.
constexpr uintptr_t SITE_Save = 0x619081, EXPECT_Save = 0x5D13E0;   // call CGenericGameStorage::GenericSave(0)
using SaveFn = char(__cdecl*)(int);
SaveFn g_origSave = nullptr;
char __cdecl HookedSave(int a) {
    if (Survival::Active()) { Log("save refused: a Survival run is on"); return 0; }   // no reloading a run
    Undo::Suspend();
    const char r = g_origSave(a);
    Undo::Resume();
    Log("save: glitches hidden from the save (%d values)", Undo::Count());
    return r;
}

// cTransmission::CalculateDriveAcceleration (0x6D05E0, thiscall, 8 args, returns float) loops shifting up and
// down until the gear fits the speed. With a speed that is not a number, or gear thresholds that overlap (top
// speed changed under them), it never settles and the game freezes. The two calls go through this check:
// bad speed -> 0, bad gear table -> rebuilt by cTransmission::InitGearRatios (0x6D0460).
using DriveFn = float(__fastcall*)(uintptr_t tr, void*, void*, void*, void*, float*, void*, void*, void*, void*);
using GearInitFn = void(__fastcall*)(uintptr_t tr, void*);
constexpr uintptr_t SITE_Drive1 = 0x6B27F4, SITE_Drive2 = 0x6BA63D, EXPECT_Drive = 0x6D05E0;
DriveFn g_origDrive1 = nullptr, g_origDrive2 = nullptr;
int g_gearFixes = 0;
bool GearsOk(uintptr_t tr) {
    const int n = Mem<uint8_t>(tr + 0x4A);
    if (n < 1 || n > 5) return false;
    for (int g = 0; g <= n; ++g)
        for (int k = 0; k < 3; ++k) if (!std::isfinite(Mem<float>(tr + 0x0C * g + 4 * k))) return false;
    for (int g = 0; g < n; ++g)   // shifting up from g must not land below g+1's shift-down speed
        if (Mem<float>(tr + 0x0C * g + 4) < Mem<float>(tr + 0x0C * (g + 1) + 8)) return false;
    return std::isfinite(Mem<float>(tr + 0x58)) && std::isfinite(Mem<float>(tr + 0x60));
}
float DriveCheck(DriveFn orig, uintptr_t tr, void* a1, void* a2, void* a3, float* vel, void* a5, void* a6, void* a7, void* a8) {
    if (vel && !std::isfinite(*vel)) *vel = 0.0f;
    if (tr && !GearsOk(tr)) {
        reinterpret_cast<GearInitFn>(0x6D0460)(tr, nullptr);
        if (g_gearFixes++ < 20) Log("gear table of %08X rebuilt (%s)", unsigned(tr), GearsOk(tr) ? "ok now" : "STILL BAD");
        if (!GearsOk(tr)) return 0.0f;   // never let the loop run on it
    }
    if (a2 && Mem<uint8_t>(uintptr_t(a2)) > Mem<uint8_t>(tr + 0x4A)) Mem<uint8_t>(uintptr_t(a2)) = Mem<uint8_t>(tr + 0x4A);
    return orig(tr, nullptr, a1, a2, a3, vel, a5, a6, a7, a8);
}
float __fastcall HookedDrive1(uintptr_t tr, void*, void* a1, void* a2, void* a3, float* v, void* a5, void* a6, void* a7, void* a8) { return DriveCheck(g_origDrive1, tr, a1, a2, a3, v, a5, a6, a7, a8); }
float __fastcall HookedDrive2(uintptr_t tr, void*, void* a1, void* a2, void* a3, float* v, void* a5, void* a6, void* a7, void* a8) { return DriveCheck(g_origDrive2, tr, a1, a2, a3, v, a5, a6, a7, a8); }

// CCarCtrl::FindAngleToWeaveThroughTraffic (0x4325C0, cdecl, 5 args, returns float) repeats its sector scan
// until the angle stops changing (loop head 0x4327E0). A NaN never compares equal, so with a NaN somewhere it
// loops forever. The loop head goes through a counter: past 2000 turns the function leaves by its normal exit
// (0x432922) with the angle it has. The counter restarts at each call (both calls are hooked).
constexpr uintptr_t ADDR_WeaveLoop = 0x4327E0, ADDR_WeaveLoopNext = 0x4327E8, ADDR_WeaveExit = 0x432922;
constexpr uintptr_t SITE_Weave1 = 0x432FA9, SITE_Weave2 = 0x433348, EXPECT_Weave = 0x4325C0;
using WeaveFn = float(__cdecl*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
WeaveFn g_origWeave1 = nullptr, g_origWeave2 = nullptr;
int g_weaveIter = 0, g_weaveCuts = 0;
__declspec(naked) void WeaveLoopStub() {
    __asm {
        inc g_weaveIter
        cmp g_weaveIter, 2000
        jg cut
        fld dword ptr [esp + 0x2C]     // the two instructions the jump replaced
        fcomp dword ptr [esp + 0x50]
        push ADDR_WeaveLoopNext
        ret
    cut:
        inc g_weaveCuts
        push ADDR_WeaveExit
        ret
    }
}
float WeaveCall(WeaveFn f, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) {
    g_weaveIter = 0;
    const float r = f(a, b, c, d, e);
    if (g_weaveIter > 2000 && g_weaveCuts <= 20) Log("traffic weave loop cut (%d so far): a NaN in a car's steering", g_weaveCuts);
    return r;
}
float __cdecl HookedWeave1(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) { return WeaveCall(g_origWeave1, a, b, c, d, e); }
float __cdecl HookedWeave2(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) { return WeaveCall(g_origWeave2, a, b, c, d, e); }
bool PatchWeaveLoop() {
    auto* p = reinterpret_cast<uint8_t*>(ADDR_WeaveLoop);
    static const uint8_t expect[8] = {0xD9, 0x44, 0x24, 0x2C, 0xD8, 0x5C, 0x24, 0x50};
    if (memcmp(p, expect, 8) != 0) return false;
    DWORD old;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    p[0] = 0xE9;
    *reinterpret_cast<int32_t*>(p + 1) = int32_t(reinterpret_cast<uintptr_t>(&WeaveLoopStub) - (ADDR_WeaveLoop + 5));
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    return true;
}
// CPathFind::DoPathSearch (0x4515D0, thiscall, 19 dword args, ret 0x4C) takes two road node hints, an origin
// address by value and a target address by pointer. An address is valid for the game when its area is not 0xFFFF
// and the area's node array is loaded, and it reads that array (ThePaths+0x804, 72 areas) with the area number
// as it is: a garbage area reads past it and crashes (0x451719). The entry goes through a check first: a hint
// with an area that does not exist, or a node past the area's count, is dropped. The function then takes the node
// closest to the position, as it does for any missing hint. Whatever wrote the bad address, no crash here.
constexpr uintptr_t ADDR_PathSearch = 0x4515D0, ADDR_PathSearchNext = 0x4515D5;
constexpr uintptr_t ThePaths = 0x96F050;
constexpr uint32_t PathAreas = 72;
int g_pathFixes = 0;
bool NodeOk(uint32_t addr) {
    const uint32_t area = addr & 0xFFFF, node = addr >> 16;
    if (area == 0xFFFF) return true;   // "no hint": the game handles it
    return area < PathAreas && Mem<uintptr_t>(ThePaths + 0x804 + 4 * area) &&
           node < Mem<uint32_t>(ThePaths + 0xFA4 + 4 * area);
}
void __cdecl FixPathHints(uint32_t* a) {   // a[0] = the first argument
    bool fixed = false;
    if (!NodeOk(a[4])) { a[4] = 0xFFFFFFFFu; fixed = true; }                       // origin hint, by value
    if (a[13] && !NodeOk(Mem<uint32_t>(a[13]))) { a[13] = 0; fixed = true; }        // target hint, by pointer
    if (fixed && ++g_pathFixes <= 20) Log("path search: a road node address out of the map dropped (%d)", g_pathFixes);
}
__declspec(naked) void PathSearchStub() {
    __asm {
        push ecx                        // this (ThePaths)
        lea eax, [esp + 8]              // the arguments, past the return address and ecx
        push eax
        call FixPathHints
        add esp, 4
        pop ecx
        push ecx                        // the two instructions the jump replaced
        mov eax, dword ptr [esp + 0x3C]
        push ADDR_PathSearchNext
        ret
    }
}
bool PatchPathSearch() {
    auto* p = reinterpret_cast<uint8_t*>(ADDR_PathSearch);
    static const uint8_t expect[5] = {0x51, 0x8B, 0x44, 0x24, 0x3C};
    if (memcmp(p, expect, 5) != 0) return false;   // another mod is there: leave it
    DWORD old;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    p[0] = 0xE9;
    *reinterpret_cast<int32_t*>(p + 1) = int32_t(reinterpret_cast<uintptr_t>(&PathSearchStub) - (ADDR_PathSearch + 5));
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    return true;
}

// CStreaming::DeleteRwObjectsAfterDeath (0x409210) runs when the player dies or is arrested: it walks the
// building, object and dummy lists of the far sectors and calls each entity's DeleteRwObject (vtable slot 8,
// the call at 0x40937F). An entity freed but left in a list has its base class vtable back (CPlaceable,
// 0x863C40), whose slot 8 is text: the game jumped to 0x49646550 ("PedI", 2026-12-13, twice). The call goes
// through a check: an entity without a real DeleteRwObject is skipped and logged, the others go on as before.
// The same walk is done for each list: 6 calls in all, in it and in the two functions before it
// (DeleteRwObjectsBehindCamera...): mov eax/edx, [ecx]; call [eax/edx + 0x20]. 0x409301 crashed too.
constexpr uintptr_t VT_Placeable = 0x863C40;
constexpr uintptr_t SITES_SectorDelete[] = {0x40916D, 0x40919D, 0x4091DD, 0x409301, 0x40933D, 0x40937F};
int g_ghosts = 0;
bool __cdecl EntityOk(uintptr_t e) {
    const uintptr_t vt = Mem<uintptr_t>(e);
    if (vt == VT_Placeable) return false;   // the base class: what a destructor leaves
    if (vt >= 0x858000 && vt < 0x8A4000) {   // the exe's .rdata, where the game's vtables are
        const uintptr_t f = Mem<uintptr_t>(vt + 0x20);
        if ((f >= 0x401000 && f < 0x857000) || (f >= 0xCB1000 && f < 0x12FB000)) return true;
    }
    // elsewhere (another mod's class?): readable, and the slot is code
    MEMORY_BASIC_INFORMATION mi;
    if (!VirtualQuery(reinterpret_cast<void*>(vt), &mi, sizeof mi) || mi.State != MEM_COMMIT) return false;
    return IsCode(Mem<uintptr_t>(vt + 0x20));
}
// What a ghost was, to find what leaves them: its pool and slot (building, object or dummy), its model and type
// (a destructor leaves both), and whether the slot is free. Once per ghost: the same one is met at every death.
void __cdecl GhostSkipped(uintptr_t e) {
    static uintptr_t s_seen[32];
    static int s_n = 0;
    for (int i = 0; i < s_n; ++i) if (s_seen[i] == e) return;
    if (s_n < 32) s_seen[s_n++] = e;
    if (++g_ghosts > 20) return;
    struct P { uintptr_t at; uint32_t stride; const char* name; };
    static const P pools[] = {{0xB74498, 0x38, "building"}, {0xB7449C, 0x19C, "object"}, {0xB744A0, 0x38, "dummy"}};
    char where[64] = "in no pool";
    for (const P& p : pools) {
        const uintptr_t pool = Mem<uintptr_t>(p.at);
        if (!pool) continue;
        const uintptr_t base = Mem<uintptr_t>(pool), flags = Mem<uintptr_t>(pool + 4);
        const int size = Mem<int>(pool + 8);
        if (e < base || e >= base + uintptr_t(size) * p.stride) continue;
        const int slot = int((e - base) / p.stride);
        const uint8_t f = Mem<uint8_t>(flags + uintptr_t(slot));
        snprintf(where, sizeof where, "%s slot %d (%s, +%u)", p.name, slot, (f & 0x80) ? "free" : "in use",
                 unsigned((e - base) % p.stride));
    }
    Log("death cleanup: entity %08X skipped, vtable %08X is not a live class (freed but still in a sector list): "
        "%s, model %d, type %d", unsigned(e), unsigned(Mem<uintptr_t>(e)), where, int(Mem<int16_t>(e + 0x22)),
        int(Mem<uint8_t>(e + 0x36) & 7));
}
__declspec(naked) void SectorDeleteStub() {
    __asm {
        push ecx                        // the entity
        push ecx
        call EntityOk
        add esp, 4
        pop ecx
        test al, al
        jz skip
        mov eax, dword ptr [ecx]        // the call the patch replaced: ent->DeleteRwObject(), returning to the loop
        jmp dword ptr [eax + 0x20]
    skip:
        push ecx
        call GhostSkipped
        add esp, 4
        ret
    }
}
int PatchSectorDelete() {   // how many of the 6 calls go through the check
    static const uint8_t viaEax[5] = {0x8B, 0x01, 0xFF, 0x50, 0x20};   // mov eax, [ecx]; call [eax+0x20]
    static const uint8_t viaEdx[5] = {0x8B, 0x11, 0xFF, 0x52, 0x20};   // mov edx, [ecx]; call [edx+0x20]
    int n = 0;
    for (uintptr_t site : SITES_SectorDelete) {
        auto* p = reinterpret_cast<uint8_t*>(site);
        if (memcmp(p, viaEax, 5) != 0 && memcmp(p, viaEdx, 5) != 0) continue;   // another mod is there
        DWORD old;
        if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) continue;
        p[0] = 0xE8;   // the stub does the same call (eax and edx are the callee's anyway)
        *reinterpret_cast<int32_t*>(p + 1) = int32_t(reinterpret_cast<uintptr_t>(&SectorDeleteStub) - (site + 5));
        VirtualProtect(p, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p, 5);
        ++n;
    }
    return n;
}

// CWorld::ProcessLineOfSight (0x56BA00) and GetIsLineOfSightClear (0x56A490), cdecl, (origin*, target*, ...),
// walk the 50 m sectors from one end to the other. With an end far out of the world (a weapon range or a
// position gone wild) or not a number, that walk never ends: the game froze in CWeapon::FireInstantHit ->
// ProcessLineOfSight (2026-12-13). Their entry goes through a check first: such a line hits nothing and is
// clear, and the walk is not done. Both start with sub esp, N (3 bytes) then cmp word ptr [0xB7CD78], 0xFFFF
// (9 bytes); the stub does those two itself and jumps on to the jae after them.
constexpr uintptr_t ADDR_Los = 0x56BA00, ADDR_LosNext = 0x56BA0C, ADDR_Clear = 0x56A490, ADDR_ClearNext = 0x56A49C;
uintptr_t g_losNext = ADDR_LosNext, g_clearNext = ADDR_ClearNext;
int g_losCuts = 0;
bool __cdecl LineOk(const float* a, const float* b) {
    for (int i = 0; i < 3; ++i)
        if (!(std::fabs(a[i]) < 20000.0f) || !(std::fabs(b[i]) < 20000.0f)) {   // NaN fails too
            if (++g_losCuts <= 20) Log("line of sight out of the world cut (%d): (%.0f %.0f %.0f) -> (%.0f %.0f %.0f)",
                                       g_losCuts, a[0], a[1], a[2], b[0], b[1], b[2]);
            return false;
        }
    return true;
}
__declspec(naked) void LosStub() {
    __asm {
        push dword ptr [esp + 8]        // target
        push dword ptr [esp + 8]        // origin
        call LineOk
        add esp, 8
        test al, al
        jz bad
        sub esp, 0x60                   // the two instructions the jump replaced
        cmp word ptr ds:[0xB7CD78], 0xFFFF
        jmp dword ptr [g_losNext]
    bad:
        xor eax, eax                    // no hit
        ret
    }
}
__declspec(naked) void ClearStub() {
    __asm {
        push dword ptr [esp + 8]
        push dword ptr [esp + 8]
        call LineOk
        add esp, 8
        test al, al
        jz bad
        sub esp, 0x5C
        cmp word ptr ds:[0xB7CD78], 0xFFFF
        jmp dword ptr [g_clearNext]
    bad:
        mov eax, 1                      // clear
        ret
    }
}
bool PatchEntry(uintptr_t at, const uint8_t* expect, size_t n, void* stub) {
    auto* p = reinterpret_cast<uint8_t*>(at);
    if (memcmp(p, expect, n) != 0) return false;   // another mod is there: leave it
    DWORD old;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    p[0] = 0xE9;
    *reinterpret_cast<int32_t*>(p + 1) = int32_t(reinterpret_cast<uintptr_t>(stub) - (at + 5));
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    return true;
}
bool PatchLineOfSight() {
    static const uint8_t los[12] = {0x83, 0xEC, 0x60, 0x66, 0x81, 0x3D, 0x78, 0xCD, 0xB7, 0x00, 0xFF, 0xFF};
    static const uint8_t clr[12] = {0x83, 0xEC, 0x5C, 0x66, 0x81, 0x3D, 0x78, 0xCD, 0xB7, 0x00, 0xFF, 0xFF};
    const bool a = PatchEntry(ADDR_Los, los, 12, reinterpret_cast<void*>(&LosStub));
    const bool b = PatchEntry(ADDR_Clear, clr, 12, reinterpret_cast<void*>(&ClearStub));
    return a && b;
}

// CPopulation::AddPed (0x612710, cdecl, (pedType, model, pos*, wander)) makes the ped of the type: types 4 to 31
// but 21 (bum) have a case, the others fall to one that takes the wander flag as the ped (2026-12-13, 0x6129E1
// reading 0x15: ped 1). The type comes from the population tables the Peds zone writes. Such a type becomes a
// civilian (4). The entry of this exe is nop + jmp 0x4018C3 (where mov eax, fs:[0] then jumps back to 0x612716):
// the stub does that mov and jumps on.
constexpr uintptr_t ADDR_AddPed = 0x612710, ADDR_AddPedNext = 0x612716;
uintptr_t g_addPedNext = ADDR_AddPedNext;
int __cdecl FixPedType(int type) {
    static int s_logged = 0;
    if (++s_logged <= 20) Log("population: ped of type %d asked (no such type): a civilian instead", type);
    return 4;
}
__declspec(naked) void AddPedStub() {
    __asm {
        mov eax, [esp + 4]
        cmp eax, 21
        je bad
        sub eax, 4
        cmp eax, 0x1B
        jbe ok
    bad:
        push dword ptr [esp + 4]
        call FixPedType
        add esp, 4
        mov [esp + 4], eax
    ok:
        mov eax, fs:[0]
        jmp dword ptr [g_addPedNext]
    }
}
bool PatchAddPed() {
    static const uint8_t expect[6] = {0x90, 0xE9, 0xAD, 0xF1, 0xDE, 0xFF};
    auto* p = reinterpret_cast<uint8_t*>(ADDR_AddPed);
    if (memcmp(p, expect, 6) != 0) return false;
    DWORD old;
    if (!VirtualProtect(p, 6, PAGE_EXECUTE_READWRITE, &old)) return false;
    p[0] = 0xE9;
    *reinterpret_cast<int32_t*>(p + 1) = int32_t(reinterpret_cast<uintptr_t>(&AddPedStub) - (ADDR_AddPed + 5));
    p[5] = 0x90;
    VirtualProtect(p, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 6);
    return true;
}

// CPedGroupPlacer::PlaceRandomGroup (0x5FD330, thiscall, (type, count, pos*, ...)) makes a gang of count peds
// into an array on its stack, then their group: a group has 8 members. The size is drawn between two constants
// (0x86C6C4 and 0x86C6C8, 1 and 5) that the Peds zone writes: a bigger gang ran past the array, and a null ped
// became a follower (0x5F8025, 2026-12-13). Bigger gangs stay, up to 8.
constexpr uintptr_t ADDR_PlaceGroup = 0x5FD330, ADDR_PlaceGroupNext = 0x5FD336;
uintptr_t g_placeGroupNext = ADDR_PlaceGroupNext;
int g_gangCuts = 0;
__declspec(naked) void PlaceGroupStub() {
    __asm {
        mov eax, [esp + 8]              // count
        cmp eax, 8
        jle ok
        mov dword ptr [esp + 8], 8
        inc g_gangCuts
    ok:
        mov eax, fs:[0]                 // the instruction the jump replaced
        jmp dword ptr [g_placeGroupNext]
    }
}
bool PatchPlaceGroup() {
    static const uint8_t expect[6] = {0x64, 0xA1, 0x00, 0x00, 0x00, 0x00};
    auto* p = reinterpret_cast<uint8_t*>(ADDR_PlaceGroup);
    if (memcmp(p, expect, 6) != 0) return false;
    DWORD old;
    if (!VirtualProtect(p, 6, PAGE_EXECUTE_READWRITE, &old)) return false;
    p[0] = 0xE9;
    *reinterpret_cast<int32_t*>(p + 1) = int32_t(reinterpret_cast<uintptr_t>(&PlaceGroupStub) - (ADDR_PlaceGroup + 5));
    p[5] = 0x90;
    VirtualProtect(p, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 6);
    return true;
}

// CAEAudioEnvironment::GetDistanceAttenuation (0x4D7F20, cdecl, float dist): under 128 m it reads a table at
// dist * 10. A distance below 0 or not a number read before the table (0x4D7F55, twice: once from a NaN camera,
// once at -210000 m from the ambience tracks, 2026-12-13). Such a distance becomes 0.
constexpr uintptr_t ADDR_Atten = 0x4D7F20, ADDR_AttenNext = 0x4D7F2A;
uintptr_t g_attenNext = ADDR_AttenNext;
int g_attenCuts = 0;
__declspec(naked) void AttenStub() {
    __asm {
        mov eax, [esp + 4]
        test eax, eax
        js bad                          // below 0 (and -0, harmless)
        and eax, 0x7F800000
        cmp eax, 0x7F800000
        jne ok                          // finite: as before (+inf is above 128 anyway)
        mov eax, [esp + 4]
        test eax, 0x007FFFFF
        jz ok                           // +inf
    bad:
        mov dword ptr [esp + 4], 0
        inc g_attenCuts
    ok:
        fld dword ptr [esp + 4]         // the two instructions the jump replaced
        fcomp dword ptr ds:[0x858BF4]
        jmp dword ptr [g_attenNext]
    }
}
bool PatchAtten() {
    static const uint8_t expect[10] = {0xD9, 0x44, 0x24, 0x04, 0xD8, 0x1D, 0xF4, 0x8B, 0x85, 0x00};
    auto* p = reinterpret_cast<uint8_t*>(ADDR_Atten);
    if (memcmp(p, expect, 10) != 0) return false;
    DWORD old;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    p[0] = 0xE9;
    *reinterpret_cast<int32_t*>(p + 1) = int32_t(reinterpret_cast<uintptr_t>(&AttenStub) - (ADDR_Atten + 5));
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    return true;
}

// GetComponentWorldPosition of cars, bikes and boats (0x6A2210, 0x6B5990, 0x6F01D0) reads the vehicle's node of
// the component without a bound. The heli sound asks for the component at 0x8CBD4C (Audio zone): at 401 the game
// took a field of the car for a frame, 0x7F0995, 2026-12-13. A component past the vehicle's nodes gives the
// vehicle's position.
constexpr uintptr_t g_compCarNext = 0x6A221B, g_compBikeNext = 0x6B599B, g_compBoatNext = 0x6F01DB;
int g_compMisses = 0;
void __stdcall CompFallback(uintptr_t veh, float* out, int comp) {
    const uintptr_t m = Mem<uintptr_t>(veh + 0x14);
    const float* pos = m ? reinterpret_cast<const float*>(m + 0x30) : reinterpret_cast<const float*>(veh + 4);
    out[0] = pos[0]; out[1] = pos[1]; out[2] = pos[2];
    if (++g_compMisses <= 10) Log("vehicle component %d out of range: the vehicle's position used", comp);
}
__declspec(naked) void CompCarStub() {
    __asm {
        cmp dword ptr [esp + 4], 25
        jae bad
        mov eax, dword ptr [esp + 4]
        mov eax, dword ptr [ecx + eax * 4 + 0x648]
        jmp dword ptr [g_compCarNext]
    bad:
        push dword ptr [esp + 4]        // component
        push dword ptr [esp + 12]       // out
        push ecx
        call CompFallback
        ret 8
    }
}
__declspec(naked) void CompBikeStub() {
    __asm {
        cmp dword ptr [esp + 4], 10
        jae bad
        mov edx, dword ptr [esp + 4]
        mov eax, dword ptr [ecx + edx * 4 + 0x5A0]
        jmp dword ptr [g_compBikeNext]
    bad:
        push dword ptr [esp + 4]        // component
        push dword ptr [esp + 12]       // out
        push ecx
        call CompFallback
        ret 8
    }
}
__declspec(naked) void CompBoatStub() {
    __asm {
        cmp dword ptr [esp + 4], 10
        jae bad
        mov eax, dword ptr [esp + 4]
        mov ecx, dword ptr [ecx + eax * 4 + 0x5B0]
        jmp dword ptr [g_compBoatNext]
    bad:
        push dword ptr [esp + 4]        // component
        push dword ptr [esp + 12]       // out
        push ecx
        call CompFallback
        ret 8
    }
}
int PatchComponents() {
    static const uint8_t car[11] = {0x8B, 0x44, 0x24, 0x04, 0x8B, 0x84, 0x81, 0x48, 0x06, 0x00, 0x00};
    static const uint8_t bike[11] = {0x8B, 0x54, 0x24, 0x04, 0x8B, 0x84, 0x91, 0xA0, 0x05, 0x00, 0x00};
    static const uint8_t boat[11] = {0x8B, 0x44, 0x24, 0x04, 0x8B, 0x8C, 0x81, 0xB0, 0x05, 0x00, 0x00};
    return int(PatchEntry(0x6A2210, car, 11, &CompCarStub)) + int(PatchEntry(0x6B5990, bike, 11, &CompBikeStub)) +
           int(PatchEntry(0x6F01D0, boat, 11, &CompBoatStub));
}

// CPlayerPed::ReApplyMoveAnims (0x609650) compares each move anim the player has with the one of the player's
// anim group (CAnimManager::GetAnimAssociation, 0x4D3A60, the call at 0x60969F) and reads it without a check.
// A group without that anim (CPlayerPed::ProcessAnimGroups adds an offset to the default motion group, and a
// changed threshold of it, 0x86D1D4 by the Peds zone, led to one) gave null: 0x6096A4, 2026-12-13. The lookup
// goes through a check: none found, the anim the player has is kept (a fake with its own hierarchy).
constexpr uintptr_t SITE_MoveAnim = 0x60969F, ADDR_GetAssoc = 0x4D3A60;
uintptr_t g_getAssoc = ADDR_GetAssoc;
uint8_t g_fakeAssoc[0x20];
int g_animMisses = 0;
void __cdecl AnimMissing(int group, int id) {
    if (++g_animMisses <= 10) Log("player move anims: anim %d not in anim group %d, the current one kept", id, group);
}
__declspec(naked) void MoveAnimStub() {
    __asm {
        push dword ptr [esp + 8]        // id
        push dword ptr [esp + 8]        // group
        call dword ptr [g_getAssoc]
        add esp, 8
        test eax, eax
        jnz done
        push dword ptr [esp + 8]
        push dword ptr [esp + 8]
        call AnimMissing
        add esp, 8
        mov eax, [esi + 0x14]           // the association the player has: its hierarchy
        mov dword ptr [g_fakeAssoc + 0x10], eax
        lea eax, g_fakeAssoc
    done:
        ret
    }
}
bool PatchMoveAnims() {
    auto* p = reinterpret_cast<uint8_t*>(SITE_MoveAnim);
    if (p[0] != 0xE8 || uintptr_t(SITE_MoveAnim + 5 + *reinterpret_cast<int32_t*>(p + 1)) != ADDR_GetAssoc) return false;
    DWORD old;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) return false;
    *reinterpret_cast<int32_t*>(p + 1) = int32_t(reinterpret_cast<uintptr_t>(&MoveAnimStub) - (SITE_MoveAnim + 5));
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    return true;
}

void __cdecl HookedGameProcess() {
    g_origGameProcess();
    EngineTick();
}

// ---- HUD ---------------------------------------------------------------------------------------------------
void DrawHud() {
    Hud::State st{E01(), g_paused, g_seed, g_showMeter, g_showNames, Survival::Active() ? "survival" : Modes::Name(Modes::Get())};
    Hud::Draw(st);
}

void __cdecl HookedRender2d() {
    g_origRender2d();
    DrawHud();
    Menu::Draw();
}

// Every address here is for gta_sa.exe 1.0 US, which has 0x94BF at 0x82457C.
uint32_t ExeSignature() {
    __try { return Mem<uint32_t>(0x82457C); } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

void Init() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(g_self, path, MAX_PATH);
    if (wchar_t* dot = wcsrchr(path, L'.')) *dot = 0;
    wchar_t* ini = g_ini;
    swprintf_s(g_ini, L"%s.ini", path);
    swprintf_s(g_logPath, L"%s.log", path);
    g_log = IniInt(L"General", L"Log", 1, ini) != 0;
    if (g_log) {   // the last run's log stays as .prev.log: a game started again right after a crash keeps its report
        wchar_t prev[MAX_PATH];
        swprintf_s(prev, L"%s.prev.log", path);
        MoveFileExW(g_logPath, prev, MOVEFILE_REPLACE_EXISTING);
        FILE* f = nullptr;
        if (_wfopen_s(&f, g_logPath, L"w") == 0 && f) fclose(f);
    }

    if (const uint32_t sig = ExeSignature(); sig != 0x94BF) {
        Log("this gta_sa.exe is not version 1.0 US (0x82457C = %08X): the mod does nothing", unsigned(sig));
        return;
    }
    if (!IniInt(L"General", L"Enabled", 1, ini)) { Log("disabled in ini"); return; }
    g_speedMinutes = float(IniInt(L"General", L"Speed", 60, ini));
    g_startEntropy = float(IniInt(L"General", L"StartEntropy", 0, ini));
    if (g_startEntropy < 0) g_startEntropy = 0;
    if (g_startEntropy > 100) g_startEntropy = 100;
    g_entropy = g_startEntropy;
    g_seed = IniInt(L"General", L"Seed", 0, ini);
    g_showMeter = IniInt(L"General", L"ShowMeter", 1, ini) != 0;
    g_showNames = IniInt(L"General", L"ShowNames", 1, ini) != 0;
    g_keyReset = int(IniInt(L"General", L"KeyReset", VK_F10, ini));
    g_keyPause = int(IniInt(L"General", L"KeyPause", VK_F11, ini));
    g_keyForce = int(IniInt(L"General", L"KeyForce", VK_F12, ini));
    g_keyBlame = int(IniInt(L"General", L"KeyBlame", VK_F8, ini));
    g_keyMenu = int(IniInt(L"General", L"KeyMenu", VK_F6, ini));
    QueryPerformanceFrequency(&g_freq);
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    // No seed in the ini: a random one, short enough to type, logged so that a crash can be played again
    const bool randomSeed = g_seed == 0;
    if (randomSeed) { Rng r; r.Seed(uint32_t(t.QuadPart) ^ GetTickCount()); g_seed = 1 + r.Next() % 999999u; }
    g_runSeed = g_seed;
    g_rng.Seed(g_seed);

    Chaos::Init(path, ini, g_rng.Next());
    Modes::Init(ini);
    Survival::Init(path);
    Menu::Init({&g_speedMinutes, &g_entropy, &g_showMeter, &g_showNames, g_ini, g_keyMenu,
                [] { StopAll(); Log("repair (menu)"); }, [] { Chaos::Blame(); }});

    const bool ok1 = HookCall(SITE_GameProcess, reinterpret_cast<void*>(&HookedGameProcess), reinterpret_cast<void**>(&g_origGameProcess), EXPECT_GameProcess);
    const bool ok2 = HookCall(SITE_Render2d, reinterpret_cast<void*>(&HookedRender2d), reinterpret_cast<void**>(&g_origRender2d), EXPECT_Render2d);
    const bool ok3 = HookCall(SITE_Save, reinterpret_cast<void*>(&HookedSave), reinterpret_cast<void**>(&g_origSave), EXPECT_Save);
    const bool okD = HookCall(SITE_Drive1, reinterpret_cast<void*>(&HookedDrive1), reinterpret_cast<void**>(&g_origDrive1), EXPECT_Drive)
                   & HookCall(SITE_Drive2, reinterpret_cast<void*>(&HookedDrive2), reinterpret_cast<void**>(&g_origDrive2), EXPECT_Drive);
    Log("gear guard %d", int(okD));
    // the counter must restart at each call before the loop head can be cut
    const bool okW = HookCall(SITE_Weave1, reinterpret_cast<void*>(&HookedWeave1), reinterpret_cast<void**>(&g_origWeave1), EXPECT_Weave)
                   && HookCall(SITE_Weave2, reinterpret_cast<void*>(&HookedWeave2), reinterpret_cast<void**>(&g_origWeave2), EXPECT_Weave)
                   && PatchWeaveLoop();
    Log("traffic weave guard %d", int(okW));
    Log("path search guard %d", int(PatchPathSearch()));
    Log("death cleanup guard %d/6", PatchSectorDelete());
    Log("line of sight guard %d", int(PatchLineOfSight()));
    Log("ped type guard %d", int(PatchAddPed()));
    Log("gang size guard %d", int(PatchPlaceGroup()));
    Log("sound distance guard %d", int(PatchAtten()));
    Log("move anim guard %d", int(PatchMoveAnims()));
    Log("vehicle component guard %d/3", PatchComponents());
    if (!ok3) Log("WARNING: save hook failed, glitched values could end up in a save");
    Log("SA.Randomizer %s ready (tick hook %d, meter hook %d, speed %.0f min, start %.0f)", Version, ok1, ok2, g_speedMinutes, g_entropy);
    Log(randomSeed ? "seed %u (random: Seed=%u in the ini plays the same zones and values again)" : "seed %u (from the ini)",
        g_seed, g_seed);
}
const char* g_startedBy = "the ASI loader (InitializeASI)";
void StartOnce() {
    static bool done = false;
    if (done) return;
    done = true;
    Init();
    Log("started by %s", g_startedBy);
}

// Where a module keeps the address of a function it imports, or null.
uintptr_t* FindImport(HMODULE mod, const char* dll, const char* function) {
    auto* const base = reinterpret_cast<uint8_t*>(mod);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const DWORD imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!imports) return nullptr;
    for (auto* d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports); d->Name; ++d) {
        if (_stricmp(reinterpret_cast<const char*>(base + d->Name), dll) != 0 || !d->OriginalFirstThunk) continue;
        auto* name = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
        auto* slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk);
        for (; name->u1.AddressOfData; ++name, ++slot)
            if (!IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal) &&
                strcmp(reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + name->u1.AddressOfData)->Name, function) == 0)
                return reinterpret_cast<uintptr_t*>(&slot->u1.Function);
    }
    return nullptr;
}

// Silent's ASI Loader and others only load the file (no InitializeASI), and little is allowed inside DllMain. The
// game's WinMain begins with SystemParametersInfoA(SPI_SETFOREGROUNDLOCKTIMEOUT): the mod starts there, whatever
// loaded it.
using SysParamsFn = BOOL(WINAPI*)(UINT, UINT, PVOID, UINT);
SysParamsFn g_origSysParams = nullptr;
BOOL WINAPI HookedSysParams(UINT action, UINT param, PVOID data, UINT flags) {
    if (action == SPI_SETFOREGROUNDLOCKTIMEOUT) { g_startedBy = "the game's WinMain"; StartOnce(); }
    return g_origSysParams(action, param, data, flags);
}
void HookGameStart() {
    uintptr_t* slot = FindImport(GetModuleHandleW(nullptr), "user32.dll", "SystemParametersInfoA");
    DWORD old;
    if (!slot || !VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) return;
    g_origSysParams = reinterpret_cast<SysParamsFn>(*slot);
    *slot = reinterpret_cast<uintptr_t>(&HookedSysParams);
    VirtualProtect(slot, sizeof *slot, old, &old);
}

}  // namespace

void Log(const char* fmt, ...) {
    if (!g_log) return;
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_logPath, L"a") != 0 || !f) return;
    va_list a; va_start(a, fmt); vfprintf(f, fmt, a); va_end(a);
    fputc('\n', f); fclose(f);
}

// Called by Ultimate ASI Loader, before the game's own code.
extern "C" __declspec(dllexport) void InitializeASI() { StartOnce(); }

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { g_self = mod; DisableThreadLibraryCalls(mod); HookGameStart(); }
    if (reason == DLL_PROCESS_DETACH) Chaos::Shutdown();   // normal exit: nothing to learn
    return TRUE;
}
