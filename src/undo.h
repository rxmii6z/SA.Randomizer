// SA.Randomizer - undo journal. Every change to game memory goes through here: the original bytes are kept the
// first time an address is written, and put back once no glitch holds that address any more.
#pragma once
#include <cstdint>

namespace Undo {
constexpr int MaxOwners = 64;   // owner = active glitch slot

void Write(int owner, uintptr_t addr, const void* src, int size);   // size 1..16
template <class T> void Set(int owner, uintptr_t addr, T v) { Write(owner, addr, &v, int(sizeof(T))); }
void Release(int owner);   // the owner's addresses go back to their original value unless another owner holds them
void RestoreAll();
void Forget(uintptr_t addr);
void ReleaseAddr(int owner, uintptr_t addr);   // one address of an owner (restored if nobody else holds it)   // drop an address without writing (the object there was replaced)
int  Count();              // addresses currently changed
// The value from before any glitch (the current value if the address was never changed).
bool Original(uintptr_t addr, void* out, int size);
template <class T> T Orig(uintptr_t addr) { T v; if (!Original(addr, &v, int(sizeof(T)))) v = *reinterpret_cast<T*>(addr); return v; }
// Around a save: put the originals back without forgetting the changes, then re-apply them.
void Suspend();
void Resume();
}
