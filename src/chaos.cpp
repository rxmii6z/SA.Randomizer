#include "chaos.h"
#include "common.h"
#include "undo.h"
#include "zones.h"
#include "objects.h"
#include <cmath>
#include <cstdio>
#include <share.h>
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
    // Two random streams: the globals one only depends on the zone's seed; the objects one is for the pools.
    Rng rng, rngObj;
    uint32_t serial = 0;      // launch number, for the HUD cards
    float e = 0;              // entropy when it started
    int style = 0;            // the run's glitch style (Style)
    std::unordered_set<uint32_t> touched;   // addresses this run wrote: a run hits many, not the same ones again
};
constexpr int MaxActive = 8;
Active g_active[MaxActive];
struct Change { uint32_t addr, key; uint8_t owner, pool; uint16_t slot; uint32_t gen; };   // addr 0 = gone with its object
std::deque<Change> g_changes;   // oldest first
uint32_t g_written = 0;         // writes since start: g_changes.back() is write number g_written - 1
float g_nextIn = 8.0f;
bool  g_auto = true;            // zones start on their own (time and contamination modes)
uint32_t g_launches = 0;
std::unordered_map<uint32_t, uint32_t> g_recent;   // address -> g_written when last written (any run)
// The last zone ends, for the HUD (repaired or kept). Read by number: g_endCount ends since start.
constexpr int EndRing = 32;
ZoneEnd g_ends[EndRing];
uint32_t g_endCount = 0;

FILE* g_journal = nullptr;
wchar_t g_journalPath[MAX_PATH], g_susPath[MAX_PATH];
wchar_t g_iniPath[MAX_PATH];
volatile bool g_crashed = false;
// A fault another handler caught (the game went on): noted once, then left alone. Its CRASH line still blames
// the writes before it, the fault was real; but the run can still end cleanly, and the same place faulting
// every frame does not blame each write that follows.
volatile uintptr_t g_faultPending = 0;
uintptr_t g_survived[16];
int g_survivedN = 0;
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
    {0x9690F8, 0x96910C},   // the 4 road node addresses (area, node) kept by CCarCtrl::GenerateCarCreationCoors2, unnamed in
                            // gta-reversed: new cars start their route there. A garbage one read a node off the arrays
                            // (0x451719 on 2026-12-13, 0x424529 and a divide by zero at 0x424541 on 2026-12-25)
    // Arrays of live game objects (layouts from gta-reversed): an "active" flag, a type, an id or a count in
    // them points the game at something that is not there (2026-12-13: a projectile slot set active with no
    // projectile, CProjectileInfo::Update 0x738B64 read a null object)
    {0xC09920, 0xC0AFC0},   // CPedGroups::ms_groups (8 x 0x2D4): members, leader, counts
    {0xC091F0, 0xC09290},   // CGangs::Gang (10 x 0x10): ped model preference and weapon types
    {0xC403A8, 0xC403E0},   // CShadows: the index list of the shadow quads, the empty bunch list and the number
                            // of shadows stored this frame: more than were stored and RenderStoredShadows draws
                            // empty ones with no texture (0x70AA31, 2026-12-13, Visual zone)
    {0xC40430, 0xC4B6B0},   // CShadows: stored, poly bunches (linked lists), static and permanent shadows
    {0xC89110, 0xC89628},   // CProjectileInfo::ms_apProjectile and gaProjectileInfo (32 x 0x24)
    {0xC89690, 0xC8A7C0},   // CShotInfo::aShotInfos (100 x 0x2C): active flags, weapon types, creators
    // RenderWare plugin offsets: where each plugin's data sits in every atomic, clump, geometry, frame,
    // texture... (the value Rp*RegisterPlugin returned, kept in a global; the 32 found by scanning the exe for
    // the calls). Changed, every object reads its plugin data at the wrong place: the breakable plugin
    // destructor freed a vertex as a pointer when a model was unloaded (0x59CDA9 twice, 0x59D80F, 2026-12-13:
    // g_BreakablePlugin at 0xBB4238 was 0xD3 then 0x874 in place of 0x74, written by the Misc zone).
    {0x8D12BC, 0x8D12C0}, {0x8D12C4, 0x8D12C8}, {0x8D12C8, 0x8D12CC}, {0x8D12CC, 0x8D12D0},
    {0x8D6080, 0x8D6084}, {0x8D608C, 0x8D6090}, {0x8D6090, 0x8D6094}, {0x8D6094, 0x8D6098},
    {0xB4E9E0, 0xB4E9E4}, {0xB5F878, 0xB5F87C}, {0xBB4238, 0xBB423C}, {0xC3A1E0, 0xC3A1E4},
    {0xC87C5C, 0xC87C60}, {0xC88018, 0xC8801C}, {0xC92478, 0xC9247C}, {0xC924D8, 0xC924DC},
    {0xC924DC, 0xC924E0}, {0xC925A4, 0xC925A8}, {0xC925A8, 0xC925AC}, {0xC925AC, 0xC925B0},
    {0xC925B0, 0xC925B4}, {0xC926B0, 0xC926B4}, {0xC926E8, 0xC926EC}, {0xC926EC, 0xC926F0},
    {0xC978A0, 0xC978A4}, {0xC978A4, 0xC978A8}, {0xC978A8, 0xC978AC}, {0xC9AB74, 0xC9AB78},
    {0xC9AB84, 0xC9AB88}, {0xC9AB88, 0xC9AB8C}, {0xC9B8C8, 0xC9B8CC}, {0xC9B8D0, 0xC9B8D4},
    {0x969A3C, 0x969A40},   // CPedToPlayerConversations: the ped the scan is at, an index into the ped pool: below 0
                            // it reads before the pool, a fault every frame (0x43B202, 2026-12-13)
    {0xC81340, 0xC81344},   // CWeather::Earthquake: the camera shakes as in an explosion, and the game never resets it
    // CTimer, from the QueryPerformanceCounter pointer (0xB7CB28) on: the code map put the timer's code with the
    // weather's (same address range), and a changed cycles-per-millisecond (0xB7CB2C) breaks every frame's
    // time step: the whole picture shakes. 0xC7C714: a flag CTimer::Update reads.
    {0xB7CB28, 0xB7CBA0},
    {0xC7C714, 0xC7C715},
    // CRenderer: how many entities are in the visible, invisible, LOD and super LOD lists of this frame. A bigger
    // count makes the render loop read past its list (crash at 0x553969).
    {0xB76838, 0xB76848},
    {0xC71A40, 0xC71AB0},   // CFont details (the meter must stay readable)
    {0xB7CD00, 0xB7D200},   // CWorld::Players
    {0xB9B8F0, 0xB9B8F8},   // the player's hunger (CPlayerInfo, 0x56E610): the last hour seen, held at another one,
                            // made every tick a new hour of hunger. CJ starved in 2 s, then lost 2 health a tick,
                            // and again after each respawn while the zone ran (2026-12-25)
    {0xBA6740, 0xBA8400},   // FrontEndMenuManager
    {0xC17000, 0xC17100},   // RsGlobal
    {0xC8D4B0, 0xC8D4D0},   // game state
    {0xB5F840, 0xB5F860},   // cutscene state
    {0xC2B9C8, 0xC2B9DC},   // handling manager header
    {0x969130, 0x9691A0},   // CCheat::m_aCheatsActive: a flag set is a ready-made cheat (flying cars...), not chaos
