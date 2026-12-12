// SA.Randomizer - Survival: hold on as long as possible while the game falls apart. The rules are fixed (ruleset
// S1, the player's ini does not count) so that scores can be compared between players.
#pragma once
#include <cstdint>

namespace Survival {
void Init(const wchar_t* basePath);   // reads the scores; a run the game did not finish (crash, closed) is scored
bool Active();
void Start(bool daily);               // from the menu: everything repaired, entropy 0, rules S1
void GiveUp();
void Tick(float dt, float& entropy);  // in game, playing: the clock, the score, the end
bool Joker();                         // F10 in a run: a repair for 20 % of the points (3 per run). false: none left
void Blamed();                        // F8 in a run: 5 % of the points
const char* RulesName();              // "S1"
const char* RulesText();              // one line for the menu

struct Score { int points, seconds, year, month, day; bool daily; char end[12]; };
int  Top(Score* out, int n);          // best first

// HUD
struct View {
    bool  running;
    int   points, jokers, stage;
    float seconds, mult, stageAge;    // stageAge: since the last 5-minute stage (banner)
    bool  daily;
    // the end screen, shown for a while after a run
    bool  over, record;
    int   rank;                       // 1..10, 0 = not in the top 10
    char  end[12];
};
bool GetView(View& v);
void DismissEnd();
}
