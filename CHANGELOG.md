# Changelog

## Unreleased

### Fixed
- dying of hunger again and again: the Misc zone could write the hour of the player's last hunger check, and the
  game then counted one hour of hunger per tick. The player starved in 2 seconds, lost all health, and again after
  each respawn until the zone ended. The player's hunger is never touched now
- crash in the traffic code (0x424529, and a divide by zero at 0x424541): the Traffic zone wrote road node addresses
  kept by CCarCtrl::GenerateCarCreationCoors2. Only one of the four was protected, now all are (3 crashes in 4 runs
  before, none in 4 after)
- the mod did nothing with Silent's ASI Loader: it waited for a call that only Ultimate ASI Loader makes. It now
  starts with the game, whatever loaded it
- on a gta_sa.exe that is not 1.0 US, the mod does nothing and says so in its log

### Changed
- Survival ruleset **S3**: the same numbers as S2, without the player's hunger and the road node addresses. S2 scores stay in
  `SA.Randomizer.scores.txt` but are not shown, they cannot be compared

## v1.0.0 beta - 2026-12-13

From the test evenings on two PCs (both suspects files compared) and long runs (25 minutes at 100 % entropy):
every crash met was traced to its cause, then guarded or excluded, instead of banning addresses blindly.

### Added
- vehicle component guard: a car, bike or boat asked for the position of a component it has not (the heli sound's
  component, 0x8CBD4C, written by the Audio zone) gives its own position instead of crashing (0x7F0995)
- move anim guard: a player anim group without a walk, run or idle anim no longer crashes (0x6096A4): the
  player keeps the anim it has, and the log says which group missed it
- sound distance guard: a sound distance below 0 or not a number is 0. The game read its attenuation table
  before its start (0x4D7F55: a NaN camera once, an ambience track at -210000 m)
- the last run's log is kept as `SA.Randomizer.prev.log`: a game started again right after a crash no longer
  wipes its report
- gang size guard: a gang placed in the street has 8 peds at most. The Peds zone writes the bounds its size is
  drawn from (1 to 5), and a bigger gang ran past the game's array: a null ped joined the group (0x5F8025)
- ped type guard: a ped asked of a type the game has no case for (the population tables of the Peds zone)
  is made a civilian. Before, the game took its wander flag for the new ped: crash at 0x6129E1
- line of sight guard: a line with an end out of the world (beyond 20 km) or not a number hits nothing and is
  clear, without walking the sectors to it. Such a line froze the game when a gun was fired
  (CWeapon::FireInstantHit -> CWorld::ProcessLineOfSight)
- death cleanup guard: when the player dies, the far sectors are cleaned (CStreaming::DeleteRwObjectsAfterDeath).
  An entity freed but left in a sector list made it jump into text; such an entity is now skipped and logged
  ("death cleanup: entity ... skipped")
- how long a game held: minutes of play and minutes at 100 % entropy, logged at a crash, a freeze and a normal
  exit, written in the journal every 10 s, and shown in the "last run" line of the next start