#include "counters.inc"
};
bool InExcluded(uint32_t a) {
    for (const Span& s : Excluded) if (a >= s.lo && a < s.hi) return true;
    return false;
}

// CGame::Shutdown (0x53C900..0x53CA00) on the stack: the player quit. CWorld::ShutDown then deletes every entity
// of the sector lists, a ghost one too (2026-12-13, after 25 minutes of play): the run was fine.
bool Closing(const CONTEXT* c) {
    if (!c) return false;
    const uint32_t* sp = reinterpret_cast<const uint32_t*>(uintptr_t(c->Esp));
    for (int k = 0; k < 256; ++k) {
        uint32_t v;
        if (!ReadProcessMemory(GetCurrentProcess(), sp + k, &v, 4, nullptr)) break;
        if (v > 0x53C900 && v < 0x53CA00) return true;
    }
    return false;
}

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
        if (Closing(e->ContextRecord)) {   // the game is being closed: nothing to learn from, nothing to blame
            static bool s_said = false;
            if (!s_said) { s_said = true; Log("a fault at %08X while the game was closing: not a crash, not blamed", unsigned(at)); }
            break;
        }
        bool seen = false;
        for (int i = 0; i < g_survivedN; ++i) seen |= g_survived[i] == at;
        if (seen) break;
        g_crashed = true;
        g_faultPending = at;
        g_writesSinceCrash = 0;
        fprintf(g_journal, "# held %d %d\nCRASH %08X at %08X\n", int(g_playSeconds), int(g_fullSeconds),
                unsigned(e->ExceptionRecord->ExceptionCode), unsigned(at));
        fflush(g_journal);
        char held[96];
        HeldText(held, sizeof held, g_playSeconds, g_fullSeconds);
        Log("CRASH after %s", held);
        Log("CRASH: exception %08X at %08X (%d values changed, seed %u): the last writes go to the blacklist on the "
            "next start", unsigned(e->ExceptionRecord->ExceptionCode), unsigned(at), int(g_changes.size()), unsigned(g_runSeed));
        if (const CONTEXT* c = e->ContextRecord) {   // which pointer was bad, and where it came from
            const auto& r = *e->ExceptionRecord;
            Log("  %s %08X | eax %08X ebx %08X ecx %08X edx %08X esi %08X edi %08X ebp %08X esp %08X",
                r.NumberParameters >= 2 ? (r.ExceptionInformation[0] ? "writing" : "reading") : "address",
                unsigned(r.NumberParameters >= 2 ? r.ExceptionInformation[1] : 0), unsigned(c->Eax), unsigned(c->Ebx),
                unsigned(c->Ecx), unsigned(c->Edx), unsigned(c->Esi), unsigned(c->Edi), unsigned(c->Ebp), unsigned(c->Esp));
            char line[1400], nm[160]; int len = snprintf(line, sizeof line, "  stack:"), shown = 0;
            const uint32_t* sp = reinterpret_cast<const uint32_t*>(uintptr_t(c->Esp));
            for (int k = 0; k < 512 && shown < 12 && len < 1200; ++k) {   // the same as a freeze: with the module
                uint32_t v = 0;
                if (!ReadProcessMemory(GetCurrentProcess(), sp + k, &v, 4, nullptr)) break;
                if (IsCode(v)) { AddrName(v, nm, sizeof nm); len += snprintf(line + len, sizeof line - len, " %s;", nm); ++shown; }
            }
            Log("%s", line);
        }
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

// The names of the zone variables (gta-reversed, MIT), by address: what a key is, in the log and the suspects.
struct VarName { uint32_t addr; const char* name; };
const VarName VarNames[] = {
#include "names.inc"
};
const char* NameOf(uint32_t a) {
    const auto* end = VarNames + sizeof VarNames / sizeof VarNames[0];
    const auto* it = std::lower_bound(VarNames, end, a, [](const VarName& v, uint32_t x) { return v.addr < x; });
    return it != end && it->addr == a ? it->name : nullptr;
}

