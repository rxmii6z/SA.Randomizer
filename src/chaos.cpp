#include "chaos.h"
#include "common.h"
#include "undo.h"
#include "zones.h"
#include "objects.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Chaos {
namespace {

// ---- settings ----------------------------------------------------------------------------------------------
bool  g_zoneOn[ZoneCount];
int   g_zoneWeight[ZoneCount];
float g_zoneRate[ZoneCount];    // write rate factor of the zone (a vertex alone does not show much)
float g_zoneLength[ZoneCount];  // duration factor of the zone (camera and visual ones make the game unplayable)
float g_zoneDuration = 20.0f;   // seconds, average
bool  g_persist[ZoneCount];     // a finished zone keeps its damage ([General] Persist, or the zone's own)
bool  g_chaos = false;          // random bytes, whatever the type
float g_rateMax = 6.0f;         // writes per second per zone at 100 % entropy
int   g_maxZones = 4;           // zones at once at 100 % entropy
int   g_maxChanges = 20000;     // past this the oldest change is undone
int   g_banPoints = 2;          // points (crashes, freezes) before a suspect is banned
int   g_safeWrites = 20;        // writes survived that take one point back

// ---- state -------------------------------------------------------------------------------------------------
Rng g_rng;
std::vector<int> g_index[ZoneCount];   // indexes into g_zvars
// Blacklist v2: every write just before a crash or a freeze gets a point (most of them are innocent: one write
// out of 16 did it). A key is banned at g_banPoints; every g_safeWrites writes it survives take a point back.
struct Suspect { uint16_t points = 0, safe = 0; };
std::unordered_map<uint32_t, Suspect> g_sus;   // key: address, or 0xF0kkoooo for an object offset
std::unordered_set<uint32_t> g_black;          // banned: what the writes check
struct Held { uint32_t addr, value; uint8_t size, pool; uint16_t slot; uint32_t gen; };   // pool: 0 = global or table
struct Active {
    int zone = -1;
    float age = 0, duration = 0, rate = 0, strength = 0, budget = 0;
    int writes = 0;
    std::vector<Held> held;   // values the game keeps rewriting: put back every tick
    // Two random streams: the globals one only depends on the zone's seed (with Sync=1 both players make the
    // same global writes); the objects one also on what is in the pools here, which differs between players.
    Rng rng, rngObj;
    int64_t id = -1;          // Sync=1: the time slot that started it
};
constexpr int MaxActive = 8;
Active g_active[MaxActive];
struct Change { uint32_t addr, key; uint8_t owner, pool; uint16_t slot; uint32_t gen; };   // addr 0 = gone with its object
std::deque<Change> g_changes;   // oldest first
float g_nextIn = 8.0f;

FILE* g_journal = nullptr;
wchar_t g_journalPath[MAX_PATH], g_blackPath[MAX_PATH], g_susPath[MAX_PATH];
volatile bool g_crashed = false;
volatile int g_writesSinceCrash = 0;   // a fault the game survives can come again: noted once per new writes
PVOID g_veh = nullptr;

int Owner(int zone) { return 1 + zone; }
float Lerp(float a, float b, float t) { return a + (b - a) * t; }

// State the game cannot live without, whatever the code analysis says.
struct Span { uint32_t lo, hi; };
constexpr Span Excluded[] = {
    {0x8E4000, 0x8F0000},   // CStreaming::ms_aInfoForModel and streaming state
    {0xA49960, 0xA8B430},   // CTheScripts::ScriptSpace (script code and variables)
    {0xA9B0C8, 0xAAE948},   // CModelInfo::ms_modelInfoPtrs
    {0xB74480, 0xB744C0},   // CPools
    {0xB72CB0, 0xB73800},   // keyboard, mouse and pad states (a "held" key: Esc pressed every frame)
    {0xB7CB40, 0xB7CBA0},   // CTimer
    {0xC71A40, 0xC71AB0},   // CFont details (the meter must stay readable)
    {0xB7CD00, 0xB7D200},   // CWorld::Players
    {0xBA6740, 0xBA8400},   // FrontEndMenuManager
    {0xC17000, 0xC17100},   // RsGlobal
    {0xC8D4B0, 0xC8D4D0},   // game state
    {0xB5F840, 0xB5F860},   // cutscene state
    {0xC2B9C8, 0xC2B9DC},   // handling manager header
};
bool InExcluded(uint32_t a) {
    for (const Span& s : Excluded) if (a >= s.lo && a < s.hi) return true;
    return false;
}

void Relaunch(const char* why);

LONG CALLBACK OnException(EXCEPTION_POINTERS* e) {
    switch (e->ExceptionRecord->ExceptionCode) {
    case EXCEPTION_ACCESS_VIOLATION: case EXCEPTION_ILLEGAL_INSTRUCTION: case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO: case EXCEPTION_STACK_OVERFLOW: case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
    {
        // Only a fault in the game's own code once something was changed counts: other mods (and the loader)
        // probe memory under SEH at startup, and those exceptions are handled.
        const uintptr_t at = reinterpret_cast<uintptr_t>(e->ExceptionRecord->ExceptionAddress);
        bool gameCode = (at >= 0x401000 && at < 0x857000) || (at >= 0xCB1000 && at < 0x12FB000);
        if (!gameCode) {   // a call through a broken function pointer: EIP outside any loaded code (0, data...)
            MEMORY_BASIC_INFORMATION mbi{};
            gameCode = !VirtualQuery(reinterpret_cast<void*>(at), &mbi, sizeof mbi) || mbi.Type != MEM_IMAGE;
        }
        if (!gameCode || g_changes.empty() || !g_writesSinceCrash || !g_journal) break;
        g_crashed = true;
        g_writesSinceCrash = 0;
        fprintf(g_journal, "CRASH %08X at %08X\n", unsigned(e->ExceptionRecord->ExceptionCode), unsigned(at));
        fflush(g_journal);
        Log("CRASH: exception %08X at %08X (%d values changed): the last writes go to the blacklist on the next start",
            unsigned(e->ExceptionRecord->ExceptionCode), unsigned(at), int(g_changes.size()));
        Relaunch("crash");
        break;
    }
    default: break;
    }
    return EXCEPTION_CONTINUE_SEARCH;   // only noted: the game (or a crash handler) does the rest
}

const ZVar* FindVar(uint32_t a) {   // g_zvars is sorted by address
    int lo = 0, hi = g_zvarCount - 1;
    while (lo <= hi) {
        const int m = (lo + hi) / 2;
        if (g_zvars[m].addr == a) return &g_zvars[m];
        if (g_zvars[m].addr < a) lo = m + 1; else hi = m - 1;
    }
    return nullptr;
}

const char* KeyLabel(uint32_t a, char* buf, int n) {
    if (a >= 0xF0000000u) return Objects::KeyName(a, buf, n);
    const ZVar* v = FindVar(a);
    return v ? ZoneSection[v->zone] : "?";
}

void Point(uint32_t key) {
    if (Objects::Harmless(key)) return;
    Suspect& s = g_sus[key];
    if (s.points < 1000) ++s.points;
    s.safe = 0;
    if (s.points >= g_banPoints) g_black.insert(key);
}

void Survived(uint32_t key) {
    auto it = g_sus.find(key);
    if (it == g_sus.end() || !it->second.points) return;   // only suspects need the count
    Suspect& s = it->second;
    if (++s.safe >= g_safeWrites) { s.safe = 0; --s.points; }
}

// "<key> <points> <safe> <name>", banned ones first. Rewritten whole.
void SaveSuspects() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_susPath, L"w") != 0 || !f) return;
    fprintf(f, "# SA.Randomizer: suspects (points >= %d = banned). Delete this file to start over.\n", g_banPoints);
    char name[48];
    for (int pass = 0; pass < 2; ++pass)
        for (const auto& [k, s] : g_sus)
            if (s.points && (s.points >= g_banPoints) == (pass == 0))
                fprintf(f, "%08X %d %d %s\n", k, s.points, s.safe, KeyLabel(k, name, sizeof name));
    fclose(f);
}

