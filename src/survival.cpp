// SA.Randomizer - Survival (see survival.h).
//
// Ruleset S3 (change any number here, or what the zones hold, and the name must change too, or scores stop being
// comparable). S1 -> S2 (2026-12-12): the same numbers, but the zones were sorted again by the variable names
// (gta-reversed): ids, counters and the pad left out, new values in. S2 -> S3 (2026-12-25): the player's hunger
// left out of Misc, it killed the player again and again. The road node addresses left out of Traffic (crash).
//   zones: all but Missions, weight 10 (Misc 5), Camera and Visual 35 % long, Deform 5x the writes
//   damage is kept when a zone ends, except Camera, Visual, HUD, Lod and Weather (they would only make the screen
//   unreadable, or the map broken for good)
//   20 s zones, 6 writes/s, 4 zones at once at 100 %, entropy 0 -> 100 % in 12 minutes
//   score: 10 pts/s x (1 + 4 x entropy) x (1 + 0.5 x zones running); a zone that ends with the player alive
//   100 x (1 + 4 x entropy); every 5 minutes a stage, 1000 x its number
//   F10: 3 jokers (a full repair) for 20 % of the points; F8: 5 % of the points
//   the end: wasted, busted, another save loaded, given up from the menu, or the game crashed / closed
#include "survival.h"
namespace { constexpr char Ruleset[] = "S3"; }
#include "chaos.h"
#include "common.h"
#include "zones.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace Survival {
namespace {

constexpr float MinutesToFull = 12.0f, StageSeconds = 300.0f;
constexpr int   Jokers = 3;
constexpr uintptr_t PlayerState = 0xB7CE74;   // CWorld::Players[0].m_nPlayerState: 1 wasted, 2 busted

wchar_t g_scoresPath[MAX_PATH], g_runPath[MAX_PATH];
std::vector<Score> g_scores;

bool  g_on = false, g_daily = false;
double g_points = 0.0;
float g_time = 0.0f, g_saveIn = 0.0f, g_stageAge = 99.0f, g_mult = 1.0f;
int   g_jokers = Jokers, g_stage = 0;
uint32_t g_endsSeen = 0;
uintptr_t g_ped = 0;
int g_pedGen = -1;

// The player's ped pool slot flags: the low 7 bits count the peds made in that slot, so a ped made again by a
// loaded save (often at the same address) shows. -1: not found.
int PedGen(uintptr_t ped) {
    const uintptr_t pool = Mem<uintptr_t>(0xB74490);   // CPools::ms_pPedPool
    if (!pool || !ped) return -1;
    const uintptr_t base = Mem<uintptr_t>(pool);
    const uint8_t* flags = Mem<uint8_t*>(pool + 4);
    const int size = Mem<int>(pool + 8);
    if (!base || !flags || ped < base || (ped - base) % 0x7C4) return -1;
    const uintptr_t slot = (ped - base) / 0x7C4;
    return int(slot) < size ? flags[slot] : -1;
}

bool  g_over = false, g_record = false;
int   g_rank = 0, g_overPoints = 0;
float g_overTime = 0.0f;
char  g_overEnd[12] = "";
DWORD g_overAt = 0;

void Today(int& y, int& m, int& d) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    y = t.wYear; m = t.wMonth; d = t.wDay;
}

// "<points> <seconds> <yyyy-mm-dd> <S3> <free|daily> <end>"
std::vector<std::string> g_oldScores;   // lines of the other rulesets: not shown, kept in the file
void SaveScores() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_scoresPath, L"w") != 0 || !f) return;
    fprintf(f, "# SA.Randomizer: Survival top 10 (points seconds date rules kind end)\n");
    for (const Score& s : g_scores)
        fprintf(f, "%d %d %04d-%02d-%02d %s %s %s\n", s.points, s.seconds, s.year, s.month, s.day, Ruleset, s.daily ? "daily" : "free", s.end);
    for (const std::string& l : g_oldScores) fputs(l.c_str(), f);
    fclose(f);
}