- path search guard: a road node address with an area that does not exist (or a node past its area's count) is
  dropped at the entry of CPathFind::DoPathSearch, which then takes the closest node. The whole family of
  "garbage route" crashes stops there, whatever value wrote it
- the seed is always logged, a random one too (Seed=0 now draws a short number): put it in the ini as Seed= to
  play the same zones and values again. It is also at the top of the journal, in the CRASH line, and in the
  "last run" line of the next start
- a crash now logs the bad address, the registers and the game code on the stack, to find what broke
- **names**: every variable a zone writes has its name now (from gta-reversed, MIT), in the suspects file and in
  the F8 log
- the zones are sorted by those names: a third of the variables were in the wrong zone (the pad state in
  Weapons, which broke the controls; the stats in Collision; the model ids in Misc). Input, timer, pools,
  streaming, model ids, saves, menus, cutscenes and cheats are never touched, nor any integer named as a count,
  an index, an id or a slot
- new values: the LOD and fade distances of peds, vehicles and components (Lod), the field of view (Camera,
  15 to 150 degrees), the differential and suspension constants (Vehicles), the waves of the sea (Weather), the
  colour offsets of the post effects, the shadows of the time cycle and the car colour table (Visual), the
  bullet spread table (Weapons), the fire sound pitch (Audio)
- **built-in blacklist**: the 84 values banned on both test PCs on their own are banned out of the box, so a new
  player does not have to crash on them first
- **parole** against false positives: a crash gives a point to the 16 writes before it, and only one of them did
  it, so most bans are innocent (on one PC, 46 of the 86 Traffic values were banned). A value banned on the bare
  minimum (2 points) is now tried again once in a while; if the game survives it, it gets a point back and is
  free again. A guilty one crashes once more and is banned for good

### Changed
- 21 more keys banned out of the box: those with 4 points or more after the long runs (one PC, once the crashes
  met were guarded). A suspects file of an older version gets them too, once (`#defaults 2`)
- code cleanup: unused addresses and functions removed, the v1 blacklist conversion removed, the ini and player
  helpers shared in common.h, crash stacks name their module like freeze stacks, player and camera repairs
  have their own log caps
- the Lod and Weather zones no longer keep their changes by default (Persist=0): kept LOD changes left the map
  broken for good, kept weather changes stayed for the whole session. S2 does the same
- CWeather::Earthquake is never written: the camera shook as in an explosion, and the game never set it back
- Survival ruleset **S2**: same rules as S1, but the zones hold other values now, so S1 scores are not
  comparable and are left out of the top 5 (they stay in the file). The daily challenge seed changed too

### Removed
- `Sync=1` (the same zones on two PCs from the clock): the two games drifted apart as soon as their blacklists
  differed, and peds, cars and the map around each player never matched

### Fixed
- divide-by-zero crash (0x5DF465, the gun flash time zeroed by the Peds zone): the 9 globals the game divides
  integers by (found by scanning every division of the exe) can take any value but 0
- a fault while the game is being closed (CGame::Shutdown on the stack) is no longer a crash: after 25 minutes
  of play, quitting met a ghost entity and the run's last writes were blamed for it
- a ghost skipped by the death cleanup is logged once, with its pool, slot, model and type, to find what
  still leaves them
- crash drawing the shadows (0x70AA31): the Visual zone wrote the number of shadows stored this frame, and
  the game drew stored shadows that were never set. The shadow arrays and their counts are excluded
- crash when dying (0x49646550, often): the Collision zone moved the bounding boxes of collision models, and
  CEntity::Remove finds from that box the sectors a building or dummy is in. Changed while it was in the world,
  it was taken out of the wrong sectors and left as a ghost in its own once freed, until the death cleanup
  walked them. The X and Y of the box are no longer written (the heights and the bounding sphere still are);
  the death cleanup guard now covers the 6 sector walks, not 1
- endless fall: with no ground found around, the player was put back at the last place seen in the world, a
  point of the fall itself under the sea, and fell again forever. That place is no longer taken under the sea;
  with no ground around, the collision is loaded there (CStreaming::LoadSceneCollision) and the ground searched
  again, else the last ground the player stood on is used
- CPedToPlayerConversations' scan index (0x969A3C) excluded: below 0 it read before the ped pool, a fault every
  frame (0x43B202)
- a fault another handler catches (the game goes on) is no longer a crash: noted once, "# survived" in the
  journal, the run can end cleanly and the same place faulting again is left alone
- crash in the breakable plugin destructor (0x59CDA9, twice) and when a glass broke (0x59D80F): the Misc zone
  wrote g_BreakablePlugin (0xBB4238), the offset of the breakable data in every geometry (0x74; 0xD3 and 0x874
  in the crash registers). Every geometry then read a vertex as its breakable data. The 32 RenderWare plugin
  offsets the game keeps in globals are excluded
- model info flags: the second byte (special type, vehicle mod slot, clump ownership) is left alone; in the
  first one, "owns its collision model", LOD and pre-rendered keep their state, the drawing flags still change
- the collision spheres, boxes and vertices of the Collision zone were forgotten right after each write
  (their check compared the wrong pointer): they were never undone. Fixed
- white screen for good, F8 doing nothing: the camera matrix was restored, but a NaN in the follow camera's own
  state (angles, speeds, distance, source...) made it NaN again the next frame, even with every write undone.
  The camera repair now sets every value of the camera that is not finite to 0, re-initialises the 3 cams
  (CCam::Init) with a sane FOV, and logs where the NaNs were
- crash in CSprite2d::SetRenderState (0x727B45) while the HUD printed text: the font sprite index was garbage.
  The Hud zone wrote into message texts (big messages, help messages): a byte changed there can take a text's
  end away, and the print runs past the font buffer into the font states. Text arrays are left alone now
  (zonemap excludes GxtChar and char arrays: 22 values)
- crash with a jump into text (0x49646550) when the player died, in CStreaming::DeleteRwObjectsAfterDeath: an
  entity freed but still in a sector list (the same address as an earlier crash). Not proven, but the
  Collision zone wrote the count of entities a ped, car or object touched, which bounds a loop over a 6-slot
  array, and its surface type. Those and the pointers around them are left alone now (the speeds, impulses,
  damage intensity and attach offsets still change), and objects stop at 0x17C, before their subclass pointers
- crash in CProjectileInfo::Update (0x738B64): a Weapons write set a projectile slot active with no projectile
  (a banned value on parole). The arrays of live game objects are never written now: projectiles, shots, ped
  groups, gangs (their weapon types)
- crash in CPathFind::DoPathSearch (0x451719): the Traffic zone wrote 0x9690F8, a road node address kept by
  CCarCtrl::GenerateCarCreationCoors2 (no name in gta-reversed, so the name filter missed it). New cars got a
  route in an area that does not exist. It is never written now
- white screen that came back every frame, then a crash in the ambience audio (0x4D7F55, it read the NaN
  camera): the camera was restored each frame but the value that broke it stayed. A camera or player repair
  needed 3 times within 2 s now blames and undoes the writes made before the first one, as for the throws
- crash in CCarCtrl::PickNextNodeRandomly (0x42E09C): the Traffic zone wrote the autopilot of the cars,
  route node and link numbers included, and the game read the road nodes of an area that does not exist. The
  route, lanes, driving style, car mission, temp action, path nodes and pointers are left alone; speeds,
  times, follow distance and destination still change
- a game closed normally still gave a point to its last 16 writes (and counted as a crash) when no banned value
  was on parole: innocent values crept towards the ban each time. And a run killed without a CRASH line was
  not blamed when a parole had succeeded
- crash with a jump into text (0x49646550) after a long Deform zone: a model streamed out and in again could get
  its old geometry address back with its vertices elsewhere, and the kept vertex changes were written into
  memory that now held something else. A deformed vertex is tied to its vertex array now, and stale ones are
  swept before every undo
- a freeze with nothing logged: the watchdog skipped it because Windows had put its "not responding" ghost window
  in front of the game. A hung game window counts as a freeze now
- link, list, node and upgrade numbers are never written (the road node links of PathFind, the linked
  upgrades of the vehicle models, the nearby occluder list): wrong ones can send the game in circles
- crash in the vehicle seat loop (0x6E2BEE): the Vehicles zone changed a vehicle's max passengers, and the
  game read past its seats. Peds, vehicles, cars and objects were then gone through field by field (layouts
  from gta-reversed, checked against known offsets): their counts, indexes, ids, types and states (anim group,
  ped type, ped state, weapon types and states, fighting style, upgrades, passengers, vehicle type, damage
  status, door axes, panel frames, wheel states, object type, garage door index...) are left alone. Health,
  speeds, angles, dirt, engine status and the rest still change
- falling forever through the void (the collision around gone, or not loaded at a spawn): when the player falls
  fast below the sea with no ground at all under, the nearest ground is searched in rings around (8 to 256 m,
  roofs count), then around the last place the player stood on, and the player is put there. Thrown out of
  the map goes to the nearest ground too, not back over the void
- no more cars (or peds) spawning after a Traffic or Peds zone: it changed one of the game's counters (cars
  of each kind, peds of each kind...). A counter never matches what it counts again, and undoing it puts a
  stale number back. The 39 counters of the game (integers it counts up and down) are never written now
- crash when an object is removed (`CBaseModelInfo::RemoveRef`, 0x4C4BB0, Momo's PC at a Survival start): the
  Physics zone changed the object's reference model number and remap txd. Those fields, the ped's model id,
  active weapon slot and weapon types are now left alone
- crash in the sound bank code (0x4E0239): the Vehicles and Peds zones changed the bank and slot numbers of
  their audio entities. The audio entities of peds and vehicles are left out
- F8 writes the blamed values to the log, and the journal can be read while the game runs
- white screen with the player thrown out of the map in a loop, that F8 could not repair: everything was
  undone already, but the player's rotation (or the camera's) had become NaN while the values were wrong, and
  undoing them does not bring that back. The player's rotation, heading and forces, and the camera, are now
  checked every frame and rebuilt when not finite. F8 with nothing left to undo repairs the player and restores
  the camera instead of doing nothing
- recurring crashes (`CBaseModelInfo::RemoveRef`, 0x4C4BB0): the Visual zone changed the ref count, txd, 2dfx
  and object info numbers of the model infos. Only their alpha and flags change now
- the Weapons zone no longer changes the numbers of a weapon that index something (fire type, model ids, slot,
  anim group, skill, combos): a wrong one was always a crash, never a glitch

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
