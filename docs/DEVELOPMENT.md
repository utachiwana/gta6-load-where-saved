# Development notes

How the plugin is built, how it works and how to read its log. For using the mod see the [README](../README.md).

## Project

**Repository**

| Path | What is there |
| --- | --- |
| `src/plugin.cpp` | The whole plugin. |
| `build.sh` | Builds `dist/load-where-saved.asi` (locally or with `--docker`). |
| `docker/Dockerfile` | The build image. |
| `release/` | The default `ini`, `INSTALL.txt` for the ZIP, release notes, `pack.sh`. |
| `assets/` | Pictures of the READMEs, one set per language. |
| `dist/` | Build output, not in git. |

**Game build.** The mod is tied to build **1.0.2.1**: every hook is at a fixed offset (RVA) and names the first bytes it expects there. On another build the bytes differ, VISE refuses the hook and the mod switches that part (or itself) off. Porting means finding the new offsets and bytes (the constants at the top of `plugin.cpp`).

**Version.** Change it in `kModVersion` in `src/plugin.cpp` (and the comment on its first line), then in `release/INSTALL.txt`, `release/RELEASE_NOTES.md`, `CHANGELOG.md`, `README.ru.md`, `README.md` (badge, table, file names, log lines) and `.github/ISSUE_TEMPLATE/bug_report.md`.

**Release ZIP and SHA256**

```sh
VISE_SRC=../VISE ./build.sh --docker   # or without --docker
sh release/pack.sh
```

This writes `dist/load-where-saved-v<version>.zip` (`plugins/` with the `.asi` and `.ini`, plus `INSTALL.txt`) and `dist/SHA256SUMS.txt`, and copies the `ini` and the release notes to `dist/`.

## How a load goes

Everything below was found by reading the game's own story scripts and by logging what the game calls while a
save loads (build 1.0.2.1). The game's memory is not edited.

1. The game asks the save system for the respawn coordinates: the real position where you saved.
2. It asks for a prepared spawn point near there, or near your home.
3. The story "stash" step walks through the characters' weapon slots and takes away what they carry.

## What the mod changes

| Step | Mod's answer |
| --- | --- |
| Respawn coordinates | Passed through unchanged. The mod only notes the position and marks "a load has started". |
| "Prepared spawn point for the player?" | **"None."** The game then keeps you at the saved position and plays no animation scene. Only the first such question after a load starts, for the player's own character, is answered this way. |
| Stash scans of weapon slots | **"Empty"** while the loading screen is up, only for the characters' own inventories and only for the four slots the stash uses. The stash finds nothing to take, so the items stay exactly as they were saved. Outside a load the answers are real. |
| Item removal calls | Skipped during the same load window (a safety net for the previous point). |
| The vehicle script's "a save was loaded" callback | Told that this is a **restart from a checkpoint**, not a story save. Every save already holds the place and state of your vehicles, but the script uses them only for checkpoints. After a story save it repairs your own vehicles, parks them at home (or near you) and drops the others. No other script gets the changed answer. With `keep_stolen_vehicles=0` the script is first told "story save" (it forgets the others) and then "checkpoint"; with `keep_personal_vehicles=0` it is left alone and the mod makes the stolen vehicle itself. |

## The extra state in your save

When you save, the mod records: position, facing, health, boosts, focus meter, armour, weapon in hand, waypoint, time, weather and the nearby vehicle (which one, position, movement, condition, whether you were in it). This goes into a **separate named block** of the save file (VISE save data). The game does not read blocks it does not know and keeps them untouched, so saves are fully compatible with and without the mod.

- **Manual saves:** recorded the moment the pause menu opens (Esc or controller Start), because the world is frozen while the game saves.
- **Autosaves / story saves:** VISE (through ViceHook) holds the save request for a moment, the mod records the state, then the save continues. Without that hook the mod records the state every 2 seconds instead.

