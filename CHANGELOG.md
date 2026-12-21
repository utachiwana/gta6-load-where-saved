# Changelog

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
