# Changelog

## 1.0.0

First public release.

- Story saves load at the exact spot they were made, with no respawn animation scene and no jump to a prepared
  spawn point (including saves for which the game would otherwise spawn you near home, kilometres away).
- Weapons and items you carry stay on your character through a load. The game no longer removes them or
  stows them in the car trunk (no more `(-)` / `(lock)` weapons taken out of the trunk).
- Facing, health, weapon in hand, time of day, weather and your vehicle (the one you were in or had just
  left) come back as they were when you saved. They are stored in a small separate block in the save file.
- Works with manual saves, autosaves and story saves.
- Switch in the game's Settings (Display > Load Where Saved) and in `load-where-saved.ini`.
- Everything is written to `vise.log` (lines starting with `load where saved`) so problems can be traced
  from a bug report. Log detail is set with `log_events`.
