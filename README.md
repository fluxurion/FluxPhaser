# FluxPhaser (C++20 / RmlUi 6)

A native C++20 desktop tool for organizing, auditing, fixing, and exporting **HeronCore** World Phasing (`phase_definitions`, `phase_area`, `terrain_swap_defaults`, `terrain_worldmap`, `conditions` SourceType 23 & 35, and `creature`/`gameobject` `PhaseId` migrations), built with **RmlUi 6 + SDL2 + OpenGL 3.3 Core + FreeType + MySQL 8.0 C API (`libmysql`)**.

## Features

- **Phases (`phase_definitions` + `conditions` SourceType 23)** — Edit `zoneId`, `entry`, space-separated `phaseId` lists, flags (`OVERWRITE_EXISTING`, `NO_MORE_PHASES`, `NEGATE_PHASE`), legacy fields, and `ElseGroup`-grouped quest/aura/level conditions with **1-Click Quest-Gate Presets** (`Quest Range`, `Quest Has Status`, `Quest Rewarded`, `Quest Not Rewarded`, `Quest Taken`, `Aura Gate`, `Level >=`).
- **Terrain Swaps (`SourceType 35`)** — Manage `terrain_swap_defaults`, `terrain_worldmap`, and `TerrainSwapMap` conditions without overlapping legacy `phase_definitions` fields.
- **`phase_area` Conflict Cleanup** — View and mark unconditional `phase_area` rows for deletion.
- **Spawns Batch Phase Migration** — Inspect `creature` & `gameobject` spawns in the zone/map, filter legacy `phaseMask > 1` or unphased spawns, set `PhaseId` in bulk, or use the **1-Click Legacy `phaseMask` -> `PhaseId` Mapper** (clearing `phaseMask = 1`).
- **Live HeronCore Audit** — Detects flag conflicts (`0x01 | 0x04`), duplicate entries, unconditioned phases, legacy terrain swaps on `phase_definitions`, missing closing quest conditions, conflicting `phase_area`, legacy `phaseMask > 1` spawns, and orphan `PhaseId`s, with quick-fix buttons.
- **SQL Update Script Export** — Generates clean, idempotent, batched HeronCore `.sql` update scripts with live syntax-highlighted preview, clipboard copy, and `.sql` file export.
- **Credential Reuse** — Automatically imports saved MySQL credentials from `%APPDATA%\FluxSAI\config.json` on first run if present.

## Build

```bat
cmake -B build -S . -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
```

## Verification Tests

```bat
build\Release\FluxPhaser.exe --self-test
build\Release\FluxPhaser.exe --smoke-test
```

## License

GPL-2.0 (compatible with HeronCore / TrinityCore).
