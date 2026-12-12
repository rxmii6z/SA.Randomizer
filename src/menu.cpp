// SA.Randomizer - the in-game menu (F6). While it is open the game is paused (CTimer::m_CodePause) and the zones
// stop ageing; every change is applied at once and written to the ini.
//
// Each page is a list of lines: Up/Down picks one, Left/Right changes its value, Enter opens or runs it,
// Backspace goes back, the menu key closes it.
#include "menu.h"
#include "common.h"
#include "chaos.h"
#include "zones.h"
#include "draw.h"
#include "modes.h"
#include "survival.h"
#include <cstdio>
#include <cstring>

namespace Menu {
namespace {

Host g_h{};
bool g_open = false, g_closing = false;

constexpr uintptr_t CodePause = 0xB7CB48;   // bool CTimer::m_CodePause

enum Page { P_Main, P_Zones, P_Zone, P_Settings, P_Tools, P_Run, P_Survival, P_Count };
Page  g_page = P_Main;
int   g_sel[P_Count] = {};
int   g_zone = 0;        // the zone P_Zone edits
int   g_toolZone = 0;    // the zone "Start a zone" would start
bool  g_daily = false;   // Survival: the next run is the daily challenge
char  g_msg[96] = "";
DWORD g_msgAt = 0;

void Message(const char* fmt, const char* arg) {
    snprintf(g_msg, sizeof g_msg, fmt, arg);
    g_msgAt = GetTickCount();
}

void IniWrite(const wchar_t* sec, const wchar_t* key, int v) {
    wchar_t buf[16];
    swprintf_s(buf, L"%d", v);
    WritePrivateProfileStringW(sec, key, buf, g_h.ini);
}

int Clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// ---- keys: edge, plus auto-repeat for the ones that move or change ------------------------------------------
bool FocusOk() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
bool Down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

struct Key { int vk; bool was; DWORD next; };
Key g_keys[] = {{VK_UP}, {VK_DOWN}, {VK_LEFT}, {VK_RIGHT}, {VK_RETURN}, {VK_BACK}, {0}};
enum { K_Up, K_Down, K_Left, K_Right, K_Enter, K_Back, K_Menu, K_Count };

bool Hit(int i, bool repeat) {
    Key& k = g_keys[i];
    const bool d = Down(k.vk);
    const DWORD now = GetTickCount();
    bool hit = false;
    if (d && !k.was) { hit = true; k.next = now + 350; }
    else if (d && repeat && int(now - k.next) >= 0) { hit = true; k.next = now + 60; }
    k.was = d;
    return hit;
}

// ---- pages ---------------------------------------------------------------------------------------------------
struct Line { char label[40]; char value[40]; };
constexpr int MaxLines = 20;

const char* OnOff(bool b) { return b ? "ON" : "OFF"; }

int Build(Page p, Line* l) {
    int n = 0;
    auto add = [&](const char* label, const char* value) {
        snprintf(l[n].label, sizeof l[n].label, "%s", label);
        snprintf(l[n].value, sizeof l[n].value, "%s", value);
        ++n;
    };
    char v[40];
    switch (p) {
    case P_Main: {
        const bool run = Survival::Active();
        add("Randomizer Mode", run ? "SURVIVAL ON  >" : ">");
        add("Zones", run ? "locked in a run" : ">");
        add("Settings", run ? "locked in a run" : ">");
        add("Tools", run ? "locked in a run" : ">");
        add("Close", "");
        break;
    }
    case P_Run:
        add("Survival", Survival::Active() ? "running  >" : ">");
        add("Back", "");
        break;
    case P_Survival: {
        const bool run = Survival::Active();
        add(run ? "Give up the run" : "Start a run", run ? "" : "ENTER");
        add("Daily challenge", run ? "-" : OnOff(g_daily));
        add("Rules", Survival::RulesText());
        Survival::Score top[5];
        const int k = Survival::Top(top, 5);
        if (!k) add("No score yet", "");
        for (int i = 0; i < k; ++i) {
            char lab[40];
            snprintf(lab, sizeof lab, "%d.  %d pts", i + 1, top[i].points);
            snprintf(v, sizeof v, "%d:%02d  %02d/%02d  %s%s", top[i].seconds / 60, top[i].seconds % 60, top[i].day, top[i].month,
                     top[i].end, top[i].daily ? "  daily" : "");
            add(lab, v);
        }
        add("Back", "");
        break;
    }
    case P_Zones:
        for (int k = 0; k < ZoneCount; ++k) {
            Chaos::ZoneCfg c;
            Chaos::GetZone(k, c);
            if (c.on) snprintf(v, sizeof v, "weight %d%s   ON", c.weight, c.persist ? "  keep" : "");
            else snprintf(v, sizeof v, "OFF");
            add(ZoneLabel[k], v);
        }
        add("Back", "");
        break;
    case P_Zone: {
        Chaos::ZoneCfg c;
        Chaos::GetZone(g_zone, c);
        add("Enabled", OnOff(c.on));
        snprintf(v, sizeof v, "%d", c.weight);       add("Weight (how often)", v);
        snprintf(v, sizeof v, "%d %%", c.duration);  add("Duration", v);
        snprintf(v, sizeof v, "%d %%", c.rate);      add("Writes per second", v);
        add("When it ends", c.persist ? "keep the damage" : "repair");
        add("Back", "");
        break;
    }
    case P_Settings: {
        Chaos::GeneralCfg c;
        Chaos::GetGeneral(c);
        snprintf(v, sizeof v, "< %s >", Modes::Name(Modes::Get()));
        add("Mode", v);
        if (*g_h.speedMinutes > 0.0f) snprintf(v, sizeof v, "%.0f min", *g_h.speedMinutes); else snprintf(v, sizeof v, "never");
        add("Entropy reaches 100 % in", v);
        snprintf(v, sizeof v, "%d", c.maxZones);         add("Zones at once (max)", v);
        snprintf(v, sizeof v, "%d", c.writesPerSecond);  add("Writes per second (max)", v);
        add("Raw random bytes", OnOff(c.raw));
        add("Show the entropy bar", OnOff(*g_h.showMeter));
        add("Show the zone cards", OnOff(*g_h.showNames));
        add("Back", "");
        break;
    }
    case P_Tools:
        snprintf(v, sizeof v, "< %s >", ZoneLabel[g_toolZone]);  add("Start a zone", v);
        snprintf(v, sizeof v, "%.0f %%", *g_h.entropy);          add("Entropy now", v);
        add("Repair everything", "");
        add("Blame what just broke", "");
        snprintf(v, sizeof v, "%d / %d / %d", Chaos::Changes(), Chaos::Blacklisted(), Chaos::Suspects());
        add("Changed now / banned / suspects", v);
        add("Back", "");
        break;
    default: break;
    }
    return n;
}

const char* Title(Page p) {
    switch (p) {
    case P_Zones: return "ZONES";
    case P_Zone: return ZoneLabel[g_zone];
    case P_Settings: return "SETTINGS";
    case P_Tools: return "TOOLS";
    case P_Run: return "RANDOMIZER MODE";
    case P_Survival: return "SURVIVAL";
    default: return "";
    }
}

void Close() { g_open = false; g_closing = true; }   // the pause ends once the keys are up

void Back() {
    if (g_page == P_Zone) g_page = P_Zones;
    else if (g_page == P_Survival) g_page = P_Run;
    else if (g_page == P_Main) Close();
    else g_page = P_Main;
}

// dir: -1 / +1 Left / Right, 0 Enter. The line count of the page is n (the last line is Back or Close).
void Act(int i, int dir, int n) {
    if (i == n - 1) { if (dir == 0) Back(); return; }
    switch (g_page) {
    case P_Main:
        if (dir != 0) break;
        if (i > 0 && Survival::Active()) { Message("%s", "locked during a Survival run: give up the run to change it"); break; }
        g_page = i == 0 ? P_Run : i == 1 ? P_Zones : i == 2 ? P_Settings : P_Tools;
        break;
    case P_Run:
        if (dir == 0) { g_sel[P_Survival] = 0; g_page = P_Survival; }
        break;
    case P_Survival:
        if (i == 0 && dir == 0) {
            if (Survival::Active()) { Survival::GiveUp(); Message("%s", "run given up, score saved"); }
            else {
                Survival::Start(g_daily);
                *g_h.entropy = 0.0f;
                Close();   // the run starts at once
            }
        } else if (i == 1 && !Survival::Active()) g_daily = !g_daily;
        break;
    case P_Zones: {
        if (dir == 0) { g_zone = i; g_sel[P_Zone] = 0; g_page = P_Zone; break; }
        Chaos::ZoneCfg c;
        Chaos::GetZone(i, c);
        c.on = !c.on;
        Chaos::SetZone(i, c);
        break;
    }
    case P_Zone: {
        Chaos::ZoneCfg c;
        Chaos::GetZone(g_zone, c);
        const int d = dir ? dir : 1;
        switch (i) {
        case 0: c.on = !c.on; break;
        case 1: c.weight = Clamp(c.weight + d, 0, 100); break;
        case 2: c.duration = Clamp(c.duration + 5 * d, 5, 500); break;
        case 3: c.rate = Clamp(c.rate + 10 * d, 10, 2000); break;
        case 4: c.persist = !c.persist; break;
        }
        Chaos::SetZone(g_zone, c);
        break;
    }
    case P_Settings: {
        Chaos::GeneralCfg c;
        Chaos::GetGeneral(c);
        const int d = dir ? dir : 1;
        switch (i) {
        case 0: {
            const int m = (Modes::Get() + d + Modes::ModeCount) % Modes::ModeCount;
            Modes::Set(m);
            Message("%s", Modes::Hint(m));
            break;
        }
        case 1:
            *g_h.speedMinutes = float(Clamp(int(*g_h.speedMinutes) + 5 * d, 0, 600));
            IniWrite(L"General", L"Speed", int(*g_h.speedMinutes));
            break;
        case 2: c.maxZones = Clamp(c.maxZones + d, 1, Chaos::MaxZonesLimit()); break;
        case 3: c.writesPerSecond = Clamp(c.writesPerSecond + d, 1, 50); break;
        case 4: c.raw = !c.raw; break;
        case 5: *g_h.showMeter = !*g_h.showMeter; IniWrite(L"General", L"ShowMeter", *g_h.showMeter); break;
        case 6: *g_h.showNames = !*g_h.showNames; IniWrite(L"General", L"ShowNames", *g_h.showNames); break;
        }
        if (i >= 2 && i <= 4) Chaos::SetGeneral(c);
        break;
    }
    case P_Tools:
        switch (i) {
        case 0:
            if (dir) { g_toolZone = (g_toolZone + dir + ZoneCount) % ZoneCount; break; }
            if (Chaos::ForceZone(g_toolZone, *g_h.entropy * 0.01f)) Message("%s started", ZoneLabel[g_toolZone]);
            else Message("%s is already running (or has nothing to change)", ZoneLabel[g_toolZone]);
            break;
        case 1:
            if (dir) *g_h.entropy = float(Clamp(int(*g_h.entropy + 0.5f) + 5 * dir, 0, 100));
            break;
        case 2: if (!dir) { g_h.repairAll(); Message("%s", "everything repaired"); } break;
        case 3: if (!dir) { g_h.blame(); Message("%s", "the last writes got a point, everything repaired"); } break;
        }
        break;
    default: break;
    }
}

bool CanShow() { return Mem<int>(Addr::GameState) == 9 && !Mem<uint8_t>(Addr::MenuActive); }

using namespace Gfx;

}  // namespace

void Init(const Host& h) { g_h = h; g_keys[K_Menu].vk = h.key; }

bool Open() { return g_open; }

void Tick() {
    if (g_closing) {   // keep the game paused until Enter / the menu key are released, or the game gets them
        bool any = false;
        for (int i = 0; i < K_Count; ++i) any |= Down(g_keys[i].vk);
        if (!any) { g_closing = false; Mem<uint8_t>(CodePause) = 0; }
        for (int i = 0; i < K_Count; ++i) g_keys[i].was = Down(g_keys[i].vk);
        return;
    }
    if (!FocusOk()) return;
    if (!CanShow()) {   // the game's own menu, a loading screen...: closed
        if (g_open) { g_open = false; Mem<uint8_t>(CodePause) = 0; }
        for (int i = 0; i < K_Count; ++i) g_keys[i].was = Down(g_keys[i].vk);
        return;
    }
    if (Hit(K_Menu, false)) {
        if (g_open) { Close(); return; }
        g_open = true;
        g_page = P_Main;
        Mem<uint8_t>(CodePause) = 1;
        for (int i = 0; i < K_Count; ++i) g_keys[i].was = Down(g_keys[i].vk);   // a key held now does nothing
        return;
    }
    if (!g_open) return;
    Mem<uint8_t>(CodePause) = 1;   // the game's own code may clear it
    Line lines[MaxLines];
    const int n = Build(g_page, lines);
    int& sel = g_sel[g_page];
    if (sel >= n) sel = n - 1;
    if (Hit(K_Up, true)) sel = (sel + n - 1) % n;
    if (Hit(K_Down, true)) sel = (sel + 1) % n;
    if (Hit(K_Left, true)) Act(sel, -1, n);
    if (Hit(K_Right, true)) Act(sel, +1, n);
    if (Hit(K_Enter, false)) Act(sel, 0, n);
    if (Hit(K_Back, false)) Back();
}

void Draw() {
    if (!g_open || !CanShow()) return;
    if (!Begin()) return;

    Line lines[MaxLines];
    const int n = Build(g_page, lines);
    const int sel = g_sel[g_page] < n ? g_sel[g_page] : n - 1;

    const float rowH = 15.0f, x1 = 170.0f, x2 = 470.0f, headH = 34.0f;
    const float bodyH = rowH * float(n) + 10.0f, footH = 30.0f;
    const float y1 = (448.0f - headH - bodyH - footH) * 0.5f;
    const float yBody = y1 + headH, yFoot = yBody + bodyH;

    Rect(x1, y1, x2, yBody, {150, 20, 20, 235});                  // title bar
    Rect(x1, yBody, x2, yFoot + footH, {10, 10, 12, 215});        // body
    const float ySel = yBody + 5.0f + rowH * float(sel);
    Rect(x1 + 4.0f, ySel, x2 - 4.0f, ySel + rowH, {150, 20, 20, 170});   // picked line

    Font(3, 0.9f, 1.8f, 1);
    Text(x1 + 10.0f, y1 + 4.0f, "SA.RANDOMIZER", 0xFFFFFFFFu);
    Font(2, 0.4f, 1.0f, 2);
    Text(x2 - 10.0f, y1 + 12.0f, Title(g_page), 0xFFDDDDFFu);
    Flush();

    Font(1, 0.32f, 0.85f, 1);
    for (int i = 0; i < n; ++i)
        Text(x1 + 12.0f, yBody + 5.0f + rowH * float(i) + 1.0f, lines[i].label, i == sel ? 0xFFFFFFFFu : 0xFFC8C8C8u);
    Flush();
    Font(1, 0.32f, 0.85f, 2);
    for (int i = 0; i < n; ++i)
        if (lines[i].value[0])
            Text(x2 - 12.0f, yBody + 5.0f + rowH * float(i) + 1.0f, lines[i].value, i == sel ? 0xFF80FFFFu : 0xFF9AB4C8u);
    Flush();

    char keyName[8];
    if (g_h.key >= VK_F1 && g_h.key <= VK_F24) snprintf(keyName, sizeof keyName, "F%d", g_h.key - VK_F1 + 1);
    else snprintf(keyName, sizeof keyName, "key");
    char foot[128];
    snprintf(foot, sizeof foot, "UP/DOWN pick   LEFT/RIGHT change   ENTER open   BACKSPACE back   %s close", keyName);
    Font(1, 0.24f, 0.7f, 1);
    Text(x1 + 10.0f, yFoot + 3.0f, foot, 0xFF909090u);
    if (g_msg[0] && GetTickCount() - g_msgAt < 2500) Text(x1 + 10.0f, yFoot + 15.0f, g_msg, 0xFF60E0FFu);
    Flush();
}

}  // namespace Menu