## Repaired vehicles (`restore_vehicle_damage=0`)

The damage is part of what the game keeps for its vehicles, so it cannot be left out of the restore. The mod
hooks `DECOR_SET_INT` (only with this switch off): the vehicle script stamps its own id on every vehicle it
creates, and the mod repairs each one the first time after a load. A vehicle the player is getting into at that
moment is one just taken, and is left as it is.

## After the loading screen

When the loading screen is gone and the world is up, the mod checks the saved block and, only if it belongs to this load, restores facing, boosts, health, armour, weapon in hand, waypoint, time of day and weather (each as far as its switch is on), and then the vehicle you were in or had just left:

- waits for the game to bring that very vehicle back and, if you were in it, sits you in it. An aircraft saved in flight is held in the air until then and flies on at its saved speed;
- or, if the game does not keep that vehicle, creates one of the same model there.

The boosts are switched on with the game's own calls and end as usual: hunger, tiredness, death or arrest.

The block is ignored if: exact load is off, the load was not placed by the mod (mission checkpoint, home bed), the block's position is more than 15 m from the game's save position, it is for the other character, a mission is running, or its checksum is wrong.

**Safety net:** if the game still put you more than 5 m away from the saved position (it sometimes tries its home spawn first), the mod moves you back to the exact saved spot and logs it.

## Reading vise.log

All lines start with `load where saved`.

| Line | Meaning |
| --- | --- |
| `load where saved 1.1.0: ready (...)` | The plugin loaded. `hooks: spawn ok, inventory ok, vehicles ok, boosts ok` means all game functions were found. |
| `switched off in the ini: ...` | The switches you set to `0`, or `nothing`. |
| `no hook on ...: the function starts with other bytes` | Not game build 1.0.2.1. The mod stays off. |
| `save loaded (generation N): it carries the mod's state` | The loaded save has the mod's block. |
| `ev ... respawn-coords (x, y, z)` | The game asked for the save position (event log, `log_events` 1). |
| `ev ... spawn-query ... -> BLOCKED` | The prepared-spawn question was answered "none" (what we want). Other results say why not: `window closed`, `other ped`, ... |
| `ev ... slot-count inv=0xC0000002 slot=0x7A78C04D real=13 hidden=1` | The stash scan of 13 items in a weapon slot of Lucia (`0xC0000002`; Jason is `0xC0000003`) was answered "empty". |
| `carried items left alone on load (N slot scan(s) hidden ...)` | Summary of the above. |
| `restored the saved state (health ..., boosts ..., weapon 0x..., time ...)` | What the save holds; parts switched off in the ini are skipped. `boosts` is a sum: 1 health, 2 stamina, 4 focus. |
| `saved vehicle id 0x... (your own / not your own), player in it / near it` | The vehicle the save remembers. |
| `ev ... save callbacks, load kind 4: vehicles AS SAVED` | The vehicle script was told to put the vehicles back as saved. `AS SAVED, stolen ones dropped` with `keep_stolen_vehicles=0`, `as the game does` with `keep_personal_vehicles=0`. |
| `vehicle 0x... is back, N m from its saved place` | The game brought back the vehicle you were in or had just left. |
| `vehicle 0x... repaired (restore_vehicle_damage=0)` | The game brought that vehicle back and the mod repaired it. |
| `made a new vehicle in place of the saved one` | The game did not keep that vehicle; the mod created one. |
| `the game did not bring vehicle 0x... back` | Expected for a stolen vehicle with `keep_stolen_vehicles=0`; otherwise worth reporting. |
| `player was at (...), N m from the saved spot; moving back` | The safety net moved you. Worth reporting with the log. |
| `this load was the game's own ...` | The mod did not take part (exact load off, mission checkpoint or home bed). |
| `not placed: ...` | Same, with the numbers behind the decision. Useful in a bug report. |
| `diag respawn calls=...` | Counters of what the hooks saw during the load. |
