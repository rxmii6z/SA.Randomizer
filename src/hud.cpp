// SA.Randomizer - the HUD. Positions are in 640x448 units, like the game's own HUD: the radar sits at x 40..134,
// y 344..420, the money and the wanted stars end around y 120 on the right.
#include "hud.h"
#include "chaos.h"
#include "draw.h"
#include "menu.h"
#include "modes.h"
#include "survival.h"
#include "zones.h"
#include <cmath>
#include <cstdio>

namespace Hud {
namespace {
using namespace Gfx;

const RGBA ZoneColor[ZoneCount] = {
    {180, 100, 255, 255},   // Audio
    {60, 210, 255, 255},    // Camera
    {255, 130, 30, 255},    // Collision
    {255, 230, 60, 255},    // Hud
    {40, 200, 150, 255},    // Lod
    {170, 170, 170, 255},   // Misc
    {255, 80, 160, 255},    // Missions
    {100, 230, 80, 255},    // Peds
    {80, 120, 255, 255},    // Physics
    {210, 170, 110, 255},   // Traffic
    {255, 60, 60, 255},     // Vehicles
    {150, 255, 230, 255},   // Visual
    {190, 190, 90, 255},    // Weapons
    {140, 200, 255, 255},   // Weather
    {255, 120, 100, 255},   // Deform
};

// ---- zone cards ----------------------------------------------------------------------------------------------
constexpr float CardW = 120.0f, CardH = 28.0f, CardGap = 4.0f, CardRight = 632.0f, CardTop = 135.0f;
constexpr DWORD SlideIn = 250, Hold = 1400, FadeOut = 500;
constexpr int MaxCards = 16;

struct Card {
    uint32_t serial = 0;   // 0: free
    int zone = 0, writes = 0;
    const char* style = "";
    float age = 0, duration = 1, y = -1;
    bool persist = false, kept = false, seen = false;
    DWORD born = 0, ended = 0;   // GetTickCount, ended 0 while it runs
};
Card g_cards[MaxCards];
uint32_t g_endsRead = 0;
DWORD g_last = 0;

Card* Find(uint32_t serial) {
    for (Card& c : g_cards) if (c.serial == serial) return &c;
    return nullptr;
}

void Update(DWORD now, bool cards) {
    if (!cards) {
        for (Card& c : g_cards) c.serial = 0;
        g_endsRead = Chaos::EndCount();
        return;
    }
    // ends first: a card that ended and a new one in the same frame
    Chaos::ZoneEnd e;
    for (const uint32_t n = Chaos::EndCount(); g_endsRead < n; ++g_endsRead)
        if (Chaos::GetEnd(g_endsRead, e))
            if (Card* c = Find(e.serial); c && !c->ended) { c->ended = now ? now : 1; c->kept = e.kept; }
    for (Card& c : g_cards) c.seen = false;
    Chaos::ZoneView v;
    for (int i = 0; Chaos::ActiveView(i, v); ++i) {
        Card* c = Find(v.serial);
        if (!c) {
            for (Card& f : g_cards) if (!f.serial) { c = &f; break; }
            if (!c) break;
            *c = Card{};
            c->serial = v.serial;
            c->born = now;
        }
        c->zone = v.zone;
        c->writes = v.writes;
        c->age = v.age;
        c->duration = v.duration > 0.1f ? v.duration : 0.1f;
        c->persist = v.persist;
        c->style = v.style;
        c->seen = true;
    }
    for (Card& c : g_cards) {
        if (!c.serial) continue;
        if (!c.seen && !c.ended) { c.ended = now; c.kept = false; }   // missed the end: say repaired
        if (c.ended && now - c.ended > Hold + FadeOut) c.serial = 0;
    }
}

float EaseOut(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return 1.0f - (1.0f - t) * (1.0f - t); }

RGBA Fade(RGBA c, float a) { c.a = uint8_t(float(c.a) * a); return c; }
uint32_t FadeAbgr(uint32_t abgr, float a) { return (abgr & 0x00FFFFFFu) | uint32_t(float(abgr >> 24) * a) << 24; }

void DrawCards(DWORD now, float dt) {
    // the running ones first (oldest on top), then the ending ones under them
    Card* order[MaxCards];
    int n = 0;
    for (int pass = 0; pass < 2; ++pass)
        for (Card& c : g_cards)
            if (c.serial && (c.ended != 0) == (pass == 1)) order[n++] = &c;
    for (int i = 1; i < n; ++i)   // by birth inside each group
        for (int j = i; j > 0 && (order[j - 1]->ended != 0) == (order[j]->ended != 0) && order[j - 1]->born > order[j]->born; --j) {
            Card* t = order[j]; order[j] = order[j - 1]; order[j - 1] = t;
        }
    if (!n) return;

    struct Placed { Card* c; float x, y, a; };
    Placed p[MaxCards];
    const float follow = 1.0f - std::exp(-dt * 12.0f);
    for (int i = 0; i < n; ++i) {
        Card& c = *order[i];
        const float target = CardTop + float(i) * (CardH + CardGap);
        c.y = c.y < 0 ? target : c.y + (target - c.y) * follow;
        float slide = 1.0f - EaseOut(float(now - c.born) / float(SlideIn)), a = 1.0f;
        if (c.ended && now - c.ended > Hold) {
            const float t = float(now - c.ended - Hold) / float(FadeOut);
            a = 1.0f - (t > 1 ? 1 : t);
            slide = t * t;
        }
        p[i] = {&c, CardRight - CardW + slide * (CardW + 20.0f), c.y, a};
    }

    for (int i = 0; i < n; ++i) {   // boxes
        const Placed& q = p[i];
        const Card& c = *q.c;
        const RGBA col = ZoneColor[c.zone];
        Rect(q.x, q.y, q.x + CardW, q.y + CardH, Fade({8, 8, 10, 200}, q.a));
        Rect(q.x, q.y, q.x + 3.0f, q.y + CardH, Fade(col, q.a));
        float left = c.ended ? 0.0f : 1.0f - c.age / c.duration;
        left = left < 0 ? 0 : left > 1 ? 1 : left;
        Rect(q.x + 3.0f, q.y + CardH - 2.5f, q.x + CardW, q.y + CardH, Fade({40, 40, 44, 200}, q.a));
        if (left > 0) Rect(q.x + 3.0f, q.y + CardH - 2.5f, q.x + 3.0f + (CardW - 3.0f) * left, q.y + CardH, Fade(col, q.a));
    }
    Font(2, 0.36f, 0.9f, 1);   // names
    for (int i = 0; i < n; ++i) {
        const Placed& q = p[i];
        Text(q.x + 8.0f, q.y + 2.0f, ZoneLabel[q.c->zone], FadeAbgr(Abgr(ZoneColor[q.c->zone]), q.a));
    }
    Flush();
    char s[48];
    Font(1, 0.22f, 0.62f, 1);   // writes
    for (int i = 0; i < n; ++i) {
        const Placed& q = p[i];
        snprintf(s, sizeof s, "%s  %d", q.c->style, q.c->writes);
        Text(q.x + 8.0f, q.y + 15.0f, s, FadeAbgr(0xFFB4B4B4u, q.a));
    }
    Flush();
    Font(1, 0.22f, 0.62f, 2);   // time left, or how it ended
    for (int i = 0; i < n; ++i) {
        const Placed& q = p[i];
        const Card& c = *q.c;
        uint32_t col = 0xFFDCDCDCu;
        if (c.ended) { snprintf(s, sizeof s, c.kept ? "KEPT" : "REPAIRED"); col = c.kept ? 0xFF3C96FFu : 0xFF64E664u; }
        else {
            const float rest = c.duration - c.age;
            snprintf(s, sizeof s, c.persist ? "%.0fs  keeps" : "%.0fs", rest > 0 ? rest : 0.0f);
        }
        Text(q.x + CardW - 5.0f, q.y + 15.0f, s, FadeAbgr(col, q.a));
    }
    Flush();
}

// ---- entropy bar under the radar -----------------------------------------------------------------------------
void DrawBar(const State& s) {
    const float x1 = 40.0f, x2 = 134.0f, y1 = 424.0f, y2 = 428.0f, e = s.entropy01 < 0 ? 0 : s.entropy01 > 1 ? 1 : s.entropy01;
    const uint8_t r = uint8_t(e < 0.5f ? 255.0f * e * 2.0f : 255.0f), g = uint8_t(e < 0.5f ? 255.0f : 255.0f * (1.0f - e) * 2.0f);
    const RGBA col{r, g, 40, 255};
    Rect(x1 - 1.0f, y1 - 1.0f, x2 + 1.0f, y2 + 1.0f, {0, 0, 0, 190});
    if (e > 0) Rect(x1, y1, x1 + (x2 - x1) * e, y2, s.paused ? RGBA{120, 120, 120, 255} : col);

    char t[96];
    const bool area = Modes::Get() == Modes::M_Contamination && !s.synced;
    int len = snprintf(t, sizeof t, "%s %.0f%%  %s", area ? "AREA" : "ENTROPY", e * 100.0f, s.paused ? "PAUSED" : s.mode);
    for (char* c = t; *c; ++c) if (*c >= 'a' && *c <= 'z') *c = char(*c - 32);
    if (s.synced) snprintf(t + len, sizeof t - len, "  SYNC %u", s.seed);
    else if (s.seed) snprintf(t + len, sizeof t - len, "  SEED %u", s.seed);
    Font(1, 0.22f, 0.62f, 1);
    Text(x1, y2 + 2.0f, t, s.paused ? 0xFF50DCFFu : 0xFFDCDCDCu);
    const char* ev;
    float age;
    if (Modes::LastEvent(ev, age) && age < 2.5f) {   // events mode: what just started a zone
        Font(2, 0.4f, 1.0f, 1);
        Text(x2 + 6.0f, y1 - 6.0f, ev, FadeAbgr(0xFF3CC8FFu, age < 1.5f ? 1.0f : (2.5f - age)));
    }
    Flush();
}

// ---- roulette: three zones to pick from, at the top of the screen --------------------------------------------
void DrawRoulette() {
    int z[3], n;
    float left;
    if (!Modes::Roulette(z, n, left)) return;
    const float w = 96.0f, gap = 6.0f, total = w * float(n) + gap * float(n - 1), x0 = 320.0f - total * 0.5f, y = 40.0f;
    Rect(x0 - 6.0f, y - 18.0f, x0 + total + 6.0f, y + 34.0f, {8, 8, 10, 200});
    for (int k = 0; k < n; ++k) {
        const float x = x0 + float(k) * (w + gap);
        Rect(x, y, x + w, y + 28.0f, {30, 30, 34, 230});
        Rect(x, y + 25.0f, x + w, y + 28.0f, ZoneColor[z[k]]);
    }
    char s[48];
    snprintf(s, sizeof s, "ROULETTE  -  PICK A ZONE  (%.0f)", left > 0 ? left : 0.0f);
    Font(1, 0.26f, 0.75f, 1);
    Text(x0, y - 15.0f, s, 0xFFDCDCDCu);
    Flush();
    Font(2, 0.36f, 0.9f, 1);
    for (int k = 0; k < n; ++k) {
        snprintf(s, sizeof s, "%d  %s", k + 1, ZoneLabel[z[k]]);
        Text(x0 + float(k) * (w + gap) + 6.0f, y + 6.0f, s, Abgr(ZoneColor[z[k]]));
    }
    Flush();
}

// ---- Survival: the run at the top, a banner at each stage, the end screen ------------------------------------
void Thousands(char* out, size_t n, int v) {   // 45210 -> "45 210"
    char d[16];
    const int len = snprintf(d, sizeof d, "%d", v < 0 ? 0 : v);
    size_t k = 0;
    for (int i = 0; i < len && k + 2 < n; ++i) {
        if (i && (len - i) % 3 == 0) out[k++] = ' ';
        out[k++] = d[i];
    }
    out[k] = 0;
}

void DrawSurvival() {
    Survival::View v;
    if (!Survival::GetView(v)) return;
    char pts[24], s[96];
    Thousands(pts, sizeof pts, v.points);
    const int secs = int(v.seconds);
    if (v.running) {
        const float x1 = 240.0f, x2 = 400.0f, y1 = 4.0f, y2 = 46.0f;
        Rect(x1, y1, x2, y2, {8, 8, 10, 190});
        Rect(x1, y2 - 2.0f, x2, y2, {150, 20, 20, 230});
        Font(1, 0.24f, 0.7f, 0);
        snprintf(s, sizeof s, "SURVIVAL%s   %d:%02d", v.daily ? " DAILY" : "", secs / 60, secs % 60);
        Text(320.0f, y1 + 2.0f, s, 0xFFDCDCDCu);
        snprintf(s, sizeof s, "x%.1f    JOKERS %d    STAGE %d", v.mult, v.jokers, v.stage);
        Text(320.0f, y1 + 31.0f, s, 0xFFB4B4B4u);
        Flush();
        Font(3, 0.7f, 1.4f, 0);
        Text(320.0f, y1 + 11.0f, pts, 0xFF50DCFFu);
        Flush();
        if (v.stage > 0 && v.stageAge < 3.0f) {   // the stage banner
            const float a = v.stageAge < 2.0f ? 1.0f : 3.0f - v.stageAge;
            snprintf(s, sizeof s, "STAGE %d", v.stage);
            Font(3, 1.4f, 2.8f, 0);
            Text(320.0f, 110.0f, s, FadeAbgr(0xFF3CC8FFu, a));
            Flush();
        }
        return;
    }
    if (!v.over) return;   // the end screen
    const float x1 = 200.0f, x2 = 440.0f, y1 = 140.0f, y2 = 262.0f;
    Rect(x1, y1, x2, y2, {8, 8, 10, 215});
    Rect(x1, y1, x2, y1 + 34.0f, {150, 20, 20, 235});
    Font(3, 1.0f, 2.0f, 0);
    Text(320.0f, y1 + 4.0f, "RUN OVER", 0xFFFFFFFFu);
    Flush();
    for (char* c = v.end; *c; ++c) if (*c >= 'a' && *c <= 'z') *c = char(*c - 32);
    Font(2, 0.5f, 1.2f, 0);
    Text(320.0f, y1 + 40.0f, v.end, 0xFF5050FFu);
    Flush();
    Font(3, 0.9f, 1.8f, 0);
    snprintf(s, sizeof s, "%s PTS", pts);
    Text(320.0f, y1 + 58.0f, s, 0xFF50DCFFu);
    Flush();
    Font(1, 0.3f, 0.85f, 0);
    snprintf(s, sizeof s, "%d:%02d SURVIVED", secs / 60, secs % 60);
    Text(320.0f, y1 + 84.0f, s, 0xFFDCDCDCu);
    if (v.record) snprintf(s, sizeof s, "NEW RECORD!");
    else if (v.rank) snprintf(s, sizeof s, "#%d IN YOUR TOP 10", v.rank);
    else snprintf(s, sizeof s, "NOT IN YOUR TOP 10");
    Text(320.0f, y1 + 96.0f, s, v.record ? 0xFF3CC8FFu : 0xFFB4B4B4u);
    Flush();
    Font(1, 0.22f, 0.62f, 0);
    snprintf(s, sizeof s, "SA.RANDOMIZER SURVIVAL %s - %s", Survival::RulesName(), v.daily ? "DAILY CHALLENGE" : "FREE RUN");
    Text(320.0f, y2 - 11.0f, s, 0xFF909090u);
    Flush();
}

}  // namespace

void Draw(const State& s) {
    const DWORD now = GetTickCount();
    const float dt = g_last ? float(now - g_last) * 0.001f : 0.0f;
    g_last = now;
    Update(now, s.showCards);
    if (Menu::Open() || Mem<int>(Addr::GameState) != 9 || Mem<uint8_t>(Addr::MenuActive) || Mem<uint8_t>(Addr::CutsceneRun)) return;
    if (!Begin()) return;
    if (s.showCards) DrawCards(now, dt > 0.25f ? 0.25f : dt);
    if (s.showBar) DrawBar(s);
    if (!Survival::Active()) DrawRoulette();
    DrawSurvival();
}

}  // namespace Hud
