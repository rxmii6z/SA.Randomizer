// SA.Randomizer - zone memory that lives in objects rather than in globals: whole byte ranges of every ped,
// vehicle and object (CPhysical, CPed, CVehicle, CObject, autopilot), of the game's tables (handling, weapon
// info, model infos), of the collision models (bounds, spheres, boxes, mesh vertices) and of the path nodes.
// No hand-picked fields: a random offset of the range, a random size, the type guessed from what is there;
// only pointers are left alone, the blacklist learns the rest.
#pragma once
#include "common.h"
#include <cstdint>

namespace Objects {
// One spot of one object, ready to mutate.
struct Target {
    uint32_t addr;    // where
    uint32_t key;     // the same for that offset in every object: what the blacklist remembers (0xF.......)
    uint32_t value;   // the new value when direct (shapes: vertices and path nodes move by metres)
    uint32_t gen;     // what StillThere checks: pool slot flags, or the base pointer of streamed data
    uint16_t slot;    // pool slot, model id or path area
    uint8_t  type;    // VType guessed from the bytes there
    uint8_t  pool;    // 0 = static table; 1 ped, 2 vehicle, 3 object pool; 4 col model, 5 col data, 6 path area,
                      // 7 drawn mesh, 8 collision mesh (slot = model id, gen = their vertex array)
    uint32_t keep;    // bits of the value that keep their original state (flags the game cannot lose)
    bool     direct;  // value is already set
    bool     shared;  // drawn from the zone's stream (not the local one): mutate with it too
};

void Init(bool playable);   // playable: the player's ped and vehicle are never touched
int  Bytes(int zone);       // bytes of object memory the zone covers (per object of each kind)
// A random spot of a random object of the zone (s: strength 0..1). shared: the write's stream, used for what
// both players have (tables, collision models, path nodes); local: for the pools (peds, cars, objects).
// false: try again.
bool Pick(int zone, Rng& shared, Rng& local, float s, Target& t);
inline bool Live(uint8_t pool) { return pool >= 1 && pool <= 3; }   // the game rewrites some of it: held
bool StillThere(uint8_t pool, uint16_t slot, uint32_t gen);   // same object (or data) as when written
const char* KeyName(uint32_t key, char* buf, int n);
// Drawn meshes (Deform zone): a changed vertex shows once its geometry is instanced again. MeshChanged after
// an undo, Reinstance once per tick (only does something after a change), ForgetMeshes when all is undone.
// Keys that cannot crash the game (a vertex is only a position) and would end up in every crash window: the
// blacklist never gives them points, or a whole zone would get banned.
bool Harmless(uint32_t key);
void MeshChanged();
void Reinstance();
void ForgetMeshes();            // "vehicle+0x3B9" for the blacklist file
}
