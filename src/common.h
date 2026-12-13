// SA.Randomizer - shared helpers: log, random numbers, game addresses (GTA SA 1.0 US).
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwchar>

constexpr const char* Version = "0.1-test";

void Log(const char* fmt, ...);
// "00401234 gta_sa.exe+1234": an address with the module it is in (main.cpp), for the freeze and crash logs
void AddrName(uintptr_t a, char* out, size_t n);
bool IsCode(uintptr_t a);   // committed executable memory

// Small fast generator (xorshift32). Each glitch gets its own, seeded from the main one, so the sequence of
// glitches picked from a given seed does not depend on what the glitches themselves draw.
struct Rng {
    uint32_t s = 0x9E3779B9u;
    // The seed goes through a hash first: xorshift alone gives related streams for close seeds (1, 2, 3...).
    static uint32_t Hash(uint32_t x) { x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16; return x; }
    void Seed(uint32_t v) { s = Hash(v ^ 0x9E3779B9u); if (!s) s = 0x9E3779B9u; }
    uint32_t Next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float F() { return float(Next() >> 8) * (1.0f / 16777216.0f); }               // [0, 1)
    float Range(float a, float b) { return a + (b - a) * F(); }
    int Int(int n) { return n > 0 ? int(Next() % uint32_t(n)) : 0; }              // [0, n)
    bool Chance(float p) { return F() < p; }
};

template <class T> inline T& Mem(uintptr_t a) { return *reinterpret_cast<T*>(a); }

// ini: an integer (decimal or 0x hex), the default when the key is missing or not a number
inline int IniInt(const wchar_t* sec, const wchar_t* key, int def, const wchar_t* ini) {
    wchar_t buf[64];
    GetPrivateProfileStringW(sec, key, L"", buf, 64, ini);
    if (!buf[0]) return def;
    wchar_t* end = nullptr;
    const long v = wcstol(buf, &end, 0);
    return end == buf ? def : int(v);
}
inline void IniWrite(const wchar_t* sec, const wchar_t* key, int v, const wchar_t* ini) {
    wchar_t buf[16];
    swprintf_s(buf, L"%d", v);
    WritePrivateProfileStringW(sec, key, buf, ini);
}

namespace Addr {
constexpr uintptr_t GameState    = 0xC8D4C0;   // int, 9 = playing
constexpr uintptr_t MenuActive   = 0xBA67A4;   // byte, frontend menu up
constexpr uintptr_t CutsceneRun  = 0xB5F851;   // bool CCutsceneMgr::ms_running
constexpr uintptr_t PlayerPed    = 0xB7CD98;   // CWorld::Players[0].m_pPed
constexpr uintptr_t ScreenW      = 0xC17044;   // RsGlobal.maximumWidth
constexpr uintptr_t ScreenH      = 0xC17048;   // RsGlobal.maximumHeight
constexpr uintptr_t PlayerWanted = 0xB7CD9C;   // CWanted* CWorld::Players[0].m_PlayerData.m_pWanted
constexpr int WantedLevelOfs     = 0x2C;       // int CWanted::m_nWantedLevel
}

// ---- the player and entities -------------------------------------------------------------------------------
inline uintptr_t PlayerPed() { return Mem<uintptr_t>(Addr::PlayerPed); }
// FindPlayerVehicle: the ped's vehicle (+0x58C) only while the "in a vehicle" flag (0x100 of +0x46C) is set
inline uintptr_t VehicleOf(uintptr_t ped) {
    return (ped && (Mem<uint32_t>(ped + 0x46C) & 0x100)) ? Mem<uintptr_t>(ped + 0x58C) : 0;
}
inline uintptr_t PlayerVehicle() { return VehicleOf(PlayerPed()); }
// CPlaceable: the position is in the matrix (+0x14, translation at +0x30) when there is one, else in the
// placement (+0x04)
inline float* PosOf(uintptr_t e) {
    const uintptr_t m = Mem<uintptr_t>(e + 0x14);
    return m ? &Mem<float>(m + 0x30) : &Mem<float>(e + 0x04);
}