void LoadSuspects() {
    FILE* f = nullptr;
    char line[128];
    if (_wfopen_s(&f, g_susPath, L"r") == 0 && f) {
        while (fgets(line, sizeof line, f)) {
            unsigned k = 0;
            int pts = 0, safe = 0;
            if (sscanf_s(line, "%x %d %d", &k, &pts, &safe) < 2 || !k || pts <= 0) continue;
            if (k >= 0xF0000000u) k &= ~3u;   // object keys are per dword now: the bytes of a field add up
            if (Objects::Harmless(k)) continue;
            Suspect& sp = g_sus[k];
            sp.points = uint16_t(sp.points + pts > 1000 ? 1000 : sp.points + pts);
            sp.safe = uint16_t(safe);
        }
        fclose(f);
    } else if (_wfopen_s(&f, g_blackPath, L"r") == 0 && f) {
        // v1 list: everything banned for good, innocents included. Each entry becomes a suspect with one point.
        int n = 0;
        while (fgets(line, sizeof line, f)) {
            const unsigned long k = strtoul(line, nullptr, 16);
            if (k && !g_sus.count(uint32_t(k))) { g_sus[uint32_t(k)] = {1, 0}; ++n; }
        }
        fclose(f);
        wchar_t old[MAX_PATH];
        swprintf_s(old, L"%s.v1", g_blackPath);
        _wrename(g_blackPath, old);
        Log("blacklist v1 converted: %d addresses are now suspects with 1 point (old file kept as .v1)", n);
    }
    for (const auto& [k, s] : g_sus) if (s.points >= g_banPoints) g_black.insert(k);
}

// The journal lists every write; "CLEAN" at the end means the game closed normally. The 16 writes before each
// CRASH line (and before the end of a run that did not close cleanly) get a point; the writes before a FREEZE
// line got theirs at the time. Every other write was survived.
void LearnFromLastRun() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_journalPath, L"r") != 0 || !f) return;
    std::deque<uint32_t> window;
    std::unordered_set<uint32_t> hit;
    char line[128];
    bool clean = false, inBatch = false;   // Learning: a batch that crashed is split, not blamed (see Learn)
    int crashes = 0;
    auto blame = [&]() {
        std::unordered_set<uint32_t> once(window.begin(), window.end());
        for (uint32_t k : once) { Point(k); hit.insert(k); }
        window.clear();
    };
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "CLEAN", 5)) { clean = true; continue; }
        if (!strncmp(line, "#BATCH", 6)) { for (uint32_t k : window) Survived(k); window.clear(); inBatch = true; continue; }
        if (!strncmp(line, "#OK", 3)) { for (uint32_t k : window) Survived(k); window.clear(); inBatch = false; continue; }
        if (line[0] == '#') continue;
        if (!strncmp(line, "CRASH", 5)) { ++crashes; if (inBatch) window.clear(); else blame(); continue; }
        if (!strncmp(line, "FREEZE", 6) || !strncmp(line, "BLAME", 5)) { window.clear(); continue; }   // blamed at the time
        clean = false;
        const unsigned long a = strtoul(line, nullptr, 16);
        if (!a || Objects::Harmless(uint32_t(a))) continue;   // vertices: they would push the culprit out
        window.push_back(uint32_t(a));
        if (window.size() > 16) { Survived(window.front()); window.pop_front(); }
    }
    fclose(f);
    if (clean) for (uint32_t k : window) Survived(k);
    else if (!window.empty() && !inBatch) { ++crashes; blame(); }   // the crash that ended the game
    SaveSuspects();
    int banned = 0, suspects = 0;
    for (const auto& [k, s] : g_sus) if (s.points) ++(s.points >= g_banPoints ? banned : suspects);
    if (crashes) Log("last run: %d crash(es), %d keys got a point; %d banned, %d suspects", crashes, int(hit.size()), banned, suspects);
    else Log("last run ended cleanly; %d banned, %d suspects", banned, suspects);
}

