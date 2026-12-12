// SA.Randomizer - guards that keep a corrupted game running.
#pragma once
#include <cstdint>

// Every tick while something is corrupted: velocities that are not finite are zeroed, absurd ones are capped,
// so a broken physics constant cannot freeze the collision code.
void SafetyNet();

// Every tick: the player (or the player's vehicle) thrown out of the map, or at a NaN position, is put back
// where it last was inside. true when it did.
bool PlayerGuard();

// Every tick, and on F8: the player's (and its vehicle's) rotation, heading and physics vectors rebuilt when one
// is NaN or absurd. Undoing the writes does not bring those back. true when something was repaired.
bool RepairPlayer();

// The camera's matrix NaN (white screen): rebuilt and the follow camera restored. force: restore it anyway (F8).
bool RepairCamera(bool force);

// Pools (CPools), enlarged pools from a limit adjuster included.
constexpr uintptr_t PedPool = 0xB74490, VehPool = 0xB74494;
constexpr uintptr_t PedStride = 0x7C4, VehStride = 0xA18;
constexpr int MaxPoolSize = 1000000;