const char* KeyLabel(uint32_t a, char* buf, int n) {
    if (a >= 0xF0000000u) return Objects::KeyName(a, buf, n);
    const ZVar* v = FindVar(a);
    const char* name = NameOf(a);
    snprintf(buf, size_t(n), "%s%s%s", v ? ZoneSection[v->zone] : "?", name ? " " : "", name ? name : "");
    return buf;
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
    if (s.points < g_banPoints) g_black.erase(key);
}

// Parole: a key banned on the bare minimum (g_banPoints) is tried again, rarely. Most bans are innocents (a crash
// gives a point to the 16 writes before it, one of them did it) and a banned key never gets the chance to show
// it. A paroled write the game survives takes a point back at once; a guilty one crashes again and is banned
// for good (points over the minimum are never paroled).
constexpr float ParoleChance = 0.02f;
void ParoleSurvived(uint32_t key) {
    auto it = g_sus.find(key);
    if (it == g_sus.end() || !it->second.points) return;
    if (--it->second.points < g_banPoints) g_black.erase(key);
    it->second.safe = 0;
}

// The blacklist check of a write: false when the key may be written (not banned, or on parole this time).
// The parole draw comes from this game's own stream: the write's stream is left alone.
bool Banned(uint32_t key, Rng&, bool& parole) {
    parole = false;
    if (!g_black.count(key)) return false;
    const auto it = g_sus.find(key);
    if (it == g_sus.end() || it->second.points != g_banPoints || !g_rng.Chance(ParoleChance)) return true;
    parole = true;
    return false;
}

// The built-in ban list's generation (defaultban.inc): a suspects file says which one it took, and only the
// keys added after it are put in (1: the two test PCs, 2: the long runs).
constexpr int DefaultsGen = 2;

// "<key> <points> <safe> <name>", banned ones first. Rewritten whole.
void SaveSuspects() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_susPath, L"w") != 0 || !f) return;
    fprintf(f, "# SA.Randomizer: suspects (points >= %d = banned). Delete this file to start over.\n", g_banPoints);
    fprintf(f, "#defaults %d\n", DefaultsGen);   // the built-in list is in already: not again (a paroled key would be banned again)
    char name[96];
    for (int pass = 0; pass < 2; ++pass)
        for (const auto& [k, s] : g_sus)
            if (s.points && (s.points >= g_banPoints) == (pass == 0))
                fprintf(f, "%08X %d %d %s\n", k, s.points, s.safe, KeyLabel(k, name, sizeof name));
    fclose(f);
}

void LoadSuspects() {
    FILE* f = nullptr;
    char line[128];
    int defaultsIn = 0;   // the "#defaults N" line of the file: the list it took (0: none yet)
    if (_wfopen_s(&f, g_susPath, L"r") == 0 && f) {
        while (fgets(line, sizeof line, f)) {
            if (sscanf_s(line, "#defaults %d", &defaultsIn) == 1) continue;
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
    }
    // banned out of the box (the test PCs): a new player does not have to crash on them first
    struct Default { uint32_t key; uint16_t points; int gen = 1; };   // gen: the list it came with (DefaultsGen)
    static const Default defaults[] = {
#include "defaultban.inc"
    };
    for (const Default& d : defaults) {   // only the keys added since this file took the list
        if (d.gen <= defaultsIn) continue;
        Suspect& sp = g_sus[d.key];
        if (sp.points < d.points) sp.points = d.points;
    }
    for (const auto& [k, s] : g_sus) if (s.points >= g_banPoints) g_black.insert(k);
}

// The journal lists every write; "CLEAN" at the end means the game closed normally. The 16 writes before each
// CRASH line (and before the end of a run that did not close cleanly) get a point; the writes before a FREEZE
// line got theirs at the time. Every other write was survived.
void BlameLastRun() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_journalPath, L"r") != 0 || !f) return;
    std::deque<uint32_t> window;
    std::unordered_set<uint32_t> hit, paroled;   // paroled: written on parole, not yet out of a crash window
    int freed = 0;
    char line[128];
    bool clean = false;
    int crashes = 0;
    unsigned seed = 0;   // of that run: "# seed" at the top of the journal
    int heldPlay = 0, heldFull = 0;   // the last "# held" line
    auto blame = [&]() {
        std::unordered_set<uint32_t> once(window.begin(), window.end());
        for (uint32_t k : once) { Point(k); hit.insert(k); paroled.erase(k); }
        window.clear();
    };
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "CLEAN", 5)) { clean = true; continue; }
        if (line[0] == '#') { sscanf_s(line, "# seed %u", &seed); sscanf_s(line, "# held %d %d", &heldPlay, &heldFull); continue; }
        if (!strncmp(line, "CRASH", 5)) { ++crashes; blame(); continue; }
        if (!strncmp(line, "FREEZE", 6) || !strncmp(line, "BLAME", 5)) {   // blamed at the time
            for (uint32_t k : window) paroled.erase(k);
            window.clear();
            continue;
        }
        clean = false;
        const unsigned long a = strtoul(line, nullptr, 16);
        if (!a || Objects::Harmless(uint32_t(a))) continue;   // vertices: they would push the culprit out
        const size_t len = strlen(line);
        if (len >= 3 && line[len - 2] == 'P' && line[len - 3] == ' ') paroled.insert(uint32_t(a));
        window.push_back(uint32_t(a));
        if (window.size() > 16) {
            const uint32_t k = window.front();
            window.pop_front();
            if (paroled.erase(k)) { ParoleSurvived(k); ++freed; } else Survived(k);
        }
    }
    fclose(f);
    if (clean) { for (uint32_t k : window) { if (paroled.erase(k)) { ParoleSurvived(k); ++freed; } else Survived(k); } }
    else if (!window.empty()) { ++crashes; blame(); }   // no CLEAN at the end: a crash or a kill ended the game
    if (freed) Log("parole: %d banned writes were tried again and survived: a point back each", freed);
    SaveSuspects();
    int banned = 0, suspects = 0;
    for (const auto& [k, s] : g_sus) if (s.points) ++(s.points >= g_banPoints ? banned : suspects);
    char held[96];
    HeldText(held, sizeof held, float(heldPlay), float(heldFull));
    if (crashes) Log("last run (seed %u, held %s): %d crash(es), %d keys got a point; %d banned, %d suspects", seed,
                     held, crashes, int(hit.size()), banned, suspects);
    else Log("last run (seed %u, held %s) ended cleanly; %d banned, %d suspects", seed, held, banned, suspects);
}