// ---- writes ------------------------------------------------------------------------------------------------
bool LooksLikePointer(uint32_t v) {
    if (v < 0x10000 || v >= 0x80000000u) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    return VirtualQuery(reinterpret_cast<void*>(uintptr_t(v)), &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT;
}

// New value for v from its original, by type. false: nothing sensible to write.
bool Mutate(const ZVar& v, float s, Rng& rng, uint32_t& out) {
    const int size = TypeSize(v.type);
    uint32_t orig = 0;
    if (!Undo::Original(v.addr, &orig, size)) memcpy(&orig, reinterpret_cast<void*>(uintptr_t(v.addr)), size_t(size));
    if (g_chaos) {   // raw random bytes of the variable's size
        out = rng.Next();
        if (size == 1) out &= 0xFF; else if (size == 2) out &= 0xFFFF;
        return out != orig;
    }
    switch (v.type) {
    case T_f32: {
        float f;
        memcpy(&f, &orig, 4);
        if (!std::isfinite(f)) return false;
        if (f == 0.0f) {
            if (!rng.Chance(0.4f)) return false;
            f = rng.Range(-1.0f, 1.0f) * (0.05f + 2.0f * s);
        } else {
            float k = 1.0f + rng.Range(0.1f, 0.5f + 3.5f * s);   // up to x4 / /4
            if (rng.Chance(0.5f)) k = 1.0f / k;
            if (rng.Chance(0.1f * s)) k = -k;
            if (rng.Chance(0.05f * s)) k = rng.Range(-10.0f, 10.0f);
            f *= k;
        }
        memcpy(&out, &f, 4);
        return out != orig;
    }
    case T_i32: {
        int i = int(orig);
        // A dword may really be a pointer the analysis took for an int (written directly, read through an
        // index elsewhere): 0 is often a null pointer the game tests before using, and a value that points to
        // memory is an address. Neither is touched.
        if (i == 0 || LooksLikePointer(orig)) return false;
        if (i >= -1000 && i <= 1000) {
            const int d = 1 + rng.Int(1 + int(4.0f * s));
            i += rng.Chance(0.5f) ? d : -d;
        } else {
            const float k = 1.0f + rng.Range(0.1f, 0.2f + 0.6f * s) * (rng.Chance(0.5f) ? 1.0f : -1.0f);
            i = int(float(i) * k);
        }
        out = uint32_t(i);
        return out != orig;
    }
    case T_u16: {
        int i = int(orig & 0xFFFF);
        const int d = 1 + rng.Int(1 + int(8.0f * s));
        i += rng.Chance(0.5f) ? d : -d;
        i = i < 0 ? 0 : i > 0xFFFF ? 0xFFFF : i;
        out = uint32_t(i);
        return out != (orig & 0xFFFF);
    }
    default: {   // u8: a flag gets flipped, a small number moves
        int i = int(orig & 0xFF);
        if (i <= 1) i ^= 1;
        else {
            const int d = 1 + rng.Int(1 + int(4.0f * s));
            i += rng.Chance(0.5f) ? d : -d;
            i = i < 0 ? 0 : i > 255 ? 255 : i;
        }
        out = uint32_t(i);
        return out != (orig & 0xFF);
    }
    }
}

void Record(Active& z, uint32_t addr, uint32_t key, uint32_t val, int size, bool hold, uint8_t pool, uint16_t slot, uint32_t gen) {
    if (g_journal) { fprintf(g_journal, "%08X %s\n", key, ZoneSection[z.zone]); fflush(g_journal); }   // before the write
    Undo::Write(Owner(z.zone), addr, &val, size);
    g_changes.push_back({addr, key, uint8_t(Owner(z.zone)), pool, slot, gen});
    if (hold) z.held.push_back({addr, val, uint8_t(size), pool, slot, gen});
    ++z.writes;
    ++g_writesSinceCrash;
    while (int(g_changes.size()) > g_maxChanges) {
        if (g_changes.front().addr) { Undo::ReleaseAddr(g_changes.front().owner, g_changes.front().addr); Objects::MeshChanged(); }
        g_changes.pop_front();
    }
}

// A field of an object (a ped, a car, a table entry): blacklisted by field, not by address.
// w: this write's own stream (see Writes). Tables, collision models and path nodes are the same on both
// machines and are drawn from it; peds, cars and objects only exist here and come from the zone's local stream.
bool WriteObject(Active& z, Rng& w) {
    Objects::Target t;
    if (!Objects::Pick(z.zone, w, z.rngObj, z.strength, t) || g_black.count(t.key)) return false;
    uint32_t val = t.value;   // shapes (collision, paths) come with their new value
    if (!t.direct) {
        const ZVar v{t.addr, uint8_t(z.zone), t.type, 0, 0};
        if (!Mutate(v, z.strength, t.shared ? w : z.rngObj, val)) return false;
    }
    Record(z, t.addr, t.key, val, TypeSize(t.type), Objects::Live(t.pool), t.pool, t.slot, t.gen);   // the AI rewrites some
    return true;
}

bool WriteOne(Active& z, Rng& w) {
    const std::vector<int>& idx = g_index[z.zone];
    if (Objects::Bytes(z.zone) && (idx.empty() || w.Chance(0.5f))) return WriteObject(z, w);
    if (idx.empty()) return false;
    const ZVar& v = g_zvars[idx[w.Int(int(idx.size()))]];
    if (g_black.count(v.addr)) return false;
    if (v.users > 30 && !w.Chance(0.25f)) return false;   // shared by half the game: rarer
    uint32_t val;
    if (!Mutate(v, z.strength, w, val)) return false;
    Record(z, v.addr, v.addr, val, TypeSize(v.type), !(v.flags & (F_ReadOnly | F_NeverWritten)), 0, 0, 0);
    return true;
}

// Each planned write takes exactly one number from the zone's stream, whatever happens to it, and uses it as
// the seed of its own stream for its tries. With Sync=1 both machines then make write k of a zone at the same
// moment from the same seed: a try that fails on one side only (a banned key, a model not loaded) shifts
// nothing after it.
void Writes(Active& z, int n) {
    for (int i = 0; i < n; ++i) {
        Rng w;
        w.Seed(z.rng.Next());
        for (int tries = 0; tries < 30; ++tries) if (WriteOne(z, w)) break;
    }
}

// Values the game rewrites every frame would lose the change at once: they are written again each tick, as
// long as the change is still in the journal.
void Hold(Active& z) {
    for (size_t k = 0; k < z.held.size();) {
        Held& h = z.held[k];
        uint32_t o;
        if (!Undo::Original(h.addr, &o, h.size) || (h.pool && !Objects::StillThere(h.pool, h.slot, h.gen))) {
            h = z.held.back();
            z.held.pop_back();
            continue;
        }
        memcpy(reinterpret_cast<void*>(uintptr_t(h.addr)), &h.value, h.size);
        ++k;
    }
}

// A ped or car that was deleted (or whose slot got a new one) must not get the old bytes back.
void Sweep() {
    for (Change& c : g_changes)
        if (c.addr && c.pool && !Objects::StillThere(c.pool, c.slot, c.gen)) { Undo::Forget(c.addr); c.addr = 0; }
}

void End(int i, bool undo) {
    Active& z = g_active[i];
    if (z.zone < 0) return;
    Log("zone %s end: %d writes%s", ZoneLabel[z.zone], z.writes, undo ? ", undone" : ", kept");
    if (undo) { Undo::Release(Owner(z.zone)); Objects::MeshChanged(); }
    z = Active{};
}

bool IsActive(int zone) {
    for (const Active& z : g_active) if (z.zone == zone) return true;
    return false;
}

void Launch(int zone, float e, float duration, uint32_t seed, int64_t id, float age) {
    int slot = 0;
    while (slot < MaxActive && g_active[slot].zone >= 0) ++slot;
    if (slot == MaxActive) return;
    Active& z = g_active[slot];
    z = Active{};
    z.zone = zone;
    z.id = id;
    z.age = age;
    z.rng.Seed(seed);
    z.rngObj.Seed(seed ^ 0xA5A5F00Du);
    z.strength = 0.3f + 0.7f * std::sqrt(e);
    z.duration = duration;
    z.rate = Lerp(0.5f, g_rateMax, e) * g_zoneRate[zone];
    Log("zone %s start (entropy %.0f %%, %.0f writes/s for %.0f s%s)", ZoneLabel[zone], e * 100.0f, z.rate, z.duration - age,
        id >= 0 ? ", sync" : "");
    if (age < 1.0f) Writes(z, 1 + int(z.rate * 0.5f));   // a small burst to make it felt at once
}

// Weighted pick among the zones that can run (r: 0..1).
int PickZone(float r, bool skipActive) {
    int total = 0, w[ZoneCount] = {};
    for (int k = 0; k < ZoneCount; ++k)
        if (g_zoneOn[k] && g_zoneWeight[k] > 0 && (!g_index[k].empty() || Objects::Bytes(k)) && !(skipActive && IsActive(k))) {
            w[k] = g_zoneWeight[k];
            total += w[k];
        }
    if (!total) return -1;
    int x = int(r * float(total)), zone = 0;
    if (x >= total) x = total - 1;
    while (x >= w[zone]) x -= w[zone++];
    return zone;
}

float Duration(int zone, float e, float r01) {
    return g_zoneDuration * g_zoneLength[zone] * Lerp(0.5f, 1.5f, r01) * Lerp(0.7f, 1.5f, e);
}

void Start(float e) {
    const int zone = PickZone(g_rng.F(), true);
    if (zone < 0) return;
    Launch(zone, e, Duration(zone, e, g_rng.F()), g_rng.Next(), -1, 0.0f);
}

// ---- Sync=1 ------------------------------------------------------------------------------------------------
// Both players get the same zones at the same moment without talking to each other: the zones are a pure
// function of the UTC clock (kept within a second by Windows) and of the shared seed. Time is cut into slots
// of SyncSlot seconds; each slot may start a zone, decided by a hash of (seed, slot). Entropy is a function of
// the clock too: it rises from 0 to 100 % over Speed minutes, then starts again.
constexpr double SyncSlot = 4.0;
uint32_t g_syncSeed = 0;
float g_syncPeriod = 3600.0f;   // seconds from 0 to 100 %
bool  g_sync = false;

double UtcNow() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    const uint64_t t = (uint64_t(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;   // 100 ns since 1601
    return double(t - 116444736000000000ull) * 1e-7;                              // seconds since 1970
}

float SyncEntropyAt(double t) {
    const double f = std::fmod(t + double(g_syncSeed % 997u) * 13.0, double(g_syncPeriod)) / double(g_syncPeriod);
    return float(f);
}

uint64_t Mix(uint64_t x) {   // splitmix64
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

struct SyncEv { int64_t id; int zone; double start, end; float e; uint32_t seed; };

// The zones running at slot j. Built from a fixed point (a block boundary 64 to 128 slots back) so that it only
// depends on j: same answer on both machines, whenever each one started.
void SyncRunning(int64_t j, std::vector<SyncEv>& out) {
    out.clear();
    std::vector<SyncEv> acc;
    const int64_t from = j - (j % 64) - 64;
    for (int64_t k = from; k <= j; ++k) {
        const uint64_t h = Mix((uint64_t(g_syncSeed) << 32) ^ uint64_t(k));
        const double t0 = double(k) * SyncSlot;
        const float e = SyncEntropyAt(t0);
        const float p = float(SyncSlot) / Lerp(25.0f, 4.0f, e);   // the same pace as without sync
        if (float(h & 0xFFFF) / 65536.0f >= p) continue;
        int running = 0;
        bool sameZone = false;
        const int zone = PickZone(float((h >> 16) & 0xFFFF) / 65536.0f, false);
        if (zone < 0) continue;
        for (const SyncEv& a : acc) if (a.end > t0) { ++running; sameZone |= a.zone == zone; }
        if (sameZone || running >= 1 + int(e * float(g_maxZones - 1) + 0.5f)) continue;
        const float d = Duration(zone, e, float((h >> 32) & 0xFFFF) / 65536.0f);
        acc.push_back({k, zone, t0, t0 + d, e, uint32_t(h >> 48) * 2654435761u ^ uint32_t(k)});
    }
    const double now = double(j) * SyncSlot;
    for (const SyncEv& a : acc) if (a.end > now) out.push_back(a);
}

// Sync zones stopped here (F8, F10, F11, menu, cutscene) are not started again: restarted, the same stream
// would write the very same values (with F8, the ones just blamed).
std::unordered_set<int64_t> g_syncDropped;

void SyncTick() {
    const double now = UtcNow();
    const int64_t j = int64_t(std::floor(now / SyncSlot));
    static std::vector<SyncEv> running;
    static int64_t lastJ = INT64_MIN;
    if (j != lastJ) { SyncRunning(j, running); lastJ = j; }
    for (const SyncEv& ev : running) {
        if (now < ev.start || now >= ev.end) continue;
        bool there = false;
        for (const Active& z : g_active) there |= z.id == ev.id && z.zone >= 0;
        if (there) continue;
        if (IsActive(ev.zone) || g_syncDropped.count(ev.id)) continue;   // a local one (F12) holds the zone
        if (ev.end - now < 2.0) continue;                                 // nothing left of it
        Launch(ev.zone, ev.e, float(ev.end - ev.start), ev.seed, ev.id, float(now - ev.start));
    }
}

// ---- Learning ---------------------------------------------------------------------------------------------
// Fills the blacklist without playing. Batches of globals of a zone are written at once and kept a few
// seconds: a batch that holds is "cleared" (not tested again); a batch that crashes or freezes the game is
// split in two halves, tested again on the next runs, down to the one key that does it, which is banned. After
// a crash or a freeze the asi starts the game again itself and the menu loads the save slot on its own.
// State in <asi>.learn.txt: "R restarts", "C key" (cleared), "Q key key..." (halves still to test).
bool  g_learn = false, g_learnStopped = false;
int   g_learnBatch = 200, g_maxRestarts = 30, g_loadSlot = 1, g_restarts = 0, g_learnZone = 0;
float g_learnHold = 6.0f, g_learnSpeed = 3.0f, g_learnWait = 8.0f;
wchar_t g_learnPath[MAX_PATH];
std::unordered_set<uint32_t> g_cleared;
std::deque<std::vector<uint32_t>> g_queue;
std::vector<uint32_t> g_batch;      // the batch being held
int   g_batchSlot = -1;
float g_batchAge = 0.0f;
int   g_batches = 0, g_found = 0;   // this run
bool  g_autoLoaded = false;
bool  g_learnRaw = true, g_learnTeleport = true;
int   g_pass = 1;

// Learning keeps the game busy: before each batch the player (on foot) is put somewhere random on the map,
// the scene loaded around (CStreaming::LoadScene 0x40ED80), on the ground (CWorld::FindGroundZForCoord
// 0x569660): streaming, collision, peds and traffic all run, where a player standing still runs nothing.
void LearnTeleport() {
    const uintptr_t ped = Mem<uintptr_t>(Addr::PlayerPed);
    if (!ped || (Mem<uint32_t>(ped + 0x46C) & 0x100)) return;   // in a vehicle: left alone
    for (int tries = 0; tries < 6; ++tries) {
        float pos[3] = {g_rng.Range(-2800.0f, 2800.0f), g_rng.Range(-2800.0f, 2800.0f), 0.0f};
        reinterpret_cast<void(__cdecl*)(float*)>(0x40ED80)(pos);
        const float z = reinterpret_cast<float(__cdecl*)(float, float)>(0x569660)(pos[0], pos[1]);
        if (!(z > 1.0f && z < 1000.0f)) continue;   // sea or nothing loaded: another place
        const uintptr_t m = Mem<uintptr_t>(ped + 0x14);
        float* q = m ? &Mem<float>(m + 0x30) : &Mem<float>(ped + 0x04);
        q[0] = pos[0]; q[1] = pos[1]; q[2] = z + 1.0f;
        for (int i = 0; i < 6; ++i) Mem<float>(ped + 0x44 + 4u * uintptr_t(i)) = 0.0f;
        return;
    }
}

void SaveLearn() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_learnPath, L"w") != 0 || !f) return;
    fprintf(f, "# SA.Randomizer Learning state. Delete it to start the learning over (the blacklist stays).\n");
    fprintf(f, "R %d\nP %d\n", g_restarts, g_pass);
    for (const auto& q : g_queue) {
        fputc('Q', f);
        for (uint32_t k : q) fprintf(f, " %08X", k);
        fputc('\n', f);
    }
    for (uint32_t k : g_cleared) fprintf(f, "C %08X\n", k);
    fclose(f);
}