void LoadScores() {
    g_scores.clear();
    g_oldScores.clear();
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_scoresPath, L"r") != 0 || !f) return;
    char line[160], rules[8], kind[8];
    while (fgets(line, sizeof line, f)) {
        Score s{};
        if (sscanf_s(line, "%d %d %d-%d-%d %7s %7s %11s", &s.points, &s.seconds, &s.year, &s.month, &s.day,
                     rules, unsigned(sizeof rules), kind, unsigned(sizeof kind), s.end, unsigned(sizeof s.end)) != 8) continue;
        if (strcmp(rules, Ruleset) != 0) { g_oldScores.push_back(line); continue; }   // another ruleset: not comparable
        s.daily = strcmp(kind, "daily") == 0;
        g_scores.push_back(s);
    }
    fclose(f);
}

// Into the top 10: its rank (1..10), 0 if it does not get in.
int AddScore(int points, int seconds, bool daily, const char* end) {
    int rank = 1;   // a tie goes after the older score
    for (const Score& o : g_scores) rank += o.points >= points;
    Score s{};
    s.points = points;
    s.seconds = seconds;
    s.daily = daily;
    Today(s.year, s.month, s.day);
    snprintf(s.end, sizeof s.end, "%s", end);
    g_scores.push_back(s);
    std::stable_sort(g_scores.begin(), g_scores.end(), [](const Score& a, const Score& b) { return a.points > b.points; });
    if (g_scores.size() > 10) g_scores.resize(10);
    if (rank > 10) rank = 0;
    SaveScores();
    return rank;
}

// The run in progress, rewritten every second: if the game dies, the next start scores it.
void SaveRun() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_runPath, L"w") != 0 || !f) return;
    fprintf(f, "%d %d %d\n", int(g_points), int(g_time), g_daily ? 1 : 0);
    fclose(f);
}

Chaos::Rules RulesS3(uint32_t seed) {
    Chaos::Rules r{};
    for (int k = 0; k < ZoneCount; ++k) {
        r.on[k] = k != Z_Missions;
        r.weight[k] = k == Z_Misc ? 5 : 10;
        r.length[k] = k == Z_Camera || k == Z_Visual ? 0.35f : 1.0f;
        r.rate[k] = k == Z_Deform ? 5.0f : 1.0f;
        r.persist[k] = !(k == Z_Camera || k == Z_Visual || k == Z_Hud || k == Z_Lod || k == Z_Weather);
    }
    r.zoneDuration = 20.0f;
    r.rateMax = 6.0f;
    r.maxZones = 4;
    r.seed = seed;
    return r;
}

void End(const char* why) {
    if (!g_on) return;
    g_on = false;
    Chaos::StopAll();
    Chaos::SetRules(nullptr);
    const int pts = int(g_points);
    const int best = g_scores.empty() ? 0 : g_scores.front().points;
    g_rank = AddScore(pts, int(g_time), g_daily, why);
    g_record = g_rank == 1 && pts > best;
    _wremove(g_runPath);
    g_over = true;
    g_overPoints = pts;
    g_overTime = g_time;
    snprintf(g_overEnd, sizeof g_overEnd, "%s", why);
    g_overAt = GetTickCount();
    Log("survival over (%s): %d points in %d s, rank %d", why, pts, int(g_time), g_rank);
}

void AddPoints(double p) { g_points += p; if (g_points < 0.0) g_points = 0.0; }

}  // namespace

static_assert(ZoneCount == 15, "Chaos::Rules holds 15 zones");

void Init(const wchar_t* basePath) {
    swprintf_s(g_scoresPath, L"%s.scores.txt", basePath);
    swprintf_s(g_runPath, L"%s.run.txt", basePath);
    LoadScores();
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_runPath, L"r") == 0 && f) {   // the last run never ended: the game crashed or was closed
        int pts = 0, secs = 0, daily = 0;
        const bool ok = fscanf_s(f, "%d %d %d", &pts, &secs, &daily) == 3;
        fclose(f);
        _wremove(g_runPath);
        if (ok && secs > 0) {
            const int rank = AddScore(pts, secs, daily != 0, "closed");
            Log("survival: the last run ended with the game (%d points in %d s, rank %d)", pts, secs, rank);
        }
    }
}

