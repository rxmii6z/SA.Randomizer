# Changelog

## v0.1 (test version) - 2026-12-12

A test version: v1.0.0 was withdrawn to be reworked. The changes below are against v1.0.0.

### Added
- **Survival** (F6 > Randomizer Mode): hold on as long as possible under fixed rules (S1) so scores can be
  compared; points grow with the entropy and the zones running, stage bonus every 5 minutes, 3 jokers (F10),
  daily challenge, top 10 in `SA.Randomizer.scores.txt`, end screen. No pause or saving during a run
- **F6 menu** in game: every zone (on/off, weight, duration, rate, keep or repair), the main settings, and tools
  (start a given zone, set the entropy, repair, blame). The game is paused while it is open; changes are saved
  to the ini
- **Modes** (`Mode`, or the menu): time (as before), events (a crash, shots, stars, a fall, speed start the zone
  that goes with it), contamination (one entropy per area of the map), roulette (pick one of three zones with
  1 / 2 / 3), sandbox (zones only from the menu)
- **glitch styles**: each zone run has one (drift, extreme, zeroed, inverted, swapped, bit flips), shown on its card
- **HUD**: a thin entropy bar under the radar, and a card on the right for each zone that runs (its colour, its
  writes, the time left); it slides in when the zone starts and fades out with "repaired" or "kept"

### Removed
- the Learning mode: the blacklist fills up while you play, through crashes, freezes and F8

### Changed
- a zone run no longer writes the same address again and again (Traffic made 104 writes on 17 values): an address
  this run already wrote is skipped 9 times out of 10, one written by any run in the last 300 writes 6 times out of 10
- the random seeds go through a hash before the generator: close seeds no longer give related streams
- the menu key is F6 (`KeyMenu`)
- the text meter at the bottom right is gone: the counters (changed, banned, suspects) are in the menu, Tools page
- the Collision zone now mostly changes the collision of what is around the player (85 %), instead of a model
  anywhere on the map
- the game's cheat flags are never touched: a set flag only turned on a ready-made cheat (flying cars...)

### Fixed
- a crash in the LOD zone: the number of entities to draw this frame could be changed (the render loop then read
  past its list). Those counts are never touched now
- the Weather zone could make the whole picture shake for good: the game's timer (cycles per millisecond, time
  base) had been sorted with the weather and was changed. The timer is now never touched
- a player thrown out of the map again and again (3 times in 2 s) was put back forever: the writes made before the
  first throw now get a point and everything is undone

## v1.0.0 (withdrawn)

First public release.

- 15 zones of the game's memory (Camera, Physics, Collision, Vehicles, Traffic, Peds, Audio, Lod, Weather, Hud,
  Missions, Weapons, Visual, Misc, Deform), each with its weight, length and write rate in the ini: the game's
  globals sorted by the code that uses them, plus the peds, cars and objects of the world, handling, weapon stats,
  model infos, collision models and the road network
- **Deform** zone: the drawn mesh and the collision of the map within 70 m of the player are bent
- entropy rising with play time, on-screen meter, `Seed` for a repeatable run
- undo journal: F10 puts everything back, zones are repaired when they end, the save never sees a change, nothing
  runs in cutscenes, menus or loading screens
- blacklist with points: writes made before a crash or a freeze get a point, banned at `BanPoints`, survived writes
  take points back; F8 to blame what is broken without crashing
- freeze watchdog, gear box and traffic steering loop guards, speed caps, player put back when thrown out of the map
- **Learning mode**: fills the blacklist on its own (batches split until the culprit is found, automatic restart
  and save loading, faster game, player teleported around the map, several passes)
- **Sync** mode for coop (SA:COOP): the same zones at the same moment on both PCs, from the clock and a shared seed
- `Persist` per zone: keep the Deform, Vehicles and Collision damage, repair the Camera, Visual and Hud

### Fixed before release
- the freeze watchdog took the game being in the background (alt-tab) for a freeze
- a Learning batch could be lost when no zone slot was free
- the automatic restart failed when the game folder's path has a `'` in it