void LoadLearn() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_learnPath, L"r") != 0 || !f) return;
    static char line[16384];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == 'R') g_restarts = atoi(line + 1);
        else if (line[0] == 'P') g_pass = atoi(line + 1) > 0 ? atoi(line + 1) : 1;
        else if (line[0] == 'C') g_cleared.insert(uint32_t(strtoul(line + 1, nullptr, 16)));
        else if (line[0] == 'Q') {
            std::vector<uint32_t> q;
            char* p = line + 1;
            for (;;) {
                char* end = nullptr;
                const unsigned long k = strtoul(p, &end, 16);
                if (end == p) break;
                if (k) q.push_back(uint32_t(k));
                p = end;
            }
            if (!q.empty()) g_queue.push_back(std::move(q));
        }
    }
    fclose(f);
}

// The batch the last run died in (a "#BATCH" line with no "#OK" after it): split, or banned when alone.
void LearnFromBatch() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_journalPath, L"r") != 0 || !f) return;
    std::vector<uint32_t> keys;
    bool open = false, clean = false;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "#BATCH", 6)) { open = true; keys.clear(); continue; }
        if (!strncmp(line, "#OK", 3)) { open = false; continue; }
        if (!strncmp(line, "CLEAN", 5)) { clean = true; continue; }
        if (line[0] == '#' || !strncmp(line, "CRASH", 5) || !strncmp(line, "FREEZE", 6) || !strncmp(line, "BLAME", 5)) continue;
        const unsigned long k = strtoul(line, nullptr, 16);
        if (open && k) keys.push_back(uint32_t(k));
    }
    fclose(f);
    if (clean) g_restarts = 0;   // the player closed the game: a new learning session
    if (!open || keys.empty()) return;
    if (keys.size() == 1) {
        for (int i = 0; i < g_banPoints; ++i) Point(keys[0]);
        SaveSuspects();
        char name[48];
        Log("learning: found %08X (%s), banned", keys[0], KeyLabel(keys[0], name, sizeof name));
        return;
    }
    const size_t half = keys.size() / 2;
    g_queue.push_front(std::vector<uint32_t>(keys.begin() + half, keys.end()));
    g_queue.push_front(std::vector<uint32_t>(keys.begin(), keys.begin() + half));
    Log("learning: the last batch (%d keys) did not hold: its halves will be tested", int(keys.size()));
}

