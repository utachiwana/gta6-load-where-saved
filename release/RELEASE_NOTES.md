## Changes since 1.4.1

### Vehicles
- Fixed: a vehicle with a damaged engine could come back with a dead one, or on fire, although it still drove when you saved. The game tracks damage for every vehicle part. The mod saved only the average and gave it to all of them. Now each part gets its own damage back.
- A vehicle that the game puts in its place by itself now keeps its damage too.

Old saves work, but they don't say which parts were damaged. From such a save the engine and the fuel tank come back as the game makes them, usually intact. Make a new save once to have their damage kept. Dents in the bodywork are not saved.

If you'd rather get vehicles back repaired, set `restore_vehicle_damage=0` in `plugins\load-where-saved.ini`.

**Updating from 1.4.1:** close the game and replace `plugins\load-where-saved.asi`. The ini has not changed.

Needs GTA VI build 1.0.2.1, VODKA 0.8 or newer and [VISE](https://github.com/letilav0/VISE/releases/latest) (the plugin loader) 0.9 or newer. New here? See the [README](https://github.com/utachiwana/gta6-load-where-saved#readme).
