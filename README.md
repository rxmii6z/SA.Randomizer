# SA.Randomizer

ASI plugin for **GTA San Andreas 1.0 US** that slowly breaks the game: its memory goes bad, one zone at a time.

There are no hand-made glitches in it. The mod writes random values into the game's own memory, aimed at one part
of the game at a time: the camera, physics, collisions, traffic, peds, vehicles, audio, the HUD, the weather, the
map around you... What you get is never the same twice: cars that weigh nothing, roads that turn into waves,
pedestrians with broken brains, a camera that forgets how to follow you, a sky the wrong colour. Everything is
journaled and put back when a zone ends.

The longer you play, the higher the **entropy**: more zones at once, harder and longer.

> **It will crash.** Writing random values into a running game crashes it sometimes, by design. The mod learns from
> every crash (see [Blacklist](#blacklist)) and the save is never corrupted, but keep a backup of your saves anyway.

## SA.Randomizer and Rainbomizer

This mod was inspired by **[Rainbomizer](https://github.com/Parik27/SA.Rainbomizer)**, and it does not try to replace it. They are two different things:

- **Rainbomizer** shuffles the game's content: cars, peds, weapons, missions, colours, voices, radio... Each change
  is chosen by hand to stay fun and playable. The game stays itself, its content just comes out in a random order.
- **SA.Randomizer** is a "real" randomizer: nothing is chosen. It writes random values straight into the game's
  memory and lets the engine deal with them. Nobody knows what a value will do before it is written, not even the
  mod. The result is stranger, never the same twice, and sometimes it crashes.

Rainbomizer is a great mod, made with a lot of care: if you want a randomized game you can play from start to
finish, play Rainbomizer. If you want to watch San Andreas fall apart, play this one.

## Features

**Zones**
- 15 zones of the game's memory, each one on/off with its own weight, length and write rate in the ini:
  Camera, Physics, Collision, Vehicles, Traffic, Peds, Audio, Lod, Weather, Hud, Missions (off by default),
  Weapons, Visual, Misc and Deform
- the game's globals (about 5 000 values) were sorted into zones by the code that uses them (`tools/zonemap.py`)
- plus the game's objects: every ped, car and object in the world (speeds, mass, AI, autopilot...), the handling
  of every vehicle, weapon stats, model infos, the collision models, the road network
- **Deform**: the buildings, roads and ground within 70 m of you are bent, drawn mesh and collision both

**Entropy**
- rises from 0 to 100 % over `Speed` minutes of play: how many zones run at once, how hard and how long
- on-screen meter with the active zones, the number of values changed and the blacklist size
- `Seed`: the same number gives the same sequence of zones and values

**Safety**
- every change is journaled: **F10** puts everything back, a zone that ends is repaired (unless `Persist=1`,
  for all zones or per zone: keep the bent map and broken cars, repair the camera)
- nothing runs in cutscenes, menus or loading screens; everything is undone when a cutscene starts
- the save never sees a change: the original values are put back for the time of the save
- your own ped and vehicle are left alone (`Playable=1`); speeds are capped and a player thrown out of the map
  is put back
- guards against the game's own endless loops on broken values (gear box, traffic steering)
- the game's critical state (streaming, scripts, pools, timers, input, menus) is never touched

**Blacklist**
- every write made just before a crash or a freeze gets a point; a value is banned at 2 points and every 20 writes
  it survives take a point back, so one unlucky crash does not ban an innocent value
- **F8** when something is broken without crashing (black screen, unplayable camera): the last writes get a point
  and everything is put back
- a freeze watchdog notices when the game loop stops for 3 seconds

**Coop** (`Sync=1`, for SA:COOP or any two-player setup)
- both players get the same zones at the same moment with no network traffic: everything is decided by the
  Windows clock and a shared seed
- objects that only exist on one side (peds, cars, the map around each player) still differ

Every option is explained in [SA.Randomizer.ini](SA.Randomizer.ini). Changes per version:
[CHANGELOG.md](CHANGELOG.md).

## Keys

| Key | Action |
|---|---|
| F12 | corrupt a zone now |
| F11 | pause / resume |
| F10 | put everything back and reset the entropy to 0 |
| F8 | "this is broken": the last writes get a point and everything is put back |

All four can be changed in the ini (`KeyForce`, `KeyPause`, `KeyReset`, `KeyBlame`, Windows virtual-key codes).

## Requirements

- GTA San Andreas **1.0 US** exe: the memory addresses are for that version only
- [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)

## Install

1. Extract the zip next to `gta_sa.exe` or in its `scripts\` folder: `SA.Randomizer.asi` and `SA.Randomizer.ini`.
2. Start the game and load a save. The meter shows up at the bottom right.

To remove it, delete `SA.Randomizer.asi`. Your saves are untouched.

### Files the mod writes next to itself

| File | What it is |
|---|---|
| `SA.Randomizer.log` | what the mod did this run (zones, crashes, blacklist) |
| `SA.Randomizer.journal.log` | every write of this run, read at the next start to learn from a crash |
| `SA.Randomizer.suspects.txt` | the blacklist: suspects and banned values. Delete it to start over |

## Coop with SA:COOP

Set `Sync=1` on both PCs, with the same `Seed`, the same `Speed` and the same zone sections. Both clocks must be
right (Windows syncs them on its own). Entropy then follows the clock instead of your play time: 0 to 100 % in
`Speed` minutes, then it starts again. F12 stays local.

## Building

Visual Studio 2022 (C++20) and CMake, 32-bit:

```
cmake -S . -B build -A Win32
cmake --build build --config Release
```

The output is `build/Release/SA.Randomizer.asi`.

`src/zones.inc` (the game's globals sorted by zone) is generated by `tools/zonescan.py` then `tools/zonemap.py` from
a clean 1.0 US exe; they need Python with capstone and a small disassembler helper (`disasm.py`, found through the
`SA_TOOLS` environment variable) that is not part of this repository. The generated file is committed, so building
the mod does not need them. [docs/zones-report.md](docs/zones-report.md) shows what is in each zone.

## Licence

[GPL-3.0](LICENSE). No code from other mods is included.