// Starts gta_sa.exe again once this process is gone (the game refuses a second window), then ends this one.
void Relaunch(const char* why) {
    if (!g_learn || g_learnStopped) return;
    if (g_restarts >= g_maxRestarts) { Log("learning: %s, but %d restarts already: stopping", why, g_restarts); return; }
    ++g_restarts;
    SaveLearn();
    wchar_t exe[MAX_PATH * 2], dir[MAX_PATH * 2], cmd[4096];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    GetCurrentDirectoryW(MAX_PATH, dir);
    auto quote = [](wchar_t* s) {   // inside a PowerShell '...' string a quote is written twice
        wchar_t tmp[MAX_PATH * 2];
        int n = 0;
        for (const wchar_t* p = s; *p && n < MAX_PATH * 2 - 2; ++p) { if (*p == L'\'') tmp[n++] = L'\''; tmp[n++] = *p; }
        tmp[n] = 0;
        wcscpy_s(s, MAX_PATH * 2, tmp);
    };
    quote(exe);
    quote(dir);
    swprintf_s(cmd, L"powershell.exe -NoProfile -WindowStyle Hidden -Command \"Wait-Process -Id %lu -ErrorAction SilentlyContinue; "
                    L"Start-Process -FilePath '%s' -WorkingDirectory '%s'\"", GetCurrentProcessId(), exe, dir);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    Log("learning: %s, restart %d of %d", why, g_restarts, g_maxRestarts);
    if (g_journal) fflush(g_journal);
    if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    TerminateProcess(GetCurrentProcess(), 3);
}

