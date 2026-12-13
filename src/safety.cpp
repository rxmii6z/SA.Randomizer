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

namespace {
bool InWorld(const float* p) {   // the map is +-3000 m; a few hundred metres more for the sea and the sky
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) && std::fabs(p[0]) < 3600.0f &&
           std::fabs(p[1]) < 3600.0f && p[2] > -150.0f && p[2] < 2500.0f;
}
uintptr_t g_guarded = 0;
float g_good[3];
bool g_hasGood = false;
}  // namespace

// The state of the player that is derived from the values a zone writes, and that undoing them does not bring
// back: the rotation in the matrix, the heading of a ped, the forces of CPhysical. Once one is NaN or absurd,
// the physics throws the player out every frame and the camera follows it into a white screen (2026-12-12:
// F8 had nothing left to undo, the screen stayed white). Rebuilt here: true when something was.
bool Finite(const float* v, int n) { for (int i = 0; i < n; ++i) if (!std::isfinite(v[i])) return false; return true; }
bool UnitAxis(const float* v) {
    if (!Finite(v, 3)) return false;
    const float l2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    return l2 > 0.8f && l2 < 1.2f;
}
bool RepairEntity(uintptr_t e, bool isPed) {
    bool fixed = false;
    float* phys = &Mem<float>(e + 0x44);   // move, turn, friction move, friction turn, force, torque: 18 floats
    for (int i = 0; i < 18; i += 3)
        if (!Finite(phys + i, 3)) { phys[i] = phys[i + 1] = phys[i + 2] = 0.0f; fixed = true; }
    if (isPed) {
        float* rot = &Mem<float>(e + 0x558);   // CPed current and aiming rotation (radians)
        for (int i = 0; i < 2; ++i)
            if (!std::isfinite(rot[i]) || std::fabs(rot[i]) > 100.0f) { rot[i] = 0.0f; fixed = true; }
    }
    const uintptr_t m = Mem<uintptr_t>(e + 0x14);
    if (!m) return fixed;
    float* right = &Mem<float>(m + 0x00);
    float* fwd = &Mem<float>(m + 0x10);
    float* up = &Mem<float>(m + 0x20);
    const float dot = Finite(right, 3) && Finite(fwd, 3) ? right[0] * fwd[0] + right[1] * fwd[1] + right[2] * fwd[2] : 9.0f;
    if (UnitAxis(right) && UnitAxis(fwd) && UnitAxis(up) && std::fabs(dot) < 0.2f) return fixed;
    // keep the heading when the forward axis still has one, upright otherwise
    float h = 0.0f;
    if (std::isfinite(fwd[0]) && std::isfinite(fwd[1]) && fwd[0] * fwd[0] + fwd[1] * fwd[1] > 1e-4f) h = std::atan2(-fwd[0], fwd[1]);
    if (isPed) { Mem<float>(e + 0x558) = h; Mem<float>(e + 0x55C) = h; }
    const float c = std::cos(h), sn = std::sin(h);
    right[0] = c;   right[1] = sn; right[2] = 0.0f;
    fwd[0] = -sn;   fwd[1] = c;    fwd[2] = 0.0f;
    up[0] = 0.0f;   up[1] = 0.0f;  up[2] = 1.0f;
    return true;
}

bool RepairPlayer() {
    const uintptr_t ped = Mem<uintptr_t>(Addr::PlayerPed);
    if (!ped) return false;
    bool fixed = RepairEntity(ped, true);
    if (const uintptr_t veh = VehicleOf(ped)) fixed |= RepairEntity(veh, false);
    return fixed;
}

// TheCamera (CCamera 0xB6F028): a CPlaceable too. Once its matrix is NaN, the smoothing of the follow camera
// keeps it NaN forever: white screen. CCamera::Restore (0x50B930, thiscall; what the scripts call after a
// cutscene) puts the follow camera back behind the player.
constexpr uintptr_t TheCamera = 0xB6F028, CamRestore = 0x50B930;
bool CameraBroken() {
    const uintptr_t m = Mem<uintptr_t>(TheCamera + 0x14);
    const float* v = m ? &Mem<float>(m) : &Mem<float>(TheCamera + 0x04);
    if (!m) return !Finite(v, 3);
    return !Finite(v, 3) || !Finite(v + 4, 3) || !Finite(v + 8, 3) || !Finite(v + 12, 3);
}
void RestoreCamera() { reinterpret_cast<void(__thiscall*)(uintptr_t)>(CamRestore)(TheCamera); }

