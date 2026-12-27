## Changes since 1.2.0

### Vehicles
- Fixed: you could load next to your vehicle instead of in it. This covers cars, motorcycles, watercraft, helicopters and planes.
- Fixed: a driver could be saved as a passenger. Older saves with this mistake load with you at the wheel.
- After a load the mod checks that you are in your seat and tries again if you are not.
- Aircraft saved in flight get their height and speed back with each of these tries.
- Watercraft that drift a little are no longer moved back over and over.

### Log
- `vise.log` shows which seat you were put in and whether it worked.

**Updating from 1.2.0:** close the game and replace `plugins\load-where-saved.asi`. Your ini and saves stay as they are.

Needs GTA VI build 1.0.2.1, VODKA 0.8 or newer and [VISE](https://github.com/letilav0/VISE/releases/latest) (the plugin loader) 0.9.1 or newer. New here? See the [README](https://github.com/utachiwana/gta6-load-where-saved#readme).