// The next batch: a half still to test, or untested globals of the next zone.
bool NextBatch(std::vector<uint32_t>& keys) {
    keys.clear();
    while (!g_queue.empty()) {
        keys = g_queue.front();
        g_queue.pop_front();
        keys.erase(std::remove_if(keys.begin(), keys.end(), [](uint32_t k) { return g_black.count(k) != 0; }), keys.end());
        if (!keys.empty()) return true;
    }
    for (int n = 0; n < ZoneCount; ++n) {
        const int zone = (g_learnZone + n) % ZoneCount;
        if (!g_zoneOn[zone]) continue;
        std::vector<int> cand;
        for (int i : g_index[zone]) {
            const uint32_t a = g_zvars[i].addr;
            if (!g_black.count(a) && !g_cleared.count(a)) cand.push_back(i);
        }
        if (cand.empty()) continue;
        for (int i = 0; i < int(cand.size()) && i < g_learnBatch; ++i) {   // a random subset
            const int j = i + g_rng.Int(int(cand.size()) - i);
            std::swap(cand[i], cand[j]);
            keys.push_back(g_zvars[cand[i]].addr);
        }
        g_learnZone = zone + 1;
        return true;
    }
    return false;
}

void LearnTick(float dt) {
    Mem<float>(0xB7CB64) = g_learnSpeed;   // CTimer::ms_fTimeScale: the game runs faster
    if (g_batchSlot >= 0) {
        if (g_active[g_batchSlot].zone < 0) {   // undone from outside (F10, cutscene...): test it again later
            g_queue.push_front(g_batch);
            g_batchSlot = -1;
            return;
        }
        g_batchAge += dt;
        if (g_batchAge < g_learnHold) return;
        End(g_batchSlot, true);
        g_batchSlot = -1;
        for (uint32_t k : g_batch) g_cleared.insert(k);
        if (g_journal) { fputs("#OK\n", g_journal); fflush(g_journal); }
        ++g_batches;
        SaveLearn();
        g_learnWait = 1.0f;
        return;
    }
    g_learnWait -= dt;
    if (g_learnWait > 0.0f) return;
    int slot = 0;   // a free zone slot first: a batch taken from the queue must not be lost
    while (slot < MaxActive && g_active[slot].zone >= 0) ++slot;
    if (slot == MaxActive) return;
    if (!NextBatch(g_batch)) {   // everything held once: again, with other values, somewhere else
        ++g_pass;
        g_cleared.clear();
        SaveLearn();
        Log("learning: pass %d", g_pass);
        if (!NextBatch(g_batch)) { Log("learning: nothing to test"); g_learnStopped = true; Mem<float>(0xB7CB64) = 1.0f; return; }
    }
    if (g_learnTeleport) LearnTeleport();
    const ZVar* first = FindVar(g_batch[0]);
    Active& z = g_active[slot];
    z = Active{};
    z.zone = first ? first->zone : Z_Misc;
    z.duration = 1e9f;   // ended here, not by Tick
    z.strength = 1.0f;
    z.rng.Seed(g_rng.Next());
    if (g_journal) { fprintf(g_journal, "#BATCH %d\n", int(g_batch.size())); fflush(g_journal); }
    SaveLearn();   // the halves popped from the queue are in the journal now
    int written = 0;
    for (uint32_t k : g_batch) {
        const ZVar* v = FindVar(k);
        uint32_t val = 0;
        const bool chaos = g_chaos;
        g_chaos = g_chaos || g_learnRaw;   // raw random values: what crashes, crashes now
        const bool ok = v && Mutate(*v, z.strength, z.rng, val);
        g_chaos = chaos;
        if (!ok) continue;
        Record(z, v->addr, v->addr, val, TypeSize(v->type), !(v->flags & (F_ReadOnly | F_NeverWritten)), 0, 0, 0);
        ++written;
    }
    g_batchSlot = slot;
    g_batchAge = 0.0f;
    Log("learning: pass %d, batch of %d (%s, %d written), %d queued, %d cleared", g_pass, int(g_batch.size()), ZoneLabel[z.zone],
        written, int(g_queue.size()), int(g_cleared.size()));
}

