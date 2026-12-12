# Changelog

## Unreleased

### Removed
- the Learning mode: the blacklist fills up while you play, through crashes, freezes and F8

### Changed
- the Collision zone now mostly changes the collision of what is around the player (85 %), instead of a model
  anywhere on the map
- the game's cheat flags are never touched: a set flag only turned on a ready-made cheat (flying cars...)

### Fixed
- a player thrown out of the map again and again (3 times in 2 s) was put back forever: the writes made before the
  first throw now get a point and everything is undone

## v1.0.0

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
