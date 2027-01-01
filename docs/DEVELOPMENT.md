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
| Lists of the bags a character carries | **Without bags** while the loading screen is up (`keep_bags`), see [Bags](#bags-keep_bags1). |
| Item removal calls | Skipped during the same load window (a safety net for the previous point). |
| The vehicle script's "a save was loaded" callback | Told that this is a **restart from a checkpoint**, not a story save. Every save already holds the place and state of your vehicles, but the script uses them only for checkpoints. After a story save it repairs your own vehicles, parks them at home (or near you) and drops the others. No other script gets the changed answer. With `keep_stolen_vehicles=0` the script is first told "story save" (it forgets the others) and then "checkpoint"; with `keep_personal_vehicles=0` it is left alone and the mod makes the stolen vehicle itself. |

## The extra state in your save

When you save, the mod records: position, facing, health, boosts, focus meter, armour, weapon in hand, waypoint, time, weather and the nearby vehicle (which one, position, movement, condition, whether you were in it). This goes into a **separate named block** of the save file (VISE save data). Two more blocks go next to it (`load-where-saved-vehicles`: every vehicle the game keeps, by its id, with place and condition; `load-where-saved-outfit`: the items of your outfit collection). They carry the main block's crc and are used only when it matches. After a load the vehicles are looked for by id for 30 s and moved to the saved place if they stand more than 1 m away from it or face another way (at most 4 times; never one that somebody drives). A save made during those 30 s keeps the loaded record of every vehicle that is not in its place yet; the outfit is put on 2 s after the load through VISE's outfit collection natives, checked 3 s later and put on once more if the game changed it. The game does not read blocks it does not know and keeps them untouched, so saves are fully compatible with and without the mod.

- **Manual saves:** recorded the moment the pause menu opens, because the world is frozen while the game saves. The mod asks the game's own control (`INPUT_FRONTEND_PAUSE`, any device), the keys in `pause_keys` and XInput's Start. If all three miss it, the menu gives itself away: `GET_FRAME_COUNT` stands still while the ticks go on, and the state is taken then (`state taken in the pause menu` in the log).
- **Autosaves / story saves:** VISE (through ViceHook) holds the save request for a moment, the mod records the state, then the save continues.
- **In between:** once a second, so that a save nobody announced is never far behind. Only the player, their vehicle and the partner's place are read then; parked vehicles and clothes are looked at once a minute, or after 300 m.

Version 3 of the main block adds the camera, the rounds in the clip and the roof, lights and doors of the vehicle. Blocks of version 1 and 2 are still read.

## The partner (`keep_partner=1`)

The game does not write to a save that the other story character goes along with the player. It is a mode of a script object (`gamemodes.story000`, `type_0CD268DA607DA296`), and after a load it is off. `_SET_IS_SWITCH_PARTNER_ACTIVE` alone does not start it: the follow behaviour lives in the script.

What starts it is the script's own prompt next to the partner (`func_43FF72`, then `func_37C2CF`: closer than 30 m, in sight, and no other script has a better claim on the character). The mod uses that path:

1. A fourth block, `load-where-saved-partner`, keeps whether they went along, their place or seat, health, armour, boosts and clothes. `_IS_SWITCH_PARTNER_ACTIVE` tells the first.
2. After the load, when the vehicle is back and the player is in it, the mod asks `_CAN_PERSCHAR_OWNERSHIP_BE_CLAIMED(character, 15)`, as the script does, spawns the character if needed and puts them in their seat or their place.
3. Three hooks find the prompt: `_REGISTER_INTERACTION_GROUP` (kind `0xE9046CE3` on the partner's ped), `_ADD_INTERACTION_OPTION` (kind `0xB001E5ED` in that group) and `_GRANT_INTERACTION`. The group can hold a second option of the same kind, which hands over an item; the script never grants that one.
4. At the next grant the mod reads the callback the script has registered with the option and puts it into the queue of the script's thread with the engine's own function (`0x00AEC460`). The game does the rest.

If they have not joined after 5 s (8 s when the prompt was answered), they are moved next to the player and the mod tries again, 3 times in all. After that they are left there, and the player can press the prompt.

The game moves a passenger over to the wheel when the driver's seat is empty, and ignores `SET_PED_INTO_VEHICLE` for a seat that is taken. So while a driving partner is on the way, the mod sets ped config flag 51 (no auto-shuffle) on the player. If the player is at the wheel anyway, they go back to their own seat first.

A partner who flew the aircraft does not get the controls back at once, so the player takes them and the partner gets the player's seat.

Boosts are on only for the character who is played. The mod remembers the other one's bits at a switch and switches them on when the player next switches to them.

## Vehicles far away

The vehicle script deletes a vehicle the player is more than 500 m away from and makes it again within 400 m. The mod keeps a list (`g_known`) of every vehicle that carries the script's id: where it is while it exists, where it was last seen after that. The whole list goes into the save, and a load fills it from there. An entry is dropped when the player is within 250 m of the place and the vehicle does not exist (towed, sold, taken home), and when it is a wreck.

After a load the script can put a vehicle near the player (`func_14D302`, when the place in the game's own save is zero). The mod moves it back at any distance. Beyond 400 m there is no ground yet, so the vehicle is frozen there; the script then notices that the player is far from it, notes the new place and deletes it until they come near.

A stolen vehicle from the save that is missing when the player comes near its place is made again with `VISE::_CREATE_VEHICLE`, unless the script holds it elsewhere (`0x9C2D28FB1F9C1F71`).

## Bags (`keep_bags=1`)

A bag is an item of the character's inventory (category `0x5E6761A0`, slots `0x2A0DE6F6` back and `0x42ED18B0` hand of the item `0xADD53A2D`) with its contents as children, plus an object linked to the item. `gamemodes.cs func_164672` leaves objects with an inventory item out of the carried things it saves.

The item is still there when the save has been read, but the spawn script clears it away before the loading screen ends (`shared func_832D44`, started for the "Initial" spawn with "do not put on"): the bag goes into the trunk of a vehicle nearby, and without one `func_7EFE4A` deletes it and shows the hint `0xF921580E`. Vehicles standing where they were saved make the second case common. The scripts list bags with `_INVENTORY_GET_INVENTORY_ITEM_CHILD`, so the mod answers "nothing there" for every child of `0xADD53A2D` that is a bag, only during a load and only if the save has the mod's state.

After the load the mod makes the object again, links it to the item with `_SET_ITEM_FOR_ENTITY` and puts it on with `TASK_CARRIABLE` (config `0xF381087C`). The contents are never touched.

The script makes bags with `_CREATE_KIT_OBJECT_ASYNC`, which needs a script's task token and somebody to keep the task alive. `VISE::_CREATE_OBJECT` provides both for `CREATE_OBJECT_NO_OFFSET`, whose task type is the same, so the mod hooks that native and turns its own request, and no other, into the kit one.

The block says which bags were on. A bag in the inventory that has neither an object nor a record (a save without the block, for example) is put on if the character is on foot, and stays in the inventory otherwise.

## Putting a vehicle in its place

The vehicle script clears a place before it puts a vehicle there (`gamemodes.story000 func_40E4AD`: `_CLEAR_VOLUME_AREA`, mask `0x0B5C018B`). The mod does the same with `CLEAR_AREA`, which ends in the same engine function (`0x01D17C80`), over half the length of the model. Without that the vehicle can end up inside another one.

A vehicle that has been moved or made (`land_vehicle`) is invincible until it stands: at least 1 s after the move, when the collision around it is loaded and it is slower than 0.5 m/s, or when somebody is at the wheel, after 8 s at the latest. The one the player sits in also waits until they are seated. Then, once, the mod lifts the protection, puts out a fire that was not in the save and sets the body, engine, tank, tyres, fuel and dirt (`landing_tick`). With `restore_vehicle_damage=0` it repairs the vehicle first. A save made in between takes these values from the record, not from the vehicle.

## Broken vehicles (`restore_vehicle_damage=1`)

`GET_VEHICLE_BODY_HEALTH`, `GET_VEHICLE_ENGINE_HEALTH` and `GET_VEHICLE_PETROL_TANK_HEALTH` are averages over the parts of a group (`0x7570E9F7`, `0xC647B0E0`, `0x1A5B72CC`; `0x04F7C510`). Their setters put one value into every part of the group, so writing an average back spreads the damage of one part over the engine block as well. `read_parts` walks the part list of the vehicle the way `0x000F0100` does (list from `0x04DB7B80`: count at `+0x14C`, parts of `0x20` bytes at `+0x150`, damage at `+0x10`) and keeps every damaged part, whatever its group, in the blocks `load-where-saved-parts` and `load-where-saved-parts2` (1020 cells of 8 bytes; a vehicle takes one and one more for each damaged part; the one you use goes first). `write_parts` gives them back with `_SET_VEHICLE_PART_DAMAGE` and clears the parts that are not listed. A save without the blocks leaves engine and tank as the game made them; the body gets its average.

A dead engine reads 0 both while it burns and, as far as can be told, after the fire has gone out, so putting the 0 back can light it again. For a vehicle saved with either below 0.5 and not on fire the mod calls `SET_DISABLE_VEHICLE_ENGINE_FIRES` and `SET_DISABLE_VEHICLE_PETROL_TANK_FIRES` before the damage goes on, and `STOP_ENTITY_FIRE` once after it if the vehicle burns, as the game's own scripts do. Both fires are allowed again when the engine or tank health changes (more damage or a repair). `IS_ENTITY_ON_FIRE` is saved with the vehicle (`kOnFire`, bit 1 of `VehRec::flags`); one that was on fire is left to the game.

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

The block is ignored if: exact load is off, the load was not placed by the mod (mission checkpoint, home bed), the block's position is more than 15 m from the game's save position (more in a fast vehicle: 1.5 s of its speed), it is for the other character, a mission is running, or its checksum is wrong.

**Safety net:** if the game still put you more than 5 m away from the saved position (it sometimes tries its home spawn first), the mod moves you back to the exact saved spot and logs it.

## The black screen (`cover_screen=1`)

`_INITIATE_SCREEN_FADE_OUT` takes the name of its owner, so the mod's request and the game's do not touch each other. It is made when the game itself has shown the world, not earlier: the game's load may wait for a visible screen. While it lasts, `DISABLE_CONTROL_ACTION` is called every frame. It ends when the vehicle, the partner, the clothes and the camera are done, after 10 s at the latest, and at once when an aircraft in flight has its pilot. The log says how long it took: `screen shown after N s`, with `not waiting any longer for ...` when the time ran out.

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
| `load where saved 1.4.2: ready (...)` | The plugin loaded. `hooks: spawn ok, inventory ok, vehicles ok, boosts ok, partner ok` means all game functions were found. |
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
| `vehicle 0x... was saved with engine N, tank N; kept from catching fire` | Its engine or tank was badly damaged in the save. The damage is put back, the fire is not. |
| `vehicle 0x... can catch fire again (...)` | The engine or tank has been damaged further or repaired since. |
| `vehicle 0x... stands after N s: body N, engine N, tank N, fuel N; put back as saved: ...` | Its state before the mod set the saved one (fuel -1: none to read). Much lower numbers on the left, or `on fire`, mean that it was hit after the move. |
| `vehicle 0x...: N damaged part(s) in the save: ...` | Name and damage of each. `not known` is a save of 1.4.1 or older. |
| `vehicle 0x... 5 s later: body N, engine N, tank N; N damaged part(s): ...` | What it has by then, `name damage of the most it can take`. |
| `vehicle 0x... was N m from its saved place; moved back` | The game had put a kept vehicle elsewhere. |
| `vehicle 0x... does not stay in its saved place; left where it is` | It was moved 4 times in vain. Worth reporting. |
| `N of M saved vehicle(s) moved back to their place (...)` | Summary, 30 s after the load. |
| `vehicle 0x... is at (x, y); the save does not say where it belongs` | A kept vehicle the mod has not seen before. |
| `vehicle 0x... is no longer at (x, y); forgotten`, `... is a wreck; forgotten` | The game has taken it away, or it is destroyed. Only near the player: far away the game calls sound vehicles undriveable too. |
| `vehicle 0x... put away by the game at (x, y)` | One the mod sent far away; the game makes it again when the player comes near. |
| `the game has put vehicle 0x... at (x, y); it was last at (x, y)` | It moved without the player driving it. |
| `stolen vehicle 0x... made again in its place` | The game had lost it. |
| `long guns: N kept on the characters; M other(s) ...` | The long guns that were on them in the save stay (block `load-where-saved-longguns`); the game puts the others away. |
| `bags kept from the game's clean-up on load (N scan(s))` | The game looked for bags during the load and was told there are none. |
| `bags: N saved, N in the inventory, N on them, N to put on` | What the mod found after the load. |
| `bag 0x... is back on the back / in the hand` | It worked. |
| `bag 0x... is not back: ...`, `a bag ... is not in the inventory after the load` | Worth reporting. |
| `saved N vehicle(s), M outfit item(s) and K bag(s)` | What went into the extra blocks of a save. |
| `outfit is as saved` | The clothes were checked after the load. |
| `doors: interior N, A door(s) near, B exit(s) (to the street), C locked` | Doors around the player after a load indoors; written when the numbers change. |
| `doors: 0x... unlocked` | That door was locked and is open now. `(strong request)`: the first request did not help. `stays locked`: neither did; worth reporting. |
| `doors: done (...)` | The mod no longer looks after the doors. |
| `saved ..., partner with you` | The partner's part of a save: `with you`, `with you in the vehicle`, `not with you`, or `elsewhere` (not in the world). |
| `partner goes along again (attempt K)` | They joined. |
| `partner did not join, attempt K (prompt offered N time(s), answered, seated, in sight)` | The mod tries again next to the player. |
| `partner in the vehicle, seat N` | Seated before joining. |
| `player back from the partner's seat N to seat M` | The game had moved the player over. |
| `partner stays in seat N, player in seat M` | Checked after joining. |
| `partner did not get into seat N ...` | Worth reporting. |
| `partner does not go along: ...` | Why the mod gave up. Worth reporting. |
| `partner left to the game: ...` | A mission, a death or a switch of characters came first. |
| `partner restored (...)` | Their health, boosts and number of outfit items in the save. `partner: outfit ...` lines follow. |
| `nobody at the wheel; player moved over from seat N` | The saved driver is not there. |
| `the partner has to be taken along by hand: ...` | The prompt's functions were not found. |
| `made a new vehicle in place of the saved one` | The game did not keep that vehicle; the mod created one. |
| `the game did not bring vehicle 0x... back` | Expected for a stolen vehicle with `keep_stolen_vehicles=0`; otherwise worth reporting. |
| `player was at (...), N m from the saved spot; moving back` | The safety net moved you. Worth reporting with the log. |
| `this load was the game's own ...` | The mod did not take part (exact load off, mission checkpoint or home bed). |
| `not placed: ...` | Same, with the numbers behind the decision. Useful in a bug report. |
| `diag respawn calls=...` | Counters of what the hooks saw during the load. |