int IniInt(const wchar_t* sec, const wchar_t* key, int def, const wchar_t* ini) {
    wchar_t buf[64];
    GetPrivateProfileStringW(sec, key, L"", buf, 64, ini);
    if (!buf[0]) return def;
    wchar_t* end = nullptr;
    const long v = wcstol(buf, &end, 0);
    return end == buf ? def : int(v);
}
}  // namespace

void Init(const wchar_t* basePath, const wchar_t* ini, uint32_t seed) {
    g_zoneDuration = float(IniInt(L"General", L"ZoneDuration", 20, ini));
    if (g_zoneDuration < 2.0f) g_zoneDuration = 2.0f;
    const int persistAll = IniInt(L"General", L"Persist", 0, ini);
    g_chaos = IniInt(L"General", L"Chaos", 0, ini) != 0;
    g_rateMax = float(IniInt(L"General", L"WritesPerSecond", 6, ini));
    g_maxZones = IniInt(L"General", L"MaxZones", 4, ini);
    if (g_maxZones < 1) g_maxZones = 1;
    if (g_maxZones > MaxActive) g_maxZones = MaxActive;
    g_maxChanges = IniInt(L"General", L"MaxChanges", 20000, ini);
    if (g_maxChanges < 100) g_maxChanges = 100;
    g_banPoints = IniInt(L"General", L"BanPoints", 2, ini);
    if (g_banPoints < 1) g_banPoints = 1;
    g_safeWrites = IniInt(L"General", L"SafeWrites", 20, ini);
    if (g_safeWrites < 1) g_safeWrites = 1;
    for (int k = 0; k < ZoneCount; ++k) {
        wchar_t sec[32];
        swprintf_s(sec, L"%hs", ZoneSection[k]);
        g_zoneOn[k] = IniInt(sec, L"Enabled", k == Z_Missions ? 0 : 1, ini) != 0;
        g_zoneWeight[k] = IniInt(sec, L"Weight", k == Z_Misc ? 5 : 10, ini);
        g_zoneLength[k] = float(IniInt(sec, L"Duration", k == Z_Camera || k == Z_Visual ? 35 : 100, ini)) / 100.0f;
        if (g_zoneLength[k] < 0.05f) g_zoneLength[k] = 0.05f;
        g_zoneRate[k] = float(IniInt(sec, L"Rate", k == Z_Deform ? 500 : 100, ini)) / 100.0f;
        if (g_zoneRate[k] < 0.1f) g_zoneRate[k] = 0.1f;
        g_persist[k] = IniInt(sec, L"Persist", persistAll, ini) != 0;
    }
    g_rng.Seed(seed);
    g_sync = IniInt(L"General", L"Sync", 0, ini) != 0;
    g_syncSeed = uint32_t(IniInt(L"General", L"Seed", 0, ini));
    if (!g_syncSeed) g_syncSeed = 0x5A2026u;   // both players without a seed still match
    g_syncPeriod = float(IniInt(L"General", L"Speed", 60, ini)) * 60.0f;
    if (g_syncPeriod < 60.0f) g_syncPeriod = 60.0f;
    Objects::Init(IniInt(L"General", L"Playable", 1, ini) != 0);
    swprintf_s(g_journalPath, L"%s.journal.log", basePath);
    swprintf_s(g_blackPath, L"%s.blacklist.txt", basePath);
    swprintf_s(g_susPath, L"%s.suspects.txt", basePath);
    LoadSuspects();
    LearnFromLastRun();
    g_learn = IniInt(L"Learning", L"Enabled", 0, ini) != 0;
    swprintf_s(g_learnPath, L"%s.learn.txt", basePath);
    if (g_learn) {
        g_learnBatch = IniInt(L"Learning", L"Batch", 200, ini);
        if (g_learnBatch < 1) g_learnBatch = 1;
        g_learnHold = float(IniInt(L"Learning", L"Hold", 6, ini));
        if (g_learnHold < 1.0f) g_learnHold = 1.0f;
        g_learnSpeed = float(IniInt(L"Learning", L"GameSpeed", 300, ini)) / 100.0f;
        if (g_learnSpeed < 0.1f) g_learnSpeed = 0.1f;
        g_maxRestarts = IniInt(L"Learning", L"MaxRestarts", 200, ini);
        g_learnRaw = IniInt(L"Learning", L"Raw", 1, ini) != 0;
        g_learnTeleport = IniInt(L"Learning", L"Teleport", 1, ini) != 0;
        g_loadSlot = IniInt(L"Learning", L"LoadSlot", 1, ini);
        LoadLearn();
        LearnFromBatch();
        SaveLearn();
        Log("learning: on (batches of %d for %.0f s, game x%.1f, %d restarts so far of %d, %d cleared, %d halves queued)",
            g_learnBatch, g_learnHold, g_learnSpeed, g_restarts, g_maxRestarts, int(g_cleared.size()), int(g_queue.size()));
    }
    int excluded = 0;
    for (int i = 0; i < g_zvarCount; ++i) {
        if (InExcluded(g_zvars[i].addr)) { ++excluded; continue; }
        g_index[g_zvars[i].zone].push_back(i);
    }
    char sizes[512];
    int len = 0;
    for (int k = 0; k < ZoneCount; ++k)
        len += snprintf(sizes + len, sizeof sizes - size_t(len), " %s %d+%dB%s", ZoneSection[k], int(g_index[k].size()), Objects::Bytes(k), g_zoneOn[k] ? "" : "(off)");
    Log("zones:%s; %d excluded, %d banned", sizes, excluded, int(g_black.size()));
    _wfopen_s(&g_journal, g_journalPath, L"w");
    g_veh = AddVectoredExceptionHandler(1, OnException);
}