// ---- writes ------------------------------------------------------------------------------------------------
bool LooksLikePointer(uint32_t v) {
    if (v < 0x10000 || v >= 0x80000000u) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    return VirtualQuery(reinterpret_cast<void*>(uintptr_t(v)), &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT;
}

// ---- glitch styles ----------------------------------------------------------------------------------------
// Each zone run has a style, used by 70 % of its writes (the rest take any): the same zone twice no longer looks
// the same. Low entropy is mostly drift, high entropy brings the others.
enum Style { S_Drift, S_Extreme, S_Zero, S_Flip, S_Swap, S_Bits, StyleCount };
const char* const StyleName[StyleCount] = {"drift", "extreme", "zeroed", "inverted", "swapped", "bit flips"};

int PickStyle(Rng& r, float e) {
    const float w[StyleCount] = {1.0f + 5.0f * (1.0f - e), 1.0f + 3.0f * e, 1.0f + e, 1.0f + e, 1.0f + 2.0f * e, 1.0f + 2.0f * e};
    float total = 0.0f;
    for (float x : w) total += x;
    float x = r.F() * total;
    for (int k = 0; k < StyleCount; ++k) {
        if (x < w[k]) return k;
        x -= w[k];
    }
    return S_Drift;
}

uint32_t ReadOriginal(uint32_t addr, int size) {
    uint32_t v = 0;
    if (!Undo::Original(addr, &v, size)) memcpy(&v, reinterpret_cast<void*>(uintptr_t(addr)), size_t(size));
    return v;
}

// Swap: the value of another variable of the same type in the zone, a real value of the game in the wrong place.
bool SwapValue(const ZVar& v, Rng& rng, uint32_t orig, uint32_t& out) {
    const std::vector<int>& idx = g_index[v.zone];
    if (idx.empty()) return false;
    const int size = TypeSize(v.type);
    for (int t = 0; t < 8; ++t) {
        const ZVar& o = g_zvars[idx[rng.Int(int(idx.size()))]];
        if (o.type != v.type || o.addr == v.addr) continue;
        const uint32_t x = ReadOriginal(o.addr, size);
        if (x == orig) continue;
        if (v.type == T_f32) { float f; memcpy(&f, &x, 4); if (!std::isfinite(f) || std::fabs(f) > 1e7f) continue; }
        if (v.type == T_i32) {
            // an integer gets another one of about its size: a count of 300 does not become 40 000
            const int64_t a = int32_t(orig), b = int32_t(x), lim = std::max<int64_t>(64, 4 * (a < 0 ? -a : a));
            if (LooksLikePointer(x) || b > lim || b < -lim) continue;
        }
        out = x;
        return true;
    }
    return false;
}

// New value for v from its original, by type and style. false: nothing sensible to write.
bool Mutate(const ZVar& v, float s, Rng& rng, uint32_t& out, int style) {
    const int size = TypeSize(v.type);
    const uint32_t mask = size == 1 ? 0xFFu : size == 2 ? 0xFFFFu : 0xFFFFFFFFu;
    const uint32_t orig = ReadOriginal(v.addr, size) & mask;
    if (g_chaos) {   // raw random bytes of the variable's size
        out = rng.Next() & mask;
        return out != orig;
    }
    // A dword may really be a pointer the analysis took for an int: a value that points to memory is never
    // touched, whatever the style. Neither is 0: it is often a null pointer the game fills when it needs it
    // (0xC8A808: a weapon's effect, created when 0; set to 1 the game wrote through it and crashed).
    if (v.type == T_i32 && (orig == 0 || LooksLikePointer(orig))) return false;
    if (style == S_Swap) {
        if (SwapValue(v, rng, orig, out)) return out != orig;
        style = S_Extreme;   // objects with no globals in their zone, or nothing of that type
    }
    switch (v.type) {
    case T_f32: {
        float f;
        memcpy(&f, &orig, 4);
        if (!std::isfinite(f)) return false;
        switch (style) {
        case S_Extreme:
            if (f == 0.0f) f = rng.Range(-1.0f, 1.0f) * (1.0f + 50.0f * s);
            else {
                const float k = rng.Range(4.0f, 8.0f + 40.0f * s);
                f *= rng.Chance(0.5f) ? k : 1.0f / k;
                if (rng.Chance(0.2f)) f = -f;
            }
            break;
        case S_Zero: f = f == 0.0f ? 1.0f : 0.0f; break;
        case S_Flip: if (f == 0.0f) return false; f = -f; break;
        case S_Bits: {   // bits 16..24: the top of the mantissa (up to +-50 %) and the low exponent bits (x2, x4)
            uint32_t b = orig ^ (1u << (16 + rng.Int(9)));
            memcpy(&f, &b, 4);
            if (!std::isfinite(f)) return false;
            break;
        }
        default:
            if (f == 0.0f) {
                if (!rng.Chance(0.6f)) return false;
                f = rng.Range(-1.0f, 1.0f) * (0.05f + 2.0f * s);
            } else {
                float k = 1.0f + rng.Range(0.1f, 0.5f + 3.5f * s);   // up to x4 / /4
                if (rng.Chance(0.5f)) k = 1.0f / k;
                if (rng.Chance(0.1f * s)) k = -k;
                if (rng.Chance(0.05f * s)) k = rng.Range(-10.0f, 10.0f);
                f *= k;
            }
        }
        memcpy(&out, &f, 4);
        return out != orig;
    }
    case T_i32: {
        int i = int(orig);
        const bool small = i >= -1000 && i <= 1000;
        switch (style) {
        case S_Extreme:
            if (small) i += (rng.Chance(0.5f) ? 1 : -1) * (5 + rng.Int(20 + int(200.0f * s)));
            else i = int(float(i) * (rng.Chance(0.5f) ? rng.Range(2.0f, 10.0f) : rng.Range(0.1f, 0.5f)));
            break;
        case S_Zero: i = 0; break;
        case S_Flip: i = small ? -i : i ^ 1; break;
        case S_Bits: i ^= 1 << rng.Int(16); break;
        default:
            if (small) {
                const int d = 1 + rng.Int(1 + int(4.0f * s));
                i += rng.Chance(0.5f) ? d : -d;
            } else {
                const float k = 1.0f + rng.Range(0.1f, 0.2f + 0.6f * s) * (rng.Chance(0.5f) ? 1.0f : -1.0f);
                i = int(float(i) * k);
            }
        }
        out = uint32_t(i);
        return out != orig;
    }
    case T_u16: {
        int i = int(orig);
        switch (style) {
        case S_Extreme: i += (rng.Chance(0.5f) ? 1 : -1) * (10 + rng.Int(50 + int(400.0f * s))); break;
        case S_Zero: i = i ? 0 : 1; break;
        case S_Flip: i ^= 1; break;
        case S_Bits: i ^= 1 << rng.Int(12); break;
        default: {
            const int d = 1 + rng.Int(1 + int(8.0f * s));
            i += rng.Chance(0.5f) ? d : -d;
        }
        }
        i = i < 0 ? 0 : i > 0xFFFF ? 0xFFFF : i;
        out = uint32_t(i);
        return out != orig;
    }
    default: {   // u8: a flag gets flipped, a small number moves
        int i = int(orig);
        switch (style) {
        case S_Extreme: i = i <= 1 ? i ^ 1 : rng.Int(256); break;
        case S_Zero: i = i ? 0 : 1; break;
        case S_Flip: i = i <= 1 ? i ^ 1 : 255 - i; break;
        case S_Bits: i ^= 1 << rng.Int(8); break;
        default:
            if (i <= 1) i ^= 1;
            else {
                const int d = 1 + rng.Int(1 + int(4.0f * s));
                i += rng.Chance(0.5f) ? d : -d;
                i = i < 0 ? 0 : i > 255 ? 255 : i;
            }
        }
        out = uint32_t(i);
        return out != orig;
    }
    }
}

// The same address again: rare inside a run (it would only redo the same glitch), less likely just after
// another run wrote it.
bool Repeat(const Active& z, uint32_t addr, Rng& w) {
    if (z.touched.count(addr) && w.Chance(0.9f)) return true;
    const auto it = g_recent.find(addr);
    return it != g_recent.end() && g_written - it->second < 300 && w.Chance(0.6f);
}

void Record(Active& z, uint32_t addr, uint32_t key, uint32_t val, int size, bool hold, uint8_t pool, uint16_t slot, uint32_t gen,
            bool parole = false) {
    if (g_journal) { fprintf(g_journal, parole ? "%08X %s P\n" : "%08X %s\n", key, ZoneSection[z.zone]); fflush(g_journal); }   // before the write
    Undo::Write(Owner(z.zone), addr, &val, size);
    g_changes.push_back({addr, key, uint8_t(Owner(z.zone)), pool, slot, gen});
    ++g_written;
    if (hold) z.held.push_back({addr, val, uint8_t(size), pool, slot, gen});
    z.touched.insert(addr);
    if (g_recent.size() > 8192) g_recent.clear();
    g_recent[addr] = g_written;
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
bool WriteObject(Active& z, Rng& w, int style) {
    Objects::Target t;
    bool parole;
    if (!Objects::Pick(z.zone, w, z.rngObj, z.strength, t) || Banned(t.key, w, parole)) return false;
    if (!Objects::Harmless(t.key) && Repeat(z, t.addr, t.shared ? w : z.rngObj)) return false;
    uint32_t val = t.value;   // shapes (collision, paths) come with their new value
    if (!t.direct) {
        const ZVar v{t.addr, uint8_t(z.zone), t.type, 0, 0};
        if (!Mutate(v, z.strength, t.shared ? w : z.rngObj, val, style)) return false;
        if (t.keep) {   // flags the game cannot lose keep their state
            const uint32_t orig = ReadOriginal(t.addr, TypeSize(t.type));
            val = (val & ~t.keep) | (orig & t.keep);
            if (val == orig) return false;
        }
    }
    Record(z, t.addr, t.key, val, TypeSize(t.type), Objects::Live(t.pool), t.pool, t.slot, t.gen, parole);   // the AI rewrites some
    return true;
}

// Floats that must stay in a range, whatever the style: out of it is a broken projection, not a glitch.
struct Bound { uint32_t addr; float lo, hi; };
constexpr Bound Bounds[] = {
    {0x8D5038, 15.0f, 150.0f},   // CDraw::ms_fFOV: 0 or less is an infinite projection (white screen)
};
// Globals the game divides integers by (found by scanning every div/idiv of the exe for a global divisor, or a
// register loaded from one just before): 0 there is a divide-by-zero crash (0x5DF465, CPed::SetGunFlashAlpha
// by the gun flash time 0x8D1370, zeroed by the Peds zone, 2026-12-13). Any other value is fair.
struct Divisor { uint32_t addr; uint8_t size; };
constexpr Divisor Divisors[] = {
    {0x8D1370, 2}, {0x8E242C, 4}, {0x8E3FF8, 4}, {0x969078, 4}, {0xA43C78, 4},
    {0xB7015C, 4}, {0xB74384, 1}, {0xC17044, 4}, {0xC17048, 4},
};

bool InBounds(uint32_t addr, uint32_t val) {
    for (const Divisor& d : Divisors)
        if (d.addr == addr) return (d.size == 1 ? (val & 0xFF) : d.size == 2 ? (val & 0xFFFF) : val) != 0;
    for (const Bound& b : Bounds)
        if (b.addr == addr) {
            float f;
            memcpy(&f, &val, 4);
            return std::isfinite(f) && f >= b.lo && f <= b.hi;
        }
    return true;
}

bool WriteOne(Active& z, Rng& w, int style) {
    const std::vector<int>& idx = g_index[z.zone];
    if (Objects::Bytes(z.zone) && (idx.empty() || w.Chance(0.5f))) return WriteObject(z, w, style);
    if (idx.empty()) return false;
    const ZVar& v = g_zvars[idx[w.Int(int(idx.size()))]];
    bool parole;
    if (Banned(v.addr, w, parole)) return false;
    if (v.users > 30 && !w.Chance(0.25f)) return false;   // shared by half the game: rarer
    if (Repeat(z, v.addr, w)) return false;
    uint32_t val;
    if (!Mutate(v, z.strength, w, val, style) || !InBounds(v.addr, val)) return false;
    const bool hold = !(v.flags & (F_ReadOnly | F_NeverWritten));
    Record(z, v.addr, v.addr, val, TypeSize(v.type), hold, 0, 0, 0, parole);
    return true;
}

// Each planned write takes exactly one number from the zone's stream, whatever happens to it, and uses it as
// the seed of its own stream for its tries: a try that fails (a banned key, a model not loaded) shifts nothing
// after it, and the same seed plays the same writes again.
void Writes(Active& z, int n) {
    for (int i = 0; i < n; ++i) {
        Rng w;
        w.Seed(z.rng.Next());
        const int style = w.Chance(0.7f) ? z.style : PickStyle(w, z.e);
        for (int tries = 0; tries < 30; ++tries) if (WriteOne(z, w, style)) break;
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
    g_ends[g_endCount % EndRing] = {z.serial, z.zone, !undo};
    ++g_endCount;
    z = Active{};
}

bool IsActive(int zone) {
    for (const Active& z : g_active) if (z.zone == zone) return true;
    return false;
}

void Launch(int zone, float e, float duration, uint32_t seed, float age) {
    int slot = 0;
    while (slot < MaxActive && g_active[slot].zone >= 0) ++slot;
    if (slot == MaxActive) return;
    Active& z = g_active[slot];
    z = Active{};
    z.zone = zone;
    z.serial = ++g_launches;
    z.age = age;
    z.rng.Seed(seed);
    z.rngObj.Seed(seed ^ 0xA5A5F00Du);
    z.e = e;
    z.style = PickStyle(z.rng, e);
    z.strength = 0.3f + 0.7f * std::sqrt(e);
    z.duration = duration;
    z.rate = Lerp(0.5f, g_rateMax, e) * g_zoneRate[zone];
    Log("zone %s start (%s, entropy %.0f %%, %.0f writes/s for %.0f s)", ZoneLabel[zone], StyleName[z.style], e * 100.0f, z.rate,
        z.duration - age);
    if (age < 1.0f) Writes(z, 1 + int(z.rate * 0.5f));   // a small burst to make it felt at once
}

bool Usable(int k) { return g_zoneOn[k] && g_zoneWeight[k] > 0 && (!g_index[k].empty() || Objects::Bytes(k)); }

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
    Launch(zone, e, Duration(zone, e, g_rng.F()), g_rng.Next(), 0.0f);
}

}  // namespace

void Init(const wchar_t* basePath, const wchar_t* ini, uint32_t seed) {
    wcscpy_s(g_iniPath, ini);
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
        g_persist[k] = IniInt(sec, L"Persist", k == Z_Lod || k == Z_Weather ? 0 : persistAll, ini) != 0;   // kept LODs: a
                                                                          // broken map for good; kept weather: stuck
    }
    g_rng.Seed(seed);
    Objects::Init(IniInt(L"General", L"Playable", 1, ini) != 0);
    swprintf_s(g_journalPath, L"%s.journal.log", basePath);
    swprintf_s(g_susPath, L"%s.suspects.txt", basePath);
    LoadSuspects();
    BlameLastRun();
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
    g_journal = _wfsopen(g_journalPath, L"w", _SH_DENYNO);   // readable while the game runs
    if (g_journal) { fprintf(g_journal, "# seed %u\n", unsigned(g_runSeed)); fflush(g_journal); }
    g_veh = AddVectoredExceptionHandler(1, OnException);
}

