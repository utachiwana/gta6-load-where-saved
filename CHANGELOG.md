# Changelog

## 1.2.1

Vehicles:
- Fixed: you could load next to your vehicle instead of in it. This covers cars, motorcycles, watercraft, helicopters
  and planes.
- Fixed: a driver could be saved as a passenger. Older saves with this mistake load with you at the wheel.
- After a load the mod checks that you are in your seat and tries again if you are not.
- Aircraft saved in flight get their height and speed back with each of these tries.
- Watercraft that drift a little are no longer moved back over and over.

Log:
- `vise.log` shows which seat you were put in and whether it worked.

## 1.2.0

Outfit:
- Clothes, masks, glasses, caps and the rest of what you wear are kept. The original game resets them on every load.
  New switch `restore_outfit`.

Vehicles:
- Every vehicle the game keeps that is around you when you save (not only the last one) is put back exactly where
  it stood, facing the same way and in the condition it was in. The original game parks them around you or at home.
- This includes the vehicle you got out of before saving.

Saves:
- A save made in the first seconds after a load stores the current state.

Doors:
- If you saved indoors (in a shop, for example) and the way out is locked after the load, the mod opens it. This also
  helps with saves made without the mod. New switch `unlock_exit_doors`.

Performance:
- Less work per frame: empty controller slots are checked once in 3 s, and fewer events are recorded between loads.

For developers:
- Two more save blocks, `load-where-saved-vehicles` and `load-where-saved-outfit`, written with the main one and
  used only when all three belong to the same save. Saves made before 1.2.0 load as they did.
- The outfit goes through VISE's outfit collection natives; vehicles are found by the game's own vehicle id.
- Doors are unlocked with the request the game's scripts use, and only those of the interior the player is in.

## 1.1.0

Vehicles:
- Your own vehicles stay where you left them, as damaged as they were. The original game repairs them and parks
  them at home or next to you.
- Stolen and borrowed vehicles you used are kept.
- Vehicle damage has its own switch, `restore_vehicle_damage`.
- If you saved in a vehicle, a boat or an aircraft in flight included, you are back in it.

Character and world:
- Health, stamina and focus boosts are kept. The original game never writes them to a story save.
- Armour, focus meter and map waypoint are restored.

Settings:
- Every part has its own switch in `load-where-saved.ini`: `keep_personal_vehicles`, `keep_stolen_vehicles`,
  `restore_vehicle_damage`,
  `sit_in_vehicle`, `keep_carried_items`, `restore_health`, `restore_armour`, `restore_weapon_in_hand`,
  `keep_health_boost`, `keep_stamina_boost`, `keep_focus_boost`, `restore_focus_meter`, `restore_waypoint`,
  `restore_time`, `restore_weather`. All are `1` by default; `0` = the game does it as usual.
- Saves made with 1.0.0 still work.

For developers:
- Six new hooks: `_REGISTER_SAVE_DATA_STRUCT`, `_REGISTER_SAVE_DATA_CALLBACK` and the engine's save callback
  runner (vehicles), the three `_SET_PLAYER_*_BOOST_ACTIVE` natives and `_STAT_CHARACTER_CONDITION_EVENT`
  (boosts; seven functions in all). With `restore_vehicle_damage=0` also `DECOR_SET_INT`.
- Vehicles: the vehicle script's save callback gets load kind 2 (checkpoint restart) instead of 4 (story save).
  With stolen vehicles off it is called with 4 first and then with 2.
- Save block version 2; version 1 is still read.
- The version is in `kModVersion`; `release/pack.sh` makes the ZIP and `SHA256SUMS.txt`.

## 1.0.0

First public release.

- Story saves load at the exact spot they were made, with no respawn animation scene and no jump to a prepared
  spawn point (including saves for which the game would otherwise spawn you near home, kilometres away).
- Weapons and items you carry stay on your character through a load. The game no longer takes them away.
- Facing, health, weapon in hand, time of day, weather and your vehicle (the one you were in or had just
  left) come back as they were when you saved. They are stored in a small separate block in the save file.
- Works with manual saves, autosaves and story saves.
- Switch in the game's Settings (Display > Load Where Saved) and in `load-where-saved.ini`.
- Everything is written to `vise.log` (lines starting with `load where saved`) so problems can be traced
  from a bug report. Log detail is set with `log_events`.