// The matrix is only the result: each frame the follow camera builds it from its CCam (3 of them at +0x174,
// 0x238 each: angles, speeds, distances, source, front, FOV...), smoothed from the frame before. One NaN in
// there and the matrix is NaN again the next frame, whatever was undone (2026-12-13: white screen for good,
// every write undone, F8 restored the matrix 20 times). Every value of the camera that is not finite goes to 0,
// then each CCam gets CCam::Init (0x50E490: front, up, mode, distance...) and a sane FOV. -1 (0xFFFFFFFF) is
// an integer, not a NaN of the maths: it stays.
constexpr uintptr_t CamInit = 0x50E490, CamsOfs = 0x174, CamSize = 0x238, CameraSize = 0xD78, CamFovOfs = 0xB4;
int SweepCamera() {
    int fixed = 0;
    char where[160] = "";
    int len = 0;
    for (uintptr_t o = 0x04; o + 4 <= CameraSize; o += 4) {   // from the placement on (vtable at 0)
        uint32_t& v = Mem<uint32_t>(TheCamera + o);
        if ((v & 0x7F800000u) != 0x7F800000u || v == 0xFFFFFFFFu) continue;
        if (fixed < 10 && len < 140) len += snprintf(where + len, sizeof where - len, " +%X", unsigned(o));
        v = 0;
        ++fixed;
    }
    for (int c = 0; c < 3; ++c) {
        const uintptr_t cam = TheCamera + CamsOfs + CamSize * uintptr_t(c);
        reinterpret_cast<void(__thiscall*)(uintptr_t)>(CamInit)(cam);
        float& fov = Mem<float>(cam + CamFovOfs);
        if (!(fov >= 10.0f && fov <= 170.0f)) fov = 70.0f;
    }
    static int s_logged = 0;
    if (fixed && ++s_logged <= 10) Log("camera: %d values were not finite, set to 0 (at%s), the 3 cams re-initialised", fixed, where);
    return fixed;
}

