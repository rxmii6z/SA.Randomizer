// SA.Randomizer - the game's memory goes bad, one zone at a time (GTA San Andreas 1.0 US).
//
// Zones of the game's globals (camera, physics, traffic, audio...: see zones.h and tools/zonemap.py) are picked
// by weight from the ini and corrupted for a while (chaos.cpp). Every change goes through the undo journal: F10
// puts everything back, F11 pauses, F12 starts a zone now. Nothing runs in cutscenes, menus or loading, and the
// save never sees a change. An "entropy" level (0..100) rises with play time and drives how many zones run at
// once, how hard and how long. Addresses written just before a crash or a freeze are blacklisted for good.
#include "common.h"
#include "undo.h"
#include "chaos.h"
#include "safety.h"
#include <cstdio>
#include <cstdarg>
#include <cmath>
#include <cstring>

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
int   g_keyReset = VK_F10, g_keyPause = VK_F11, g_keyForce = VK_F12, g_keyBlame = VK_F8;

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

bool FocusOk() {   // keys only while the game window is in front
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

// ---- freeze watchdog: when the game loop stops for 3 s, log where the main thread is and blacklist ---------
volatile LONG g_tickCount = 0;
volatile bool g_tickPlaying = false;
HANDLE g_mainThread = nullptr;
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
DWORD WINAPI Watchdog(LPVOID) {
    LONG last = -1; int still = 0; bool reported = false;
    for (;;) {
        Sleep(500);
        const LONG now = g_tickCount;
        if (now != last) { last = now; still = 0; reported = false; continue; }
        // the game loop also stops while its window is in the background (alt-tab): not a freeze
        if (!FocusOk()) { still = 0; continue; }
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

    if (FocusOk()) {
        if (KeyPressed(g_keyReset)) { StopAll(); g_entropy = 0.0f; Log("reset (F10)"); }
        if (KeyPressed(g_keyPause)) {
            if (Chaos::Learning()) { Chaos::StopLearning(); StopAll(); }   // F11 ends the learning, game speed back
            else { g_paused = !g_paused; if (g_paused) StopAll(); Log(g_paused ? "paused" : "resumed"); }
        }
        if (KeyPressed(g_keyForce) && !g_paused && Playing()) Chaos::Force(E01());
        if (KeyPressed(g_keyBlame)) Chaos::Blame();
    }

    const bool cut = Mem<uint8_t>(Addr::CutsceneRun) != 0;
    if (cut && !g_wasCutscene) { StopAll(); Log("cutscene: everything undone"); }
    g_wasCutscene = cut;
    g_tickPlaying = !g_paused && Playing();
    if (g_paused || !Playing()) return;

    float synced;
    if (Chaos::Synced(synced)) g_entropy = synced * 100.0f;   // Sync=1: the clock decides, the same for both players
    else if (g_speedMinutes > 0.0f) {
        g_entropy += dt * 100.0f / (g_speedMinutes * 60.0f);
        if (g_entropy > 100.0f) g_entropy = 100.0f;
    }
    Chaos::Tick(dt, E01());
    if (Chaos::AnyActive()) SafetyNet();
    static int s_rescues = 0;
    if (PlayerGuard() && ++s_rescues <= 20) Log("player thrown out of the map: put back (%d)", s_rescues);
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
    if (Chaos::Learning()) { Log("save refused: learning"); return 0; }   // never a save while learning
    Undo::Suspend();
    const char r = g_origSave(a);
    Undo::Resume();
    Log("save: glitches hidden from the save (%d values)", Undo::Count());
    return r;
}

// Learning: the main menu loads the save slot by itself, the way the menu's own "load" does it
// (CMenuManager 0x578EEA): slot check CGenericGameStorage::CheckSlotDataValid (0x5D1380), then
// DoSettingsBeforeStartingAGame (0x573330) unless +0xE9, then +0x32 and m_bLoadingData (+0x60) set: the main
// loop goes from the front end (game state 7) to loading the game. Done from CMenuManager::Process, called by
// FrontendIdle (0x53E7A5), in the game's thread.
constexpr uintptr_t SITE_MenuProcess = 0x53E7A5, EXPECT_MenuProcess = 0x57B440, MenuMgr = 0xBA6748;
using MenuProcessFn = void(__fastcall*)(uintptr_t, void*);
MenuProcessFn g_origMenuProcess = nullptr;
int g_menuFrames = 0;
void __fastcall HookedMenuProcess(uintptr_t self, void* edx) {
    g_origMenuProcess(self, edx);
    if (Mem<int>(Addr::GameState) != 7 || !Chaos::Learning()) { g_menuFrames = 0; return; }
    if (++g_menuFrames < 90) return;   // let the menu settle
    const int slot = Chaos::AutoLoadSlot();
    if (slot < 0) return;
    if (!reinterpret_cast<char(__cdecl*)(int)>(0x5D1380)(slot)) { Log("learning: save slot %d is empty or broken: load it by hand", slot + 1); return; }
    if (!Mem<uint8_t>(MenuMgr + 0xE9)) reinterpret_cast<void(__fastcall*)(uintptr_t, void*)>(0x573330)(MenuMgr, nullptr);
    Mem<uint8_t>(MenuMgr + 0x32) = 1;
    Mem<uint8_t>(0xB72910) = 0;
    Mem<uint8_t>(MenuMgr + 0x60) = 1;
    Log("learning: loading save slot %d", slot + 1);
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
void __cdecl HookedGameProcess() {
    g_origGameProcess();
    EngineTick();
}

// ---- on-screen meter ---------------------------------------------------------------------------------------
using FontF2 = void(__cdecl*)(float, float);
using FontB1 = void(__cdecl*)(uint8_t);
using FontB2 = void(__cdecl*)(uint8_t, uint8_t);
using FontU4 = void(__cdecl*)(uint32_t);
using FontF1 = void(__cdecl*)(float);
using FontPrint = void(__cdecl*)(float, float, const char*);

void DrawMeter() {
    if (!g_showMeter || Mem<int>(Addr::GameState) != 9 || Mem<uint8_t>(Addr::MenuActive) || Mem<uint8_t>(Addr::CutsceneRun)) return;
    const float w = float(Mem<int>(Addr::ScreenW)), h = float(Mem<int>(Addr::ScreenH));
    if (w < 64 || h < 64) return;
    const float sx = w / 640.0f, sy = h / 448.0f;
    reinterpret_cast<FontB1>(0x719490)(1);               // SetFontStyle
    reinterpret_cast<FontB1>(0x7195B0)(1);               // SetProportional
    reinterpret_cast<FontB2>(0x7195C0)(0, 0);            // SetBackground off
    reinterpret_cast<FontB1>(0x719600)(0);               // SetJustify off
    reinterpret_cast<FontB1>(0x719610)(2);               // SetOrientation right
    reinterpret_cast<FontF1>(0x7194D0)(w);               // SetWrapx: the screen width
    reinterpret_cast<FontF1>(0x7194F0)(0.0f);            // SetRightJustifyWrap: to the left edge (no wrap)
    reinterpret_cast<FontF1>(0x7194E0)(w);               // SetCentreSize
    reinterpret_cast<FontF1>(0x719500)(255.0f);          // SetAlphaFade
    reinterpret_cast<FontU4>(0x719510)(0xFF000000u);     // SetDropColor: black (the outline colour)
    reinterpret_cast<FontB1>(0x719590)(1);               // SetEdge: black outline (clears the drop shadow)
    reinterpret_cast<FontF1>(0x719420)(0.0f);            // SetSlant
    reinterpret_cast<FontF2>(0x719380)(0.30f * sx, 0.75f * sy);   // SetScale

    const float x = w - 12.0f * sx, step = 13.0f * sy;
    float y = h - 70.0f * sy;
    auto print = [&](const char* s, uint32_t rgba) {
        reinterpret_cast<FontU4>(0x719430)(rgba);        // SetColor, 0xAABBGGRR
        reinterpret_cast<FontPrint>(0x71A700)(x, y, s);
        y -= step;
    };
    // Bar: green -> yellow -> red with the entropy.
    const float e = E01();
    const uint32_t r = uint32_t(e < 0.5f ? 255.0f * e * 2.0f : 255.0f), g = uint32_t(e < 0.5f ? 255.0f : 255.0f * (1.0f - e) * 2.0f);
    const uint32_t col = 0xFF000000u | (40u << 16) | (g << 8) | r;
    char bar[64], line[96];
    const int filled = int(e * 20.0f + 0.5f);
    for (int i = 0; i < 20; ++i) bar[i] = i < filled ? '|' : '.';
    bar[20] = 0;
    snprintf(line, sizeof(line), g_paused ? "ENTROPY %.0f%% [%s] PAUSED" : "ENTROPY %.0f%% [%s]", g_entropy, bar);
    print(line, col);
    float synced;
    uint32_t syncSeed = 0;
    if (Chaos::Synced(synced, &syncSeed)) { snprintf(line, sizeof(line), "SYNC seed %u", syncSeed); print(line, 0xFFC8FFC8u); }
    else if (g_seed) { snprintf(line, sizeof(line), "SEED %u", g_seed); print(line, 0xFFC8C8C8u); }
    int lb, lq, lc, lr;
    if (Chaos::LearnInfo(lb, lq, lc, lr)) {
        snprintf(line, sizeof(line), Chaos::Learning() ? "LEARNING  %d batches, %d tested, %d to split, restart %d"
                                                       : "LEARNING STOPPED  %d batches, %d tested", lb, lc, lq, lr);
        print(line, 0xFF40E0FFu);
    }
    snprintf(line, sizeof(line), "%d values corrupted, %d banned, %d suspects", Chaos::Changes(), Chaos::Blacklisted(), Chaos::Suspects());
    print(line, 0xFF3030FFu);
    if (g_showNames) {
        const char* label; int writes; float left;
        for (int i = 0; Chaos::ActiveInfo(i, label, writes, left); ++i) { snprintf(line, sizeof(line), "%s %d  %.0fs", label, writes, left); print(line, 0xFFB4B4B4u); }
    }
    reinterpret_cast<VoidFn>(0x719840)();                // RenderFontBuffer

}

void __cdecl HookedRender2d() {
    g_origRender2d();
    DrawMeter();
}

// Like GetPrivateProfileInt, but also reads hex (0x79).
int IniInt(const wchar_t* sec, const wchar_t* key, int def, const wchar_t* ini) {
    wchar_t buf[64];
    GetPrivateProfileStringW(sec, key, L"", buf, 64, ini);
    if (!buf[0]) return def;
    wchar_t* end = nullptr;
    const long v = wcstol(buf, &end, 0);
    return end == buf ? def : int(v);
}

void Init() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(g_self, path, MAX_PATH);
    if (wchar_t* dot = wcsrchr(path, L'.')) *dot = 0;
    wchar_t ini[MAX_PATH];
    swprintf_s(ini, L"%s.ini", path);
    swprintf_s(g_logPath, L"%s.log", path);
    g_log = IniInt(L"General", L"Log", 1, ini) != 0;
    if (g_log) { FILE* f = nullptr; if (_wfopen_s(&f, g_logPath, L"w") == 0 && f) fclose(f); }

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
    QueryPerformanceFrequency(&g_freq);
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    g_rng.Seed(g_seed ? g_seed : uint32_t(t.QuadPart) ^ GetTickCount());

    Chaos::Init(path, ini, g_rng.Next());

    const bool ok1 = HookCall(SITE_GameProcess, reinterpret_cast<void*>(&HookedGameProcess), reinterpret_cast<void**>(&g_origGameProcess), EXPECT_GameProcess);
    const bool ok2 = HookCall(SITE_Render2d, reinterpret_cast<void*>(&HookedRender2d), reinterpret_cast<void**>(&g_origRender2d), EXPECT_Render2d);
    const bool ok3 = HookCall(SITE_Save, reinterpret_cast<void*>(&HookedSave), reinterpret_cast<void**>(&g_origSave), EXPECT_Save);
    if (Chaos::Learning())
        Log("learning: menu hook %d", int(HookCall(SITE_MenuProcess, reinterpret_cast<void*>(&HookedMenuProcess),
                                                     reinterpret_cast<void**>(&g_origMenuProcess), EXPECT_MenuProcess)));
    const bool okD = HookCall(SITE_Drive1, reinterpret_cast<void*>(&HookedDrive1), reinterpret_cast<void**>(&g_origDrive1), EXPECT_Drive)
                   & HookCall(SITE_Drive2, reinterpret_cast<void*>(&HookedDrive2), reinterpret_cast<void**>(&g_origDrive2), EXPECT_Drive);
    Log("gear guard %d", int(okD));
    // the counter must restart at each call before the loop head can be cut
    const bool okW = HookCall(SITE_Weave1, reinterpret_cast<void*>(&HookedWeave1), reinterpret_cast<void**>(&g_origWeave1), EXPECT_Weave)
                   && HookCall(SITE_Weave2, reinterpret_cast<void*>(&HookedWeave2), reinterpret_cast<void**>(&g_origWeave2), EXPECT_Weave)
                   && PatchWeaveLoop();
    Log("traffic weave guard %d", int(okW));
    if (!ok3) Log("WARNING: save hook failed, glitched values could end up in a save");
    Log("SA.Randomizer %s ready (tick hook %d, meter hook %d, speed %.0f min, start %.0f, seed %u)", Version, ok1, ok2, g_speedMinutes, g_entropy, g_seed);
}

}  // namespace

void Log(const char* fmt, ...) {
    if (!g_log) return;
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_logPath, L"a") != 0 || !f) return;
    va_list a; va_start(a, fmt); vfprintf(f, fmt, a); va_end(a);
    fputc('\n', f); fclose(f);
}

// Called by Ultimate ASI Loader outside the loader lock.
extern "C" __declspec(dllexport) void InitializeASI() {
    static bool done = false;
    if (done) return;
    done = true;
    Init();
}

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { g_self = mod; DisableThreadLibraryCalls(mod); }
    if (reason == DLL_PROCESS_DETACH) Chaos::Shutdown();   // normal exit: nothing to learn
    return TRUE;
}
