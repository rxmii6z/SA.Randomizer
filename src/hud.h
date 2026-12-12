// SA.Randomizer - the HUD: a thin entropy bar under the radar, and a card on the right for each zone that runs
// (slides in when it starts, fades out with "repaired" or "kept" when it ends).
#pragma once
#include <cstdint>

namespace Hud {
struct State {
    float entropy01;
    bool  paused;
    bool  synced;       // Sync=1: the seed is the shared one
    uint32_t seed;      // 0: none to show
    bool  showBar, showCards;
    const char* mode;   // shown after the entropy
};
void Draw(const State& s);   // in the 2D pass, every frame
}