bool RepairCamera(bool force) {
    if (!force && !CameraBroken()) return false;
    SweepCamera();
    const uintptr_t m = Mem<uintptr_t>(TheCamera + 0x14);
    if (m && CameraBroken()) {   // a sane matrix first: Restore keeps the position as its start
        float* v = &Mem<float>(m);
        const float id[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        for (int i = 0; i < 12; ++i) if (i % 4 != 3) v[i] = id[i];
        const uintptr_t ped = Mem<uintptr_t>(Addr::PlayerPed);
        if (ped) { const float* p = PosOf(ped); if (InWorld(p)) { v[12] = p[0]; v[13] = p[1] - 4.0f; v[14] = p[2] + 2.0f; } }
    }
    RestoreCamera();
    return true;
}

// CWorld::FindGroundZFor3DCoord (0x5696C0, cdecl): a line from (x, y, z) down to -1000 against the buildings;
// found tells whether it hit something.
using GroundFn = float(__cdecl*)(float, float, float, bool*, uintptr_t*);
float GroundBelow(float x, float y, float z, bool& found) {
    found = false;
    return reinterpret_cast<GroundFn>(0x5696C0)(x, y, z, &found, nullptr);
}

// The nearest ground around (x, y): rings of 8 to 256 m, from 1000 m high (a roof counts). Collision is only
// loaded around the player, so a far ring finds nothing and a near one is tried first anyway.
bool FindGroundNear(float x, float y, float out[3]) {
    static const float rings[] = {0.0f, 8.0f, 16.0f, 32.0f, 64.0f, 128.0f, 256.0f};
    for (float r : rings) {
        const int n = r > 0.0f ? 12 : 1;
        for (int k = 0; k < n; ++k) {
            const float a = 6.2831853f * float(k) / float(n);
            const float px = x + r * std::cos(a), py = y + r * std::sin(a);
            if (std::fabs(px) > 2990.0f || std::fabs(py) > 2990.0f) continue;
            bool found;
            const float gz = GroundBelow(px, py, 1000.0f, found);
            if (found && std::isfinite(gz) && gz > -100.0f) { out[0] = px; out[1] = py; out[2] = gz + 1.5f; return true; }
        }
    }
    return false;
}

float g_ground[3];          // the last place the player stood on ground that was there
bool g_hasGround = false;
DWORD g_groundAt = 0;

// Put the player (or the vehicle) on the nearest ground: around where it is, else around where it last stood
// on ground, else back to the last place inside the map.
bool Rescue(uintptr_t e, float* p) {
    float to[3];
    const bool here = std::isfinite(p[0]) && std::isfinite(p[1]) && FindGroundNear(p[0], p[1], to);
    if (!here && !(g_hasGround && FindGroundNear(g_ground[0], g_ground[1], to))) {
        // No ground found at all: the collision around is not loaded (2026-12-13: put back again and again into
        // the same void, forever). CStreaming::LoadSceneCollision (0x40ED80, cdecl, CVector*) loads it now,
        // with the buildings, around the last ground (or here), and the search runs once more.
        float at[3] = {p[0], p[1], p[2]};
        if (g_hasGround) { at[0] = g_ground[0]; at[1] = g_ground[1]; at[2] = g_ground[2]; }
        else if (g_hasGood) { at[0] = g_good[0]; at[1] = g_good[1]; at[2] = g_good[2]; }
        if (std::isfinite(at[0]) && std::isfinite(at[1]) && std::isfinite(at[2])) {
            static int s_loads = 0;
            if (++s_loads <= 10) Log("no ground around the player: collision loaded at %.0f %.0f %.0f", at[0], at[1], at[2]);
            reinterpret_cast<void(__cdecl*)(const float*)>(0x40ED80)(at);
            if (FindGroundNear(at[0], at[1], to)) goto found;
        }
        if (g_hasGround) { to[0] = g_ground[0]; to[1] = g_ground[1]; to[2] = g_ground[2] + 1.0f; }
        else if (g_hasGood) { to[0] = g_good[0]; to[1] = g_good[1]; to[2] = g_good[2] + 1.0f; }
        else return false;
    }
found:
    p[0] = to[0]; p[1] = to[1]; p[2] = to[2];
    float* v = &Mem<float>(e + 0x44);   // move and turn speed
    for (int i = 0; i < 6; ++i) v[i] = 0.0f;
    return true;
}

bool PlayerGuard() {
    const uintptr_t ped = Mem<uintptr_t>(Addr::PlayerPed);
    if (!ped) return false;
    const uintptr_t veh = VehicleOf(ped);
    const uintptr_t e = veh ? veh : ped;
    if (e != g_guarded) { g_guarded = e; g_hasGood = false; }   // got in or out: the new entity's place
    float* p = PosOf(e);
    if (!InWorld(p)) return Rescue(e, p);
    if (p[2] > -10.0f) {   // falling under the sea is not a good place: put back there, falling again (2026-12-13)
        g_good[0] = p[0]; g_good[1] = p[1]; g_good[2] = p[2];
        g_hasGood = true;
    }
    const DWORD now = GetTickCount();
    if (now - g_groundAt > 500) {   // twice a second: standing on real ground here?
        g_groundAt = now;
        bool found;
        const float gz = GroundBelow(p[0], p[1], p[2] + 1.0f, found);
        if (found && p[2] - gz < 3.0f) { g_ground[0] = p[0]; g_ground[1] = p[1]; g_ground[2] = gz; g_hasGround = true; }
    }
    // Falling into the void: fast, below the sea, and no ground at all under it (the collision around is gone,
    // or not loaded at a spawn). Skydiving and sinking cars are slower or above something.
    const float vz = Mem<float>(e + 0x4C);
    if (p[2] < -20.0f && vz < -0.3f) {
        bool found;
        GroundBelow(p[0], p[1], p[2] + 2.0f, found);
        if (!found) return Rescue(e, p);
    }
    return false;
}