void Tick(float dt, float e) {
    if (const uintptr_t at = g_faultPending) {   // the game is still running: the fault was caught
        g_faultPending = 0;
        g_crashed = false;
        if (g_survivedN < 16) g_survived[g_survivedN++] = at;
        if (g_journal) { fprintf(g_journal, "# survived %08X\n", unsigned(at)); fflush(g_journal); }
        Log("  the game went on after that fault (another handler caught it): not a crash, %08X is left alone now",
            unsigned(at));
    }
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
    if (!g_auto) return;
    g_nextIn -= dt;
    if (g_nextIn <= 0.0f) {
        int active = 0;
        for (const Active& z : g_active) active += z.zone >= 0;
        if (active < 1 + int(e * float(g_maxZones - 1) + 0.5f)) Start(e);
        g_nextIn = Lerp(25.0f, 4.0f, e) * g_rng.Range(0.6f, 1.4f);
    }
}

void Force(float e) {
    Start(e);
}

bool ForceZone(int zone, float e) {
    if (zone < 0 || zone >= ZoneCount || IsActive(zone)) return false;
    if (g_index[zone].empty() && !Objects::Bytes(zone)) return false;
    Launch(zone, e, Duration(zone, e, g_rng.F()), g_rng.Next(), 0.0f);
    return IsActive(zone);
}

