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
uint32_t Written();                      // writes since start, a mark for BlameBefore
void BlameBefore(uint32_t mark);         // the writes made before the mark broke something: points, all undone
void OnFreeze();                         // watchdog thread: the game loop is stuck
void Shutdown();                         // DLL detach
bool AnyActive();
int  Changes();                          // addresses currently changed
int  Blacklisted();                      // banned keys
// Sync=1: true, the entropy (a function of the UTC clock) and the shared seed (Seed, or a fixed one when 0)
bool Synced(float& entropy01, uint32_t* seed = nullptr);
int  Suspects();
// in-game menu: settings applied at once and written to the ini
struct ZoneCfg { bool on; int weight, duration, rate; bool persist; };   // duration and rate in %
struct GeneralCfg { int writesPerSecond, maxZones; bool raw; };
void GetZone(int zone, ZoneCfg& c);
void SetZone(int zone, const ZoneCfg& c);
void GetGeneral(GeneralCfg& c);
void SetGeneral(const GeneralCfg& c);
int  MaxZonesLimit();
bool ForceZone(int zone, float entropy01);   // false: already running, or nothing to write in it
// fixed rules for a Survival run: SetRules(&r) keeps the player's settings aside and applies r (no Sync, zones on
// their own, the zone picks seeded with r.seed); SetRules(nullptr) puts the player's settings back
struct Rules {
    bool on[15]; int weight[15]; float rate[15], length[15]; bool persist[15];
    float zoneDuration, rateMax; int maxZones; uint32_t seed;
};
void SetRules(const Rules* r);
int  ActiveCount();
// activation modes
void SetAuto(bool on);                               // zones start on their own (ignored with Sync=1)
int  StartAmong(const int* zones, int n, float e);   // one of these, weighted (enabled, not running, under MaxZones); -1: none
int  PickZones(int* out, int n, uint32_t seed);      // up to n distinct zones that could start now, weighted
// HUD: active zone i (false past the last), and the zones that ended (n: 0 .. EndCount() - 1, only the last
// 32 are kept)
struct ZoneView { uint32_t serial; int zone, writes; float age, duration; bool persist; const char* style; };
struct ZoneEnd { uint32_t serial; int zone; bool kept; };
bool ActiveView(int i, ZoneView& v);
uint32_t EndCount();
bool GetEnd(uint32_t n, ZoneEnd& e);
}
