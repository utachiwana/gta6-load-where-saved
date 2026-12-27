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

When you save, the mod records: position, facing, health, boosts, focus meter, armour, weapon in hand, waypoint, time, weather and the nearby vehicle (which one, position, movement, condition, whether you were in it). This goes into a **separate named block** of the save file (VISE save data). Two more blocks go next to it (`load-where-saved-vehicles`: every vehicle the game keeps around you, the nearby one included, by its id, with place and condition; `load-where-saved-outfit`: the items of your outfit collection). They carry the main block's crc and are used only when it matches. After a load the vehicles are looked for by id for 20 s and moved to the saved place if they stand more than 1 m away from it or face another way (not farther than 400 m from you, the ground there may not be loaded; at most 4 times; never one that somebody drives). A save made during those 20 s keeps the loaded record of every vehicle that is not in its place yet; the outfit is put on 2 s after the load through VISE's outfit collection natives, checked 3 s later and put on once more if the game changed it. The game does not read blocks it does not know and keeps them untouched, so saves are fully compatible with and without the mod.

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

## Doors (`unlock_exit_doors=1`)

After a load placed by the mod the exit of a shop can be locked with the player inside. This part does not need the
mod's block in the save. While the player is in an interior and no mission is running, the mod looks at the doors within
25 m once a second (a full search every 5 s, or when the player has moved):

- a door belongs to the interior if `GET_INTERIOR_AT_COORDS` gives it on at least one side. The other side tells where
  it leads: the street, another interior or the same one. Only locked doors of the best kind found are touched, so
  staff rooms stay closed when there is a real exit;
- the lock is taken off with `_REQUEST_SET_DOOR_FLAGS(door, false, 0x01000001, 0, 0)`, as the game's scripts do it, and
  after 2 s without success with `(door, true, 1, 0, 0)`;
- when the player has been outdoors for 3 checks, the requests are taken back. A lock that only the second request
  could open is put back. After another load, a death or a mission start the requests are only taken back.

`_GET_DOOR_FROM_ENTITY` crashes the game on an object without a door key, so the key is checked first with two engine
functions (`0x0133BBD0`, `0x052CAC70`). Their first bytes are compared at start; if they differ, this part is off.

## Reading vise.log

All lines start with `load where saved`.

| Line | Meaning |
| --- | --- |
| `load where saved 1.2.1: ready (...)` | The plugin loaded. `hooks: spawn ok, inventory ok, vehicles ok, boosts ok` means all game functions were found. |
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
| `player in vehicle 0x..., seat S (saved N, attempt K)` | Checked twice after the load: the player is in the seat (-1 is the driver). |
| `player not in vehicle 0x... yet, attempt K (seat S)` | The game did not take the last attempt; the mod asks again, up to 8 times. |
| `player did not get into vehicle 0x...` | None of the attempts worked. Worth reporting. |
| `vehicle 0x... repaired (restore_vehicle_damage=0)` | The game brought that vehicle back and the mod repaired it. |
| `vehicle 0x... was N m from its saved place; moved back` | The game had put a kept vehicle elsewhere. |
| `vehicle 0x... does not stay in its saved place; left where it is` | It was moved 4 times in vain. Worth reporting. |
| `N of M saved vehicle(s) moved back to their place (...)` | Summary, 20 s after the load. |
| `saved N vehicle(s) and M outfit item(s)` | What went into the two extra blocks of a save. |
| `outfit is as saved` | The clothes were checked after the load. |
| `doors: interior N, A door(s) near, B exit(s) (to the street), C locked` | Doors around the player after a load indoors; written when the numbers change. |
| `doors: 0x... unlocked` | That door was locked and is open now. `(strong request)`: the first request did not help. `stays locked`: neither did; worth reporting. |
| `doors: done (...)` | The mod no longer looks after the doors. |
| `made a new vehicle in place of the saved one` | The game did not keep that vehicle; the mod created one. |
| `the game did not bring vehicle 0x... back` | Expected for a stolen vehicle with `keep_stolen_vehicles=0`; otherwise worth reporting. |
| `player was at (...), N m from the saved spot; moving back` | The safety net moved you. Worth reporting with the log. |
| `this load was the game's own ...` | The mod did not take part (exact load off, mission checkpoint or home bed). |
| `not placed: ...` | Same, with the numbers behind the decision. Useful in a bug report. |
| `diag respawn calls=...` | Counters of what the hooks saw during the load. |
