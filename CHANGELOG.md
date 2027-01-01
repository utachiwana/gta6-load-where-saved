# Changelog

## 1.4.2

Vehicles:
- Fixed: a vehicle with a lightly damaged engine could come back with a dead one, on fire. The game keeps damage for every
  part of a vehicle, and the health of its body, engine and tank are averages. The mod saved only the averages and gave
  them to every part. Now it saves the damage of each part and gives each part its own back.
- Damage also comes back on a vehicle that the game has put in its place by itself.

Saves:
- A save made with 1.4.1 or older has only the averages. From such a save the engine and the tank stay as the game makes
  them, usually sound. Make a new save once to have their damage kept.

For developers:
- Two more blocks, `load-where-saved-parts` and `load-where-saved-parts2`. `vise.log` lists the damaged parts in the save and, 5 s after they were put
  back, the ones the vehicle has.

## 1.4.1

Vehicles:
- A sound vehicle could be on fire or broken right after a load. The mod put it back in its place without looking at what
  was there, and a hit in the next moments stayed. Now the place is cleared first, the vehicle takes no damage until it
  stands, and its condition and fuel are put back once, after that.

For developers:
- `vise.log` says what state a vehicle was in when it stood: `vehicle 0x... stands after N s: ...`.

## 1.4.0

Vehicles:
- Your own and stolen vehicles are saved wherever they stand, across the map included. Before, the mod knew only those
  within 500 m of you, and the game could put a vehicle left farther away next to you after a load.
- A stolen vehicle the game loses on load is made again in its place, without its paint and tuning.
- A vehicle saved with a dead engine or tank no longer catches fire because of the load. It is as broken as it was, and new
  damage can set it on fire as usual.

Bags:
- Bags on the back and in the hands come back with everything in them, yours and your partner's. The original game puts
  them into a vehicle nearby or, without one, deletes them. New switch `keep_bags`.

Weapons:
- Fixed: a long gun you picked up could fall to the ground at once although both places for long guns were free. The mod
  kept every weapon recorded as carried through a load, including ones that no longer hung on the character, and those
  took the places. Now only the long guns that are on the character are kept; the game puts the others away itself.

Saves:
- Make a new save once to get the new parts. A vehicle left far away is remembered from the first time the mod sees it, so
  visit it once.
- A save made with 1.3.0 or older does not say which long guns are on you. On its first load only the one in your hands
  stays, the others go where the original game puts them.

For developers:
- Two more blocks, `load-where-saved-bags` and `load-where-saved-longguns`. The vehicle block holds up to 56 vehicles (32
  before); 1.3.0 and older ignore one with more than 32.
- New hooks: `CREATE_OBJECT_NO_OFFSET`, `_INVENTORY_GET_INVENTORY_ITEM_CHILD`, `_INVENTORY_GET_CHILDREN_IN_SLOT_ITEM`.

## 1.3.0

Partner:
- The other main character goes along with you again if they did when you saved, next to you or in their seat of the
  same vehicle. The original game leaves them behind on every load. New switch `keep_partner`.
- If they were driving, they are back at the wheel. A passenger whose driver is not back takes the wheel.
- Their health, armour, boosts and clothes are kept. New switch `restore_partner_state`.

Details:
- The convertible roof, the lights and open doors of the vehicle you saved in or next to. New switch
  `restore_vehicle_details`.
- The rounds loaded in the weapon in your hands. New switch `restore_ammo_in_clip`.
- The direction of the camera. New switch `restore_camera`.

After a load:
- The screen stays black until everything is in its place, 10 seconds at most. New switch `cover_screen`.

Fixed:
- Manual saves made with a PlayStation controller could load without anything the mod keeps: in the water next to a
  kayak, for example. The mod did not see the pause menu open. It now notices it on any device.
- Boosts could be missing after the second load without a restart of the game.

Saves:
- Make a new save once to get the new parts. Older saves load as they did. Version 1.2.1 and older ignore the mod's state
  in saves made with 1.3.0.

For developers:
- Save block version 3, and one more block, `load-where-saved-partner`.
- Three new hooks: `_REGISTER_INTERACTION_GROUP`, `_ADD_INTERACTION_OPTION` and `_GRANT_INTERACTION`.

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
