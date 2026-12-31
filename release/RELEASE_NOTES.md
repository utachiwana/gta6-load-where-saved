## Changes since 1.3.0

### Vehicles
- Your own and stolen vehicles are saved wherever they stand, across the map included. The game could put a vehicle you had left far away next to you after a load.
- A stolen vehicle the game loses on load is made again in its place, without its paint and tuning.
- A vehicle saved with a dead engine or tank no longer catches fire because of the load. It stays as broken as it was.

### Bags
- Bags on the back and in the hands come back with everything in them, yours and your partner's.

### Weapons
- Fixed: a long gun you picked up could fall to the ground at once although you had room for it.

Each part has its own switch in `plugins\load-where-saved.ini`.

**Updating from 1.3.0:** close the game and replace `plugins\load-where-saved.asi`. An old ini keeps working, the new parts are on by default. Make a new save once. A vehicle left far away is remembered from the first time the mod sees it, so visit it once.

Needs GTA VI build 1.0.2.1, VODKA 0.8 or newer and [VISE](https://github.com/letilav0/VISE/releases/latest) (the plugin loader) 0.9 or newer. New here? See the [README](https://github.com/utachiwana/gta6-load-where-saved#readme).