void Tick(float dt, float e) {
    Sweep();
    struct AtEnd { ~AtEnd() { Objects::Reinstance(); } } atEnd;   // the drawn meshes changed this tick
    for (int i = 0; i < MaxActive; ++i) {
        Active& z = g_active[i];
        if (z.zone < 0) continue;
        z.age += dt;
        if (z.age >= z.duration) { End(i, !g_persist[z.zone]); continue; }
        z.budget += dt * z.rate;
        const int n = int(z.budget);
        if (n > 0) { z.budget -= float(n); Writes(z, n); }
        Hold(z);
    }
    if (g_learn) { if (!g_learnStopped) LearnTick(dt); return; }
    if (g_sync) { SyncTick(); return; }
    g_nextIn -= dt;
    if (g_nextIn <= 0.0f) {
        int active = 0;
        for (const Active& z : g_active) active += z.zone >= 0;
        if (active < 1 + int(e * float(g_maxZones - 1) + 0.5f)) Start(e);
        g_nextIn = Lerp(25.0f, 4.0f, e) * g_rng.Range(0.6f, 1.4f);
    }
}

void Force(float e) { Start(e); }

void StopAll() {
    for (const Active& z : g_active)
        if (z.zone >= 0 && z.id >= 0) g_syncDropped.insert(z.id);
    if (g_syncDropped.size() > 512) g_syncDropped.clear();   // old slots: never asked again
    for (int i = 0; i < MaxActive; ++i) End(i, true);
    Undo::RestoreAll();
    g_changes.clear();
    Objects::MeshChanged();   // the drawn meshes are back: show it now (a cutscene may follow, without ticks)
    Objects::Reinstance();
    Objects::ForgetMeshes();
}

void OnFreeze() {
    if (g_changes.empty()) return;
    g_crashed = true;
    int blamed = 0, undone = 0;
    for (auto it = g_changes.rbegin(); it != g_changes.rend() && blamed < 32; ++it)
        if (!Objects::Harmless(it->key)) { Point(it->key); ++blamed; }
    SaveSuspects();
    while (!g_changes.empty() && undone < 300) {
        Undo::ReleaseAddr(g_changes.back().owner, g_changes.back().addr);
        g_changes.pop_back();
        ++undone;
    }
    if (g_journal) { fputs("FREEZE\n", g_journal); fflush(g_journal); }
    Objects::MeshChanged();   // shown again at the next tick (this is the watchdog thread)
    Log("freeze: the last %d writes got a point, the last %d changes undone", blamed, undone);
    Relaunch("freeze");
}

// The player saw something broken (black screen, garbage on screen...): not a crash, so the journal would never
// learn it. The last writes get a point and everything is put back.
void Blame() {
    if (g_changes.empty()) return;
    int blamed = 0;
    for (auto it = g_changes.rbegin(); it != g_changes.rend() && blamed < 32; ++it)
        if (!Objects::Harmless(it->key)) { Point(it->key); ++blamed; }
    SaveSuspects();
    if (g_journal) { fputs("BLAME\n", g_journal); fflush(g_journal); }
    Log("blame (key): the last %d writes got a point, everything undone", blamed);
    StopAll();
}

void Shutdown() {
    if (g_veh) { RemoveVectoredExceptionHandler(g_veh); g_veh = nullptr; }
    if (!g_journal) return;
    // after a crash or a freeze the process often still ends through ExitProcess: that is not a clean exit
    if (!g_crashed) fputs("CLEAN\n", g_journal);
    fclose(g_journal);
    g_journal = nullptr;
}

bool AnyActive() {
    for (const Active& z : g_active) if (z.zone >= 0) return true;
    return !g_changes.empty();
}
int Changes() { return Undo::Count(); }
int Blacklisted() { return int(g_black.size()); }

bool Learning() { return g_learn && !g_learnStopped; }
void StopLearning() {
    if (!g_learn || g_learnStopped) return;
    g_learnStopped = true;
    Mem<float>(0xB7CB64) = 1.0f;
    Log("learning: stopped (key)");
}
int AutoLoadSlot() {   // once, from the main menu, while learning
    if (!Learning() || g_autoLoaded || g_loadSlot < 1) return -1;
    g_autoLoaded = true;
    return g_loadSlot - 1;
}
bool LearnInfo(int& batches, int& queued, int& cleared, int& restarts) {
    if (!g_learn) return false;
    batches = g_batches; queued = int(g_queue.size()); cleared = int(g_cleared.size()); restarts = g_restarts;
    return true;
}
bool Synced(float& entropy01, uint32_t* seed) {
    if (!g_sync) return false;
    entropy01 = SyncEntropyAt(UtcNow());
    if (seed) *seed = g_syncSeed;
    return true;
}
int Suspects() { int n = 0; for (const auto& [k, s] : g_sus) if (s.points && s.points < g_banPoints) ++n; return n; }

bool ActiveInfo(int i, const char*& label, int& writes, float& left) {
    int n = 0;
    for (const Active& z : g_active) {
        if (z.zone < 0) continue;
        if (n++ == i) { label = ZoneLabel[z.zone]; writes = z.writes; left = z.duration - z.age; return true; }
    }
    return false;
}
}  // namespace Chaos
