// SA.Randomizer - shared helpers: log, random numbers, game addresses (GTA SA 1.0 US).
#pragma once
#include <windows.h>
#include <cstdint>

constexpr const char* Version = "0.1-test";

void Log(const char* fmt, ...);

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

namespace Addr {
constexpr uintptr_t GameState    = 0xC8D4C0;   // int, 9 = playing
constexpr uintptr_t MenuActive   = 0xBA67A4;   // byte, frontend menu up
constexpr uintptr_t CutsceneRun  = 0xB5F851;   // bool CCutsceneMgr::ms_running
constexpr uintptr_t PlayerPed    = 0xB7CD98;   // CWorld::Players[0].m_pPed
constexpr uintptr_t ScreenW      = 0xC17044;   // RsGlobal.maximumWidth
constexpr uintptr_t ScreenH      = 0xC17048;   // RsGlobal.maximumHeight
constexpr uintptr_t Gravity      = 0x863984;   // float, 0.008 (in .rdata: read-only, Undo unprotects)
constexpr uintptr_t PlayerWanted = 0xB7CD9C;   // CWanted* CWorld::Players[0].m_PlayerData.m_pWanted
constexpr uintptr_t TimeScale    = 0xB7CB64;   // float CTimer::ms_fTimeScale
constexpr uintptr_t MsPerMinute  = 0xB7015C;   // uint32 CClock::ms_nMillisecondsPerGameMinute (1000)
constexpr uintptr_t WeatherOld   = 0xC81320;   // int16 CWeather::OldWeatherType
constexpr uintptr_t WeatherNew   = 0xC8131C;   // int16 CWeather::NewWeatherType
constexpr uintptr_t WeatherForce = 0xC81318;   // int16 CWeather::ForcedWeatherType (-1 = none)
constexpr uintptr_t CarDensity   = 0x8A5B20;   // float CCarCtrl::CarDensityMultiplier
constexpr uintptr_t PedDensity   = 0x8D2530;   // float CPopulation::PedDensityMultiplier
constexpr uintptr_t SetWanted    = 0x562470;   // void __thiscall CWanted::SetWantedLevel(int)
constexpr int WantedLevelOfs     = 0x2C;       // int CWanted::m_nWantedLevel
}
