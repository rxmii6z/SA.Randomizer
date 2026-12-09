#include "safety.h"
#include "common.h"
#include <cmath>

namespace {
template <class F> void ForEachIn(uintptr_t poolAddr, uintptr_t stride, F f) {
    const uintptr_t pool = Mem<uintptr_t>(poolAddr);
    if (!pool) return;
    const uintptr_t base = Mem<uintptr_t>(pool);
    const uint8_t* flags = Mem<uint8_t*>(pool + 4);
    const int size = Mem<int>(pool + 8);
    if (!base || !flags || size <= 0 || size > MaxPoolSize) return;
    for (int i = 0; i < size; ++i)
        if (!(flags[i] & 0x80)) f(base + uintptr_t(i) * stride);
}

void Fix(uintptr_t e, float maxMove) {
    float* v = &Mem<float>(e + 0x44);   // CPhysical move speed, then turn speed at +0x50
    for (int set = 0; set < 2; ++set, v += 3) {
        const float lim = set ? 0.4f : maxMove;
        if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) { v[0] = v[1] = v[2] = 0.0f; continue; }
        const float m2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
        if (m2 > lim * lim) { const float k = lim / std::sqrt(m2); v[0] *= k; v[1] *= k; v[2] *= k; }
    }
}
}  // namespace

void SafetyNet() {
    ForEachIn(VehPool, VehStride, [](uintptr_t v) { Fix(v, 2.5f); });   // 450 km/h
    ForEachIn(PedPool, PedStride, [](uintptr_t p) { Fix(p, 2.0f); });
}

// CPlaceable: the position is in the matrix (+0x14, translation at +0x30) when there is one, else in the
// placement (+0x04).
namespace {
float* PosOf(uintptr_t e) {
    const uintptr_t m = Mem<uintptr_t>(e + 0x14);
    return m ? &Mem<float>(m + 0x30) : &Mem<float>(e + 0x04);
}
bool InWorld(const float* p) {   // the map is +-3000 m; a few hundred metres more for the sea and the sky
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) && std::fabs(p[0]) < 3600.0f &&
           std::fabs(p[1]) < 3600.0f && p[2] > -150.0f && p[2] < 2500.0f;
}
uintptr_t g_guarded = 0;
float g_good[3];
bool g_hasGood = false;
}  // namespace

bool PlayerGuard() {
    const uintptr_t ped = Mem<uintptr_t>(Addr::PlayerPed);
    if (!ped) return false;
    const uintptr_t veh = (Mem<uint32_t>(ped + 0x46C) & 0x100) ? Mem<uintptr_t>(ped + 0x58C) : 0;
    const uintptr_t e = veh ? veh : ped;
    if (e != g_guarded) { g_guarded = e; g_hasGood = false; }   // got in or out: the new entity's place
    float* p = PosOf(e);
    if (InWorld(p)) {
        g_good[0] = p[0]; g_good[1] = p[1]; g_good[2] = p[2];
        g_hasGood = true;
        return false;
    }
    if (!g_hasGood) return false;
    p[0] = g_good[0]; p[1] = g_good[1]; p[2] = g_good[2] + 1.0f;
    float* v = &Mem<float>(e + 0x44);   // move and turn speed
    for (int i = 0; i < 6; ++i) v[i] = 0.0f;
    return true;
}