void SetAuto(bool on) { g_auto = on; }

int StartAmong(const int* zones, int n, float e) {
    int active = 0;
    for (const Active& z : g_active) active += z.zone >= 0;
    if (active >= g_maxZones) return -1;
    int total = 0, w[ZoneCount] = {};
    for (int i = 0; i < n; ++i) {
        const int k = zones[i];
        if (k < 0 || k >= ZoneCount || !Usable(k) || IsActive(k)) continue;
        w[k] = g_zoneWeight[k];
        total += w[k];
    }
    if (!total) return -1;
    int x = g_rng.Int(total);
    for (int k = 0; k < ZoneCount; ++k) {
        if (x < w[k]) { Launch(k, e, Duration(k, e, g_rng.F()), g_rng.Next(), 0.0f); return IsActive(k) ? k : -1; }
        x -= w[k];
    }
    return -1;
}

int PickZones(int* out, int n, uint32_t seed) {
    Rng r;
    r.Seed(seed);
    bool taken[ZoneCount] = {};
    int got = 0;
    while (got < n) {
        int total = 0, w[ZoneCount] = {};
        for (int k = 0; k < ZoneCount; ++k)
            if (!taken[k] && Usable(k) && !IsActive(k)) { w[k] = g_zoneWeight[k]; total += w[k]; }
        if (!total) break;
        int x = r.Int(total), k = 0;
        while (x >= w[k]) x -= w[k++];
        taken[k] = true;
        out[got++] = k;
    }
    return got;
}

