// SA.Randomizer - the in-game menu (F6): zones, settings and tools, drawn over the paused game.
#pragma once
#include <cstdint>

namespace Menu {
// What the menu edits that lives in main.cpp.
struct Host {
    float* speedMinutes;     // minutes to reach 100 % entropy (0 = never rises)
    float* entropy;          // 0..100
    bool*  showMeter;
    bool*  showNames;
    const wchar_t* ini;
    int    key;              // the key that opens and closes it
    void (*repairAll)();     // F10
    void (*blame)();         // F8
};
void Init(const Host& h);
void Tick();                 // every frame, game thread: keys
void Draw();                 // in the 2D pass
bool Open();
}