bool Active() { return g_on; }

void Start(bool daily) {
    if (g_on) return;
    Chaos::StopAll();
    uint32_t seed;
    if (daily) {   // the same zones in the same order for everyone today
        int y, m, d;
        Today(y, m, d);
        seed = Rng::Hash(uint32_t(y * 10000 + m * 100 + d) ^ 0x53325332u);
    } else {
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        seed = uint32_t(t.QuadPart) ^ GetTickCount();
    }
    const Chaos::Rules r = RulesS3(seed);
    Chaos::SetRules(&r);
    g_on = true;
    g_daily = daily;
    g_points = 0.0;
    g_time = 0.0f;
    g_saveIn = 1.0f;
    g_stage = 0;
    g_stageAge = 99.0f;
    g_jokers = Jokers;
    g_endsSeen = Chaos::EndCount();
    g_ped = Mem<uintptr_t>(Addr::PlayerPed);
    g_pedGen = PedGen(g_ped);
    g_over = false;
    SaveRun();
    Log("survival start (%s, %s)", Ruleset, daily ? "daily challenge" : "free run");
}

void GiveUp() { End("gave up"); }

void Tick(float dt, float& entropy) {
    if (!g_on) return;
    const uintptr_t ped = Mem<uintptr_t>(Addr::PlayerPed);
    const uint8_t state = Mem<uint8_t>(PlayerState);
    if (state == 1) { End("wasted"); return; }
    if (state == 2) { End("busted"); return; }
    if (ped != g_ped || PedGen(ped) != g_pedGen) { End("reloaded"); return; }   // another save was loaded

    g_time += dt;
    entropy += dt * 100.0f / (MinutesToFull * 60.0f);
    if (entropy > 100.0f) entropy = 100.0f;
    const float e = entropy * 0.01f;
    g_mult = (1.0f + 4.0f * e) * (1.0f + 0.5f * float(Chaos::ActiveCount()));
    AddPoints(10.0 * double(dt) * double(g_mult));

    Chaos::ZoneEnd z;   // every zone that ended with the player still alive
    for (const uint32_t n = Chaos::EndCount(); g_endsSeen < n; ++g_endsSeen)
        if (Chaos::GetEnd(g_endsSeen, z)) AddPoints(100.0 * (1.0 + 4.0 * double(e)));

    g_stageAge += dt;
    const int stage = int(g_time / StageSeconds);
    if (stage > g_stage) {
        g_stage = stage;
        g_stageAge = 0.0f;
        AddPoints(1000.0 * stage);
        Log("survival: stage %d (%d points)", stage, int(g_points));
    }
    g_saveIn -= dt;
    if (g_saveIn <= 0.0f) { g_saveIn = 1.0f; SaveRun(); }
}

bool Joker() {
    if (!g_on || g_jokers <= 0) return false;
    --g_jokers;
    g_points *= 0.8;
    Chaos::StopAll();
    g_endsSeen = Chaos::EndCount();   // the zones the repair ended are no bonus
    Log("survival: joker (%d left), %d points", g_jokers, int(g_points));
    return true;
}

void Blamed() {
    if (g_on) g_points *= 0.95;
}

const char* RulesName() { return Ruleset; }
const char* RulesText() { return "S3: 12 min, 4 zones, damage kept"; }

int Top(Score* out, int n) {
    int k = 0;
    for (const Score& s : g_scores) { if (k >= n) break; out[k++] = s; }
    return k;
}

bool GetView(View& v) {
    if (g_over && GetTickCount() - g_overAt > 12000) g_over = false;
    if (!g_on && !g_over) return false;
    v.running = g_on;
    v.points = g_on ? int(g_points) : g_overPoints;
    v.seconds = g_on ? g_time : g_overTime;
    v.jokers = g_jokers;
    v.stage = g_stage;
    v.stageAge = g_stageAge;
    v.mult = g_mult;
    v.daily = g_daily;
    v.over = g_over && !g_on;
    v.record = g_record;
    v.rank = g_rank;
    snprintf(v.end, sizeof v.end, "%s", g_overEnd);
    return true;
}


}  // namespace Survival
