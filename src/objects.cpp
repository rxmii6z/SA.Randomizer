#include "objects.h"
#include "safety.h"
#include "undo.h"
#include "zones.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_set>
#include <vector>
#include <windows.h>

namespace Objects {
namespace {

bool g_playable = true;
std::unordered_set<uint32_t> g_ptrKeys;   // kind<<16 | dword offset seen holding a pointer

// Sources: where the objects are.
enum Kind : uint8_t {
    K_PedPool, K_VehPool, K_Handling, K_WeaponInfo, K_ModelInfo,
    K_ObjPool, K_VehModel, K_ColModel, K_ColSphere, K_ColBox, K_ColVertex, K_PathNode, K_NearCol, K_NearMesh,
    KindCount
};
const char* const KindName[KindCount] = {"ped", "vehicle", "handling", "weaponinfo", "modelinfo", "object",
                                         "vehmodel", "colmodel", "colsphere", "colbox", "colvertex", "pathnode",
                                         "nearcol", "nearmesh"};

constexpr uintptr_t ObjPool = 0xB7449C, ObjStride = 0x19C;   // CPools::ms_pObjectPool, CObject (0x40951A)
constexpr uintptr_t ModelPtrs = 0xA9B0C8;                     // CModelInfo::ms_modelInfoPtrs[20000]
constexpr uintptr_t ThePaths = 0x96F050;                      // CPathFind
// CPathFind: node arrays per area +0x804, node counts +0xFA4 (vehicle nodes +0x10C4 first, then peds);
// CPathNode 0x1C: position int16 x,y,z at +8 (1/8 m), path width +0x16 (CPathFind::FindNodeClosestToCoors 0x452853)
constexpr uintptr_t PathNodes = ThePaths + 0x804, PathCount = ThePaths + 0xFA4;

// A byte range [lo, hi) of every object of a kind, given to a zone. The ranges follow the class layout:
// CEntity header 0x00..0x44 (vtable, matrix, RW object, flags, model index) is nobody's.
struct Range { uint8_t zone; Kind kind; uint16_t lo, hi; };
const Range Ranges[] = {
    // CPhysical (peds, vehicles, objects): speeds, forces, mass, drag, buoyancy, centre of mass...
    {Z_Physics, K_PedPool, 0x44, 0x9C}, {Z_Physics, K_PedPool, 0xA0, 0xB8},
    {Z_Physics, K_VehPool, 0x44, 0x9C}, {Z_Physics, K_VehPool, 0xA0, 0xB8},
    {Z_Physics, K_ObjPool, 0x44, 0x9C}, {Z_Physics, K_ObjPool, 0xA0, 0xB8},
    {Z_Physics, K_ObjPool, 0x138, 0x17C},   // CObject: health, break state, object flags... (0x17C on: the fields
                                            // of its subclasses, cutscene and hand objects, projectiles: pointers)
    // ... elasticity, then the collision records, impulses, damage and contact entities
    {Z_Collision, K_PedPool, 0x9C, 0xA0}, {Z_Collision, K_PedPool, 0xB8, 0x138},
    {Z_Collision, K_VehPool, 0x9C, 0xA0}, {Z_Collision, K_VehPool, 0xB8, 0x138},
    {Z_Collision, K_ObjPool, 0x9C, 0xA0}, {Z_Collision, K_ObjPool, 0xB8, 0x138},
    // collision models of every model: bounding box and sphere, the spheres, the boxes, the mesh
    // the bounding box min.x/min.y (0x00-0x08) and max.x/max.y (0x0C-0x14) are left out: CEntity::Remove
    // finds the sectors a building or dummy is in from them (GetBoundRect). Changed while it is in the world,
    // it is taken out of the wrong sectors and stays in its own once freed: the ghosts that crash the death
    // cleanup (0x49646550, 2026-12-13, three times). Their heights and the bounding sphere still change.
    {Z_Collision, K_ColModel, 0x08, 0x0C}, {Z_Collision, K_ColModel, 0x14, 0x28}, {Z_Collision, K_ColSphere, 0x00, 0x10},
    {Z_Collision, K_ColBox, 0x00, 0x18}, {Z_Collision, K_ColVertex, 0, 6}, {Z_Collision, K_ColVertex, 0, 6},
    // CPed's own part: AI, intelligence, stats, health, weapons slots, anims... Not its audio entities (ped
    // sounds +0x13C, speech +0x294, weapon sounds +0x394): bank and slot numbers, sound ids. A wrong one is
    // CAEAudioHardware::IsSoundBankLoaded reading out of its table (0x4E0239, 2026-12-12), never a glitch.
    {Z_Peds, K_PedPool, 0x138, 0x13C}, {Z_Peds, K_PedPool, 0x440, 0x7C4},
    // CVehicle and its subclass (automobile, bike, boat...), the autopilot cut out. Not the audio entity
    // (CAEVehicleAudioEntity +0x138..0x384: the engine bank and slot at +0x218 crashed there) nor the handling
    // pointers after it.
    {Z_Vehicles, K_VehPool, 0x428, 0xA18},
    // the whole handling entry of every model, and the vehicle model infos (wheels, seats, colours, parts...)
    {Z_Vehicles, K_Handling, 0x00, 0xE0}, {Z_Vehicles, K_VehModel, 0x20, 0x308},
    // CAutoPilot (CVehicle +0x390, 0x98 bytes): path nodes, driving style, cruise speed, mission...
    {Z_Traffic, K_VehPool, 0x390, 0x428},
    // the road network itself: where the nodes are, how wide the roads are
    {Z_Traffic, K_PathNode, 0x08, 0x0E}, {Z_Traffic, K_PathNode, 0x08, 0x0E}, {Z_Traffic, K_PathNode, 0x16, 0x17},
    // CWeaponInfo: ranges, flags, clip, damage, fire offset, accuracy, speeds, anim times, radius, spread. Not the
    // numbers that index something (fire type +0x00, model ids +0x0C/+0x10, slot +0x14, anim group +0x1C,
    // skill +0x30, stat +0x34, aim offset and combos +0x6C): a wrong one is a crash, never a glitch.
    {Z_Weapons, K_WeaponInfo, 0x04, 0x0C}, {Z_Weapons, K_WeaponInfo, 0x18, 0x1C},
    {Z_Weapons, K_WeaponInfo, 0x20, 0x30}, {Z_Weapons, K_WeaponInfo, 0x38, 0x6C},
    // CBaseModelInfo: alpha +0x0C and flags +0x12 (Visual); collision, draw distance (Lod). Not the name hash
    // +0x04, the ref count +0x08, the txd +0x0A, the 2dfx count and index +0x0D, the object info +0x10: the
    // streaming frees a model still in use and CBaseModelInfo::RemoveRef crashes (0x4C4BB0, both test PCs).
    {Z_Visual, K_ModelInfo, 0x0C, 0x0D}, {Z_Visual, K_ModelInfo, 0x12, 0x14}, {Z_Lod, K_ModelInfo, 0x14, 0x1C},
    // the world around the player: the collision mesh and the drawn mesh of the buildings and objects there
    {Z_Deform, K_NearCol, 0, 6}, {Z_Deform, K_NearMesh, 0, 12}, {Z_Deform, K_NearMesh, 0, 12},
};
constexpr int RangeCount = int(sizeof Ranges / sizeof Ranges[0]);

// Fields inside the ranges that hold a number the game looks something up with: a model, a txd, a weapon
// type, a slot. Changing one is a crash when the object goes, never a glitch (2026-12-12, two PCs).
struct Hole { Kind kind; uint16_t lo, hi; };
const Hole Holes[] = {
    // CBaseModelInfo flags (+0x12, from gta-reversed): the second byte is the special type (glass, tree...),
    // the vehicle mod slot, "owns its collision model" of clumps. The first byte has "owns its collision model"
    // too (bit 5), "is a LOD" (bit 7) and "pre-rendered" (bit 0): kept by ModelFlagsKeep below. A model that
    // takes a shared collision for its own frees it on unload, and the next user reads freed memory.
    {K_ModelInfo, 0x13, 0x14},
    // CPhysical's collision part (layout from gta-reversed, 0x138 = sizeof): the count of entities it touched
    // bounds a loop over a 6-slot array, the surface type indexes the surface table, the rest are pointers.
    // The same in the three pools. (2026-12-13: an entity freed but still in a sector list, 0x49646550 twice.)
    {K_PedPool, 0xB8, 0xD4}, {K_VehPool, 0xB8, 0xD4}, {K_ObjPool, 0xB8, 0xD4},   // fake physics, count, surface,
                                                                              // collided entities
    {K_PedPool, 0xDC, 0xE0}, {K_VehPool, 0xDC, 0xE0}, {K_ObjPool, 0xDC, 0xE0},   // damage entity
    {K_PedPool, 0xF8, 0x100}, {K_VehPool, 0xF8, 0x100}, {K_ObjPool, 0xF8, 0x100},   // piece type, attached to
    {K_PedPool, 0x128, 0x12C}, {K_VehPool, 0x128, 0x12C}, {K_ObjPool, 0x128, 0x12C},   // ignored collision
    {K_PedPool, 0x134, 0x138}, {K_VehPool, 0x134, 0x138}, {K_ObjPool, 0x134, 0x138},   // shadow data
    // CObject (size 0x17C; layout from gta-reversed, anchors +0x14A and +0x16A seen in ~CObject)
    {K_ObjPool, 0x13C, 0x140},   // object type (mission, temp...): decides when and how it is removed
    {K_ObjPool, 0x144, 0x14C},   // col damage effect, special col response (switches), garage door index, last
                                 // weapon type, col lighting, ref model index (+0x14A: ~CObject 0x59F73A ->
                                 // RemoveRef 0x4C4BB0, Momo's PC)
    {K_ObjPool, 0x168, 0x16C},   // streamed script brain, remap txd (+0x16A: ~CObject -> CTxdStore::RemoveRef)
    // CPed (size 0x79C; anchors: health +0x540, rotation +0x558, vehicle +0x58C, weapons +0x5A0)
    {K_PedPool, 0x484, 0x485},   // created by
    {K_PedPool, 0x4D4, 0x4D8},   // anim group: an index (4 points on the test PCs)
    {K_PedPool, 0x4F4, 0x4F8},   // weapon object, its model freed at 0x5E3A08
    {K_PedPool, 0x530, 0x53C},   // ped state, move state, swim move state: jump tables
    {K_PedPool, 0x598, 0x59C},   // ped type: index into the ped types
    {K_PedPool, 0x70C, 0x714},   // saved and delayed weapon types
    {K_PedPool, 0x718, 0x719},   // active weapon slot: an index into the slots
    {K_PedPool, 0x72C, 0x72F},   // weapon skill, fighting style, attack moves: indexes into the fight tables
    {K_PedPool, 0x740, 0x744},   // weapon model id
    {K_PedPool, 0x754, 0x755},   // body part to remove
    {K_PedPool, 0x760, 0x761},   // last weapon type that hit it
    {K_PedPool, 0x794, 0x796},   // streamed script brain
    // CVehicle (layout from gta-reversed, MIT; anchors: driver +0x460, health +0x4C0, size 0x5A0)
    {K_VehPool, 0x438, 0x458},   // extras and the 15 upgrades: model ids
    {K_VehPool, 0x484, 0x48C},   // passengers in, getting in/out, max passengers (the loop over the seats:
                                 // 0x6E2BEE, 2026-12-12), windows, nitro, special col model index
    {K_VehPool, 0x4AC, 0x4B0},   // road block peds: position index and count
    {K_VehPool, 0x508, 0x50C},   // last weapon type that hit it: looked up in the weapon infos
    {K_VehPool, 0x514, 0x518},   // vehicle weapon in use
    // CAutoPilot at +0x390 (0x98 bytes, Traffic zone): the route is road node and link numbers
    // (2026-12-13: a garbage area number sent CCarCtrl::PickNextNodeRandomly 0x42E09C off the node arrays)
    {K_VehPool, 0x390, 0x39C},   // current, starting and ending node addresses (area, node)
    {K_VehPool, 0x3A4, 0x3AA},   // current, next and previous link addresses
    {K_VehPool, 0x3B4, 0x3BC},   // lane numbers, driving style, car mission, temp action: indexes and switches
    {K_VehPool, 0x3C4, 0x3C6},   // temp action mode, mission mode counter
    {K_VehPool, 0x3F8, 0x425},   // path find nodes (8 addresses) and their count, target and obstructing
                                 // entity pointers, vehicle recording id
    {K_VehPool, 0x590, 0x59C},   // vehicle type and subtype (which class the game takes it for), remap txds
    // CAutomobile (anchors from gta-reversed: damage manager +0x5A0, wheel col points +0x724, flags +0x868,
    // audio revs +0x964). On a bike or a boat these bytes are other fields: they are just left alone too.
    {K_VehPool, 0x5A5, 0x5B8},   // wheel, door, light and panel status (the engine status +0x5A4 stays)
    {K_VehPool, 0x5C0, 0x5C2}, {K_VehPool, 0x5D8, 0x5DA}, {K_VehPool, 0x5F0, 0x5F2},   // doors: axis, state
    {K_VehPool, 0x608, 0x60A}, {K_VehPool, 0x620, 0x622}, {K_VehPool, 0x638, 0x63A},
    {K_VehPool, 0x714, 0x716},   // swinging chassis: axis, state
    {K_VehPool, 0x6AC, 0x6B0}, {K_VehPool, 0x6CC, 0x6D0}, {K_VehPool, 0x6EC, 0x6F0},   // panels: frame id, axis
    {K_VehPool, 0x810, 0x828},   // skidmark types, blood and mud states of the wheels
    {K_VehPool, 0x960, 0x963},   // wheels touching, drive wheels on the ground
    {K_VehPool, 0x968, 0x978},   // wheel states
};
bool InHole(Kind kind, uint32_t ofs, int size) {   // to the byte: a hole does not take its neighbours with it
    const uint32_t lo = ofs, hi = ofs + uint32_t(size);
    for (const Hole& h : Holes)
        if (h.kind == kind && lo < h.hi && hi > h.lo) return true;
    if (kind == K_PedPool && lo < 0x5A0 + 13 * 0x1C && hi > 0x5A0) {
        const uint32_t in = (lo < 0x5A0 ? 0 : lo - 0x5A0) % 0x1C;
        if (in < 8) return true;   // CWeapon slots (13 x 0x1C): type +0 (weapon infos), state +4 (a switch)
    }
    return false;
}

int g_ranges[ZoneCount][16];   // per zone: indexes into Ranges (picked evenly: small ones get their turn)
int g_rangeCount[ZoneCount];
int g_bytes[ZoneCount];

uintptr_t HandlingBase() {   // CVehicle::SetModelIndex "lea eax, [eax + table]" (a limit adjuster moves it)
    const uint8_t* p = reinterpret_cast<const uint8_t*>(0x6B0BA2);
    return (p[0] == 0x8D && p[1] == 0x80) ? *reinterpret_cast<const uint32_t*>(p + 2) : 0xC2B9DC;
}


// A random live object of a pool.
bool PoolPick(uintptr_t poolAddr, uintptr_t stride, Rng& rng, uintptr_t& obj, uint16_t& slot, uint32_t& gen) {
    const uintptr_t pool = Mem<uintptr_t>(poolAddr);
    if (!pool) return false;
    const uintptr_t base = Mem<uintptr_t>(pool);
    const uint8_t* flags = Mem<uint8_t*>(pool + 4);
    const int size = Mem<int>(pool + 8);
    if (!base || !flags || size <= 0 || size > MaxPoolSize) return false;
    for (int tries = 0; tries < 16; ++tries) {
        const int i = rng.Int(size);
        if (flags[i] & 0x80) continue;
        obj = base + uintptr_t(i) * stride;
        if (g_playable && (obj == PlayerPed() || obj == PlayerVehicle())) continue;
        slot = uint16_t(i);
        gen = flags[i];
        return true;
    }
    return false;
}

bool PointsToMemory(uint32_t v) {
    if (v < 0x10000 || v >= 0x80000000u) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    return VirtualQuery(reinterpret_cast<void*>(uintptr_t(v)), &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT;
}

bool LooksLikeFloat(uint32_t bits) {
    float f;
    memcpy(&f, &bits, 4);
    const float a = std::fabs(f);
    return std::isfinite(f) && a > 1e-5f && a < 1e7f;
}

uintptr_t ColModelOf(int id) {   // CBaseModelInfo +0x14
    const uintptr_t mi = Mem<uintptr_t>(ModelPtrs + 4u * uintptr_t(id));
    return mi ? Mem<uintptr_t>(mi + 0x14) : 0;
}

// CCollisionData (CColModel +0x2C, see 0x411B40): counts u16 spheres +0, boxes +2, triangles +4; arrays:
// spheres +0x08 (0x14 each), boxes +0x0C (0x1C each), vertices +0x14 (int16 x,y,z, 1/128 m), triangles +0x18
// (u16 a,b,c, then surface and light: 8 each).
struct ColPick { uintptr_t col, data; int id; };
void ListNear();
extern std::vector<uint16_t> g_near;
extern DWORD g_nearAt;
// Mostly (85 %) a model around the player, or the change would land on one of 20000 models, far away; the
// surroundings are this game's own, so that pick uses the local stream (local = true).
bool PickCol(Rng& rng, Rng& localRng, bool needData, ColPick& c, bool& local) {
    if (GetTickCount() - g_nearAt > 1000) ListNear();
    for (int tries = 0; tries < 16; ++tries) {
        local = !g_near.empty() && localRng.Int(100) < 85;
        c.id = local ? g_near[localRng.Int(int(g_near.size()))] : rng.Int(20000);
        c.col = ColModelOf(c.id);
        if (!c.col || !PointsToMemory(uint32_t(c.col))) continue;
        c.data = Mem<uintptr_t>(c.col + 0x2C);
        if (needData && (!c.data || !PointsToMemory(uint32_t(c.data)))) continue;
        return true;
    }
    return false;
}

// ---- the world around the player ----------------------------------------------------------------------------
// Models of the buildings (0xB74498), dummies (0xB744A0) and objects within NearRadius of the player, listed
// again every second. CEntity: model index int16 +0x22. Pools of 0x38-byte entities (CBuilding, CDummy).
constexpr uintptr_t BuildingPool = 0xB74498, DummyPool = 0xB744A0, EntityStride = 0x38;
constexpr float NearRadius = 70.0f;
std::vector<uint16_t> g_near;
DWORD g_nearAt = 0;


void ListNear() {
    g_nearAt = GetTickCount();
    g_near.clear();
    const uintptr_t ped = Mem<uintptr_t>(Addr::PlayerPed);
    if (!ped) return;
    const float* p = PosOf(ped);
    const float px = p[0], py = p[1], r2 = NearRadius * NearRadius;
    std::unordered_set<uint16_t> seen;
    auto scan = [&](uintptr_t poolAddr, uintptr_t stride) {
        const uintptr_t pool = Mem<uintptr_t>(poolAddr);
        if (!pool) return;
        const uintptr_t base = Mem<uintptr_t>(pool);
        const uint8_t* flags = Mem<uint8_t*>(pool + 4);
        const int size = Mem<int>(pool + 8);
        if (!base || !flags || size <= 0 || size > MaxPoolSize) return;
        for (int i = 0; i < size; ++i) {
            if (flags[i] & 0x80) continue;
            const uintptr_t e = base + uintptr_t(i) * stride;
            const float* q = PosOf(e);
            const float dx = q[0] - px, dy = q[1] - py;
            if (dx * dx + dy * dy > r2) continue;
            const int id = Mem<int16_t>(e + 0x22);
            if (id > 0 && id < 20000 && seen.insert(uint16_t(id)).second) g_near.push_back(uint16_t(id));
        }
    };
    scan(BuildingPool, EntityStride);
    scan(DummyPool, EntityStride);
    scan(ObjPool, ObjStride);
}

// The drawn mesh of an atomic model (CBaseModelInfo +0x1C: RpAtomic, type byte 1; clumps are left alone).
// RpAtomic +0x18 geometry; RpGeometry: lock flags +0x0C, vertex count +0x14, morph target +0x5C, whose
// vertices (RwV3d) are at +0x14 (RpAtomicSetGeometry 0x74B151, RpGeometryLock 0x74C7D0).
uintptr_t GeometryOf(int id) {
    const uintptr_t mi = Mem<uintptr_t>(ModelPtrs + 4u * uintptr_t(id));
    if (!mi) return 0;
    const uintptr_t atomic = Mem<uintptr_t>(mi + 0x1C);
    if (!atomic || Mem<uint8_t>(atomic) != 1) return 0;
    const uintptr_t geo = Mem<uintptr_t>(atomic + 0x18);
    if (!geo || !PointsToMemory(uint32_t(geo))) return 0;
    return geo;
}

// A changed vertex is only seen once the geometry is instanced again: lock + unlock the vertices.
struct Touched { uint16_t id; uintptr_t geo; };
std::vector<Touched> g_touched;
bool g_meshDirty = false;
void Reinstance(uintptr_t geo) {
    reinterpret_cast<uintptr_t(__cdecl*)(uintptr_t, int)>(0x74C7D0)(geo, 2);   // RpGeometryLock(vertices)
    reinterpret_cast<uintptr_t(__cdecl*)(uintptr_t)>(0x74C800)(geo);            // RpGeometryUnlock
}

int16_t Nudge(int16_t v, float metres, float unit, Rng& rng) {   // v + up to +-metres, in the array's units
    int n = int(v) + int(rng.Range(-1.0f, 1.0f) * metres * unit);
    n = n < -32768 ? -32768 : n > 32767 ? 32767 : n;
    return int16_t(n);
}
}  // namespace

void Init(bool playable) {
    g_playable = playable;
    for (int r = 0; r < RangeCount; ++r) {
        const int z = Ranges[r].zone;
        if (g_rangeCount[z] < 16) g_ranges[z][g_rangeCount[z]++] = r;
        g_bytes[z] += Ranges[r].hi - Ranges[r].lo;
    }
}

int Bytes(int zone) { return g_bytes[zone]; }

bool Pick(int zone, Rng& shared, Rng& local, float s, Target& t) {
    if (!g_rangeCount[zone]) return false;
    const Range* r = &Ranges[g_ranges[zone][shared.Int(g_rangeCount[zone])]];
    const bool pool = r->kind == K_PedPool || r->kind == K_VehPool || r->kind == K_ObjPool;
    Rng* rngOut = pool ? &local : &shared;   // the collision picks around the player switch to the local stream
    uintptr_t obj = 0;
    t = Target{};
    t.shared = !pool;
    switch (r->kind) {
    case K_PedPool:
        if (!PoolPick(PedPool, PedStride, *rngOut, obj, t.slot, t.gen)) return false;
        t.pool = 1;
        break;
    case K_VehPool:
        if (!PoolPick(VehPool, VehStride, *rngOut, obj, t.slot, t.gen)) return false;
        t.pool = 2;
        break;
    case K_ObjPool:
        if (!PoolPick(ObjPool, ObjStride, *rngOut, obj, t.slot, t.gen)) return false;
        t.pool = 3;
        break;
    case K_Handling: obj = HandlingBase() + 0xE0u * uintptr_t(rngOut->Int(210)); break;
    case K_WeaponInfo: obj = 0xC8AAB8u + 0x70u * uintptr_t(rngOut->Int(80)); break;
    case K_ModelInfo: t.slot = uint16_t(rngOut->Int(20000)); obj = Mem<uintptr_t>(ModelPtrs + 4u * uintptr_t(t.slot)); break;
    case K_VehModel: t.slot = uint16_t(400 + rngOut->Int(212)); obj = Mem<uintptr_t>(ModelPtrs + 4u * uintptr_t(t.slot)); break;
    case K_ColModel: {
        ColPick c;
        bool loc;
        if (!PickCol(*rngOut, local, false, c, loc)) return false;
        if (loc) { t.shared = false; rngOut = &local; }
        obj = c.col;
        t.pool = 4; t.slot = uint16_t(c.id); t.gen = uint32_t(c.col);
        break;
    }
    case K_ColSphere: case K_ColBox: {
        ColPick c;
        bool loc;
        if (!PickCol(*rngOut, local, true, c, loc)) return false;
        if (loc) { t.shared = false; rngOut = &local; }
        const bool sphere = r->kind == K_ColSphere;
        const int n = Mem<uint16_t>(c.data + (sphere ? 0 : 2));
        const uintptr_t arr = Mem<uintptr_t>(c.data + (sphere ? 0x08 : 0x0C));
        if (n <= 0 || n > 10000 || !arr) return false;
        obj = arr + uintptr_t(rngOut->Int(n)) * (sphere ? 0x14u : 0x1Cu);
        t.pool = 5; t.slot = uint16_t(c.id); t.gen = uint32_t(c.data);
        break;
    }
    case K_ColVertex: {   // a corner of a random triangle of the mesh moves by up to a few metres
        ColPick c;
        bool loc;
        if (!PickCol(*rngOut, local, true, c, loc)) return false;
        Rng& vr = loc ? local : *rngOut;
        if (loc) t.shared = false;
        const int n = Mem<uint16_t>(c.data + 4);
        const uintptr_t verts = Mem<uintptr_t>(c.data + 0x14), tris = Mem<uintptr_t>(c.data + 0x18);
        if (n <= 0 || n > 60000 || !verts || !tris) return false;
        const uint16_t v = Mem<uint16_t>(tris + uintptr_t(vr.Int(n)) * 8u + 2u * uintptr_t(vr.Int(3)));
        const int axis = vr.Int(3);
        t.addr = uint32_t(verts + uintptr_t(v) * 6u + 2u * uintptr_t(axis));
        t.key = 0xF0000000u | (uint32_t(K_ColVertex) << 16) | uint32_t(axis * 2);
        t.pool = 8; t.slot = uint16_t(c.id); t.gen = uint32_t(verts);   // tied to the vertex array, as below
        t.type = T_u16; t.direct = true;
        int16_t o;
        if (!Undo::Original(t.addr, &o, 2)) o = Mem<int16_t>(t.addr);
        t.value = uint16_t(Nudge(o, 0.3f + 3.0f * s, 128.0f, vr));
        return true;
    }
    case K_NearCol: case K_NearMesh: {   // everyone has their own surroundings: local stream
        if (GetTickCount() - g_nearAt > 1000) ListNear();
        if (g_near.empty()) return false;
        Rng& lr = local;
        const int id = g_near[lr.Int(int(g_near.size()))];
        t.shared = false;
        t.slot = uint16_t(id);
        if (r->kind == K_NearCol) {   // a corner of the collision mesh, by up to 1..6 m
            const uintptr_t col = ColModelOf(id);
            if (!col || !PointsToMemory(uint32_t(col))) return false;
            const uintptr_t data = Mem<uintptr_t>(col + 0x2C);
            if (!data || !PointsToMemory(uint32_t(data))) return false;
            const int n = Mem<uint16_t>(data + 4);
            const uintptr_t verts = Mem<uintptr_t>(data + 0x14), tris = Mem<uintptr_t>(data + 0x18);
            if (n <= 0 || n > 60000 || !verts || !tris) return false;
            const uint16_t v = Mem<uint16_t>(tris + uintptr_t(lr.Int(n)) * 8u + 2u * uintptr_t(lr.Int(3)));
            const int axis = lr.Int(3);
            t.addr = uint32_t(verts + uintptr_t(v) * 6u + 2u * uintptr_t(axis));
            t.key = 0xF0000000u | (uint32_t(K_NearCol) << 16);
            t.pool = 8; t.gen = uint32_t(verts);   // the vertex array itself, as for the drawn meshes
            t.type = T_u16; t.direct = true;
            int16_t o;
            if (!Undo::Original(t.addr, &o, 2)) o = Mem<int16_t>(t.addr);
            t.value = uint16_t(Nudge(o, 1.0f + 5.0f * s, 128.0f, lr));
            return true;
        }
        // a vertex of the drawn mesh, by up to 0.5..4 m
        const uintptr_t geo = GeometryOf(id);
        if (!geo) return false;
        const int n = Mem<int>(geo + 0x14);
        const uintptr_t mt = Mem<uintptr_t>(geo + 0x5C);
        if (n <= 0 || n > 200000 || !mt || !PointsToMemory(uint32_t(mt))) return false;
        const uintptr_t verts = Mem<uintptr_t>(mt + 0x14);
        static int s_native = 0, s_ok = 0;
        if (!verts || !PointsToMemory(uint32_t(verts))) {   // native geometry: nothing kept to edit
            if (s_native++ == 0) Log("deform: model %d has no vertices kept (native geometry)", id);
            return false;
        }
        if (s_ok++ == 0) Log("deform: first drawn mesh changed (model %d, %d vertices)", id, n);
        const int axis = lr.Int(3);
        t.addr = uint32_t(verts + uintptr_t(lr.Int(n)) * 12u + 4u * uintptr_t(axis));
        t.key = 0xF0000000u | (uint32_t(K_NearMesh) << 16);
        t.pool = 7; t.gen = uint32_t(verts);   // the vertex array itself: a model streamed in again can get the
                                               // same geometry address and its vertices elsewhere (0x49646550)
        t.type = T_f32; t.direct = true;
        float o;
        if (!Undo::Original(t.addr, &o, 4)) o = Mem<float>(t.addr);
        if (!std::isfinite(o)) return false;
        const float f = o + lr.Range(-1.0f, 1.0f) * (0.5f + 3.5f * s);
        memcpy(&t.value, &f, 4);
        bool known = false;
        for (const Touched& k : g_touched) known |= k.geo == geo;
        if (!known && g_touched.size() < 512) g_touched.push_back({uint16_t(id), geo});
        g_meshDirty = true;
        return true;
    }
    case K_PathNode: {
        const int area = rngOut->Int(64);
        const uintptr_t nodes = Mem<uintptr_t>(PathNodes + 4u * uintptr_t(area));
        const int n = Mem<int>(PathCount + 4u * uintptr_t(area));
        if (!nodes || n <= 0 || n > 30000) return false;
        obj = nodes + uintptr_t(rngOut->Int(n)) * 0x1Cu;
        t.pool = 6; t.slot = uint16_t(area); t.gen = uint32_t(nodes);
        if (r->lo == 0x08) {   // position: moves by up to ~10 m
            const int axis = rngOut->Int(3);
            t.addr = uint32_t(obj + 8u + 2u * uintptr_t(axis));
            t.key = 0xF0000000u | (uint32_t(K_PathNode) << 16) | uint32_t(8 + axis * 2);
            t.type = T_u16; t.direct = true;
            int16_t o;
            if (!Undo::Original(t.addr, &o, 2)) o = Mem<int16_t>(t.addr);
            t.value = uint16_t(Nudge(o, 1.0f + 10.0f * s, 8.0f, *rngOut));
            return true;
        }
        break;
    }
    default: return false;
    }
    if (!obj) return false;

    // a random byte of the range, then a random size that fits its alignment
    uint32_t ofs = uint32_t(r->lo + rngOut->Int(r->hi - r->lo));
    const int roll = rngOut->Int(3);
    int size = roll == 0 ? 4 : roll == 1 ? 2 : 1;
    ofs &= ~uint32_t(size - 1);
    if (ofs < r->lo || ofs + uint32_t(size) > r->hi) { size = 1; ofs = uint32_t(r->lo + rngOut->Int(r->hi - r->lo)); }
    if (InHole(r->kind, ofs, size)) return false;

    // the aligned dword around it: a pointer is never touched, not even a byte of it (an int that happens to
    // look like one is lost, a crash is worse). Once a dword of a kind was seen holding a pointer, that offset
    // is a pointer in every object of the kind: a null one, or one an earlier byte write already broke, is
    // then skipped too. A dword at 0 is skipped as well: most are null pointers (ped+0xDD, 2026-11-25).
    const uint32_t dkey = (uint32_t(r->kind) << 16) | (ofs & ~3u);
    if (g_ptrKeys.count(dkey)) return false;
    const uintptr_t dw = (obj + ofs) & ~uintptr_t(3);
    uint32_t whole = 0;
    if (!Undo::Original(uint32_t(dw), &whole, 4)) memcpy(&whole, reinterpret_cast<void*>(dw), 4);
    if (PointsToMemory(whole)) { g_ptrKeys.insert(dkey); return false; }
    if (whole == 0) return false;

    t.addr = uint32_t(obj + ofs);
    t.key = 0xF0000000u | (uint32_t(r->kind) << 16) | (ofs & ~3u);   // by dword: a field learns as one key
    t.type = uint8_t(size == 4 ? (LooksLikeFloat(whole) ? T_f32 : T_i32) : size == 2 ? T_u16 : T_u8);
    if (r->kind == K_ModelInfo && ofs == 0x12) t.keep = 0xA1;   // draw last, additive, no z, shadows, backface: fair
    return true;
}

bool StillThere(uint8_t pool, uint16_t slot, uint32_t gen) {
    switch (pool) {
    case 1: case 2: case 3: {
        const uintptr_t p = Mem<uintptr_t>(pool == 1 ? PedPool : pool == 2 ? VehPool : ObjPool);
        if (!p) return false;
        const uint8_t* flags = Mem<uint8_t*>(p + 4);
        const int size = Mem<int>(p + 8);
        return flags && slot < size && flags[slot] == gen;
    }
    case 4: return ColModelOf(slot) == gen;   // the model was streamed out: its col model went with it
    case 5: {   // spheres and boxes: the collision data streamed out (gen = the data)
        const uintptr_t c = ColModelOf(slot);
        return c && Mem<uintptr_t>(c + 0x2C) == gen;
    }
    case 8: {   // collision vertices: streamed out, or in again with its vertices elsewhere (gen = the array)
        const uintptr_t c = ColModelOf(slot);
        const uintptr_t data = c ? Mem<uintptr_t>(c + 0x2C) : 0;
        return data && PointsToMemory(uint32_t(data)) && Mem<uintptr_t>(data + 0x14) == gen;
    }
    case 6: return slot < 64 && Mem<uintptr_t>(PathNodes + 4u * slot) == gen;   // the area was unloaded
    case 7: {   // the model was streamed out, or in again with its vertices elsewhere
        const uintptr_t geo = GeometryOf(slot);
        const uintptr_t mt = geo ? Mem<uintptr_t>(geo + 0x5C) : 0;
        return mt && PointsToMemory(uint32_t(mt)) && Mem<uintptr_t>(mt + 0x14) == gen;
    }
    default: return true;
    }
}

void MeshChanged() { g_meshDirty = true; }

bool Harmless(uint32_t key) {
    const uint32_t kind = (key >> 16) & 0xFFF;
    return key >= 0xF0000000u && (kind == K_NearMesh || kind == K_NearCol);
}

void Reinstance() {
    if (!g_meshDirty) return;
    g_meshDirty = false;
    for (size_t i = 0; i < g_touched.size();) {
        if (GeometryOf(g_touched[i].id) != g_touched[i].geo) { g_touched[i] = g_touched.back(); g_touched.pop_back(); continue; }
        Reinstance(g_touched[i].geo);
        ++i;
    }
}

void ForgetMeshes() { g_touched.clear(); }

const char* KeyName(uint32_t key, char* buf, int n) {
    const int kind = int((key >> 16) & 0xFFF);
    snprintf(buf, size_t(n), "%s+0x%X", kind < KindCount ? KindName[kind] : "?", unsigned(key & 0xFFFF));
    return buf;
}
}  // namespace Objects