// ---- fixed rules (Survival): the player's own settings are kept aside for the time of a run ----------------
struct Saved {
    bool on[ZoneCount]; int weight[ZoneCount]; float rate[ZoneCount], length[ZoneCount]; bool persist[ZoneCount];
    float zoneDuration, rateMax; int maxZones; bool chaos, autoStart;
};
Saved g_saved;
bool  g_ruled = false;

void SetRules(const Rules* r) {
    if (r && !g_ruled) {
        for (int k = 0; k < ZoneCount; ++k) {
            g_saved.on[k] = g_zoneOn[k]; g_saved.weight[k] = g_zoneWeight[k]; g_saved.rate[k] = g_zoneRate[k];
            g_saved.length[k] = g_zoneLength[k]; g_saved.persist[k] = g_persist[k];
        }
        g_saved.zoneDuration = g_zoneDuration; g_saved.rateMax = g_rateMax; g_saved.maxZones = g_maxZones;
        g_saved.chaos = g_chaos; g_saved.autoStart = g_auto;
        g_ruled = true;
    }
    if (r) {
        for (int k = 0; k < ZoneCount; ++k) {
            g_zoneOn[k] = r->on[k]; g_zoneWeight[k] = r->weight[k]; g_zoneRate[k] = r->rate[k];
            g_zoneLength[k] = r->length[k]; g_persist[k] = r->persist[k];
        }
        g_zoneDuration = r->zoneDuration; g_rateMax = r->rateMax; g_maxZones = r->maxZones;
        g_chaos = false; g_auto = true;
        g_nextIn = 5.0f;
        g_rng.Seed(r->seed);
        return;
    }
    if (!g_ruled) return;
    for (int k = 0; k < ZoneCount; ++k) {
        g_zoneOn[k] = g_saved.on[k]; g_zoneWeight[k] = g_saved.weight[k]; g_zoneRate[k] = g_saved.rate[k];
        g_zoneLength[k] = g_saved.length[k]; g_persist[k] = g_saved.persist[k];
    }
    g_zoneDuration = g_saved.zoneDuration; g_rateMax = g_saved.rateMax; g_maxZones = g_saved.maxZones;
    g_chaos = g_saved.chaos; g_auto = g_saved.autoStart;
    g_ruled = false;
}

int ActiveCount() {
    int n = 0;
    for (const Active& z : g_active) n += z.zone >= 0;
    return n;
}

