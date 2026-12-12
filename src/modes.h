// SA.Randomizer - activation modes: what makes the entropy rise and the zones start ([General] Mode).
//   time           the entropy rises with play time, zones start on their own (the v1 way)
//   events         what the player does starts the zone that goes with it (a crash, shots, wanted stars...)
//   contamination  one entropy per area of the map: it rises where the player stays and spills to the next ones
//   roulette       every few minutes, three zones to pick from (keys 1/2/3), or chance picks
//   sandbox        nothing on its own: zones are started from the menu (or F12)
// Sync=1 always runs as time (the clock decides, the same for both players).
#pragma once
#include <cstdint>

namespace Modes {
enum Mode { M_Time, M_Events, M_Contamination, M_Roulette, M_Sandbox, ModeCount };
void Init(const wchar_t* ini);
int  Get();
void Set(int m);                    // menu: applied now and written to the ini
const char* Name(int m);
const char* Hint(int m);            // one line, for the menu
// Every tick in game (not paused, no menu): moves the entropy (0..100) the mode's way and starts its zones.
void Tick(float dt, float& entropy, float speedMinutes);
void Reset();                       // F10
// HUD
bool Roulette(int zones[3], int& count, float& left);   // a pick is up
bool LastEvent(const char*& name, float& age);          // events mode: the last one, age in seconds
}
