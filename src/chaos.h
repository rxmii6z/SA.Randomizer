// SA.Randomizer - the zone engine: a zone of the game's memory is picked (weighted, from the ini) and corrupted
// for a while, then put back (or left rotten with Persist=1). Every write is journaled, and the addresses
// written just before a crash or a freeze are blacklisted for good.
#pragma once
#include <cstdint>

namespace Chaos {
void Init(const wchar_t* basePath, const wchar_t* ini, uint32_t seed);   // basePath: the asi path without extension
void Tick(float dt, float entropy01);    // in game only
void Force(float entropy01);             // F12: a zone now
void StopAll();                          // F10, pause, cutscene: everything back
void Blame();                            // the player's key: what was just written broke something
void OnFreeze();                         // watchdog thread: the game loop is stuck
void Shutdown();                         // DLL detach
bool AnyActive();
int  Changes();                          // addresses currently changed
int  Blacklisted();                      // banned keys
// Sync=1: true, the entropy (a function of the UTC clock) and the shared seed (Seed, or a fixed one when 0)
bool Synced(float& entropy01, uint32_t* seed = nullptr);
int  Suspects();
// Learning mode ([Learning] Enabled=1)
bool Learning();                         // on and not stopped
void StopLearning();                     // F11
int  AutoLoadSlot();                     // once: the save slot (0-based) the main menu should load, or -1
bool LearnInfo(int& batches, int& queued, int& cleared, int& restarts);                         // keys with points, not banned yet
// meter: active zone i (false past the last)
bool ActiveInfo(int i, const char*& label, int& writes, float& left);
}