// ---- settings, from the in-game menu: applied now and written to the ini -----------------------------------
void GetZone(int k, ZoneCfg& c) {
    c.on = g_zoneOn[k];
    c.weight = g_zoneWeight[k];
    c.duration = int(g_zoneLength[k] * 100.0f + 0.5f);
    c.rate = int(g_zoneRate[k] * 100.0f + 0.5f);
    c.persist = g_persist[k];
}


void SetZone(int k, const ZoneCfg& c) {
    g_zoneOn[k] = c.on;
    g_zoneWeight[k] = c.weight;
    g_zoneLength[k] = float(c.duration) / 100.0f;
    g_zoneRate[k] = float(c.rate) / 100.0f;
    g_persist[k] = c.persist;
    wchar_t sec[32];
    swprintf_s(sec, L"%hs", ZoneSection[k]);
    IniWrite(sec, L"Enabled", c.on, g_iniPath);
    IniWrite(sec, L"Weight", c.weight, g_iniPath);
    IniWrite(sec, L"Duration", c.duration, g_iniPath);
    IniWrite(sec, L"Rate", c.rate, g_iniPath);
    IniWrite(sec, L"Persist", c.persist, g_iniPath);
}

void GetGeneral(GeneralCfg& c) {
    c.writesPerSecond = int(g_rateMax + 0.5f);
    c.maxZones = g_maxZones;
    c.raw = g_chaos;
}

void SetGeneral(const GeneralCfg& c) {
    g_rateMax = float(c.writesPerSecond);
    g_maxZones = c.maxZones < 1 ? 1 : c.maxZones > MaxActive ? MaxActive : c.maxZones;
    g_chaos = c.raw;
    IniWrite(L"General", L"WritesPerSecond", c.writesPerSecond, g_iniPath);
    IniWrite(L"General", L"MaxZones", g_maxZones, g_iniPath);
    IniWrite(L"General", L"Chaos", c.raw, g_iniPath);
}

int MaxZonesLimit() { return MaxActive; }

void StopAll() {
    Sweep();   // StopAll comes from the keys, the menu, a cutscene: not always right after a tick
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
    char held[96];
    HeldText(held, sizeof held, g_playSeconds, g_fullSeconds);
    Log("freeze after %s: the last %d writes got a point, the last %d changes undone", held, blamed, undone);
}

// The player saw something broken (black screen, garbage on screen...): not a crash, so the journal would never
// learn it. The last writes get a point and everything is put back.
void Blame() {
    if (g_changes.empty()) return;
    int blamed = 0;
    char list[12 * 110 + 1] = "", *o = list, label[96];
    for (auto it = g_changes.rbegin(); it != g_changes.rend() && blamed < 32; ++it)
        if (!Objects::Harmless(it->key)) {
            Point(it->key);
            if (blamed++ < 12)
                o += sprintf_s(o, size_t(list + sizeof list - o), "\n  %08X %s", it->key, KeyLabel(it->key, label, sizeof label));
        }
    SaveSuspects();
    if (g_journal) { fputs("BLAME\n", g_journal); fflush(g_journal); }
    Log("blame (key): the last %d writes got a point, everything undone. Newest first:%s", blamed, list);
    StopAll();
}

uint32_t Written() { return g_written; }

void BlameBefore(uint32_t mark, const char* what) {
    if (g_changes.empty()) return;
    // g_changes[i] is write number g_written - size + i: the writes before the mark end at index n
    const uint32_t after = g_written - mark;
    const size_t n = after >= g_changes.size() ? 0 : g_changes.size() - after;
    int blamed = 0;
    for (size_t i = n; i-- > 0 && blamed < 32;)
        if (!Objects::Harmless(g_changes[i].key)) { Point(g_changes[i].key); ++blamed; }
    SaveSuspects();
    if (g_journal) { fputs("BLAME\n", g_journal); fflush(g_journal); }
    Log("%s again and again: the %d writes before the first time got a point, everything undone", what, blamed);
    StopAll();
}

void NoteHeld() {
    if (g_journal) { fprintf(g_journal, "# held %d %d\n", int(g_playSeconds), int(g_fullSeconds)); fflush(g_journal); }
}
void Shutdown() {
    if (g_veh) { RemoveVectoredExceptionHandler(g_veh); g_veh = nullptr; }
    if (!g_journal) return;
    // after a crash or a freeze the process often still ends through ExitProcess: that is not a clean exit
    if (!g_crashed) {
        NoteHeld();
        fputs("CLEAN\n", g_journal);
        char held[96];
        HeldText(held, sizeof held, g_playSeconds, g_fullSeconds);
        Log("game closed normally: held %s", held);
    }
    fclose(g_journal);
    g_journal = nullptr;
}

bool AnyActive() {
    for (const Active& z : g_active) if (z.zone >= 0) return true;
    return !g_changes.empty();
}
int Changes() { return Undo::Count(); }
int Blacklisted() { return int(g_black.size()); }

int Suspects() { int n = 0; for (const auto& [k, s] : g_sus) if (s.points && s.points < g_banPoints) ++n; return n; }

bool ActiveView(int i, ZoneView& v) {
    int n = 0;
    for (const Active& z : g_active) {
        if (z.zone < 0) continue;
        if (n++ == i) { v = {z.serial, z.zone, z.writes, z.age, z.duration, g_persist[z.zone], StyleName[z.style]}; return true; }
    }
    return false;
}

uint32_t EndCount() { return g_endCount; }

bool GetEnd(uint32_t n, ZoneEnd& e) {
    if (n >= g_endCount || g_endCount - n > uint32_t(EndRing)) return false;
    e = g_ends[n % EndRing];
    return true;
}

}  // namespace Chaos
