## Changes since 1.4.0

### Vehicles
- Fixed: a vehicle that was fine when you saved could be on fire, broken or out of fuel right after a load. The mod now clears the place before it puts the vehicle there, keeps it from taking damage until it stands, and then sets its condition and fuel from the save.

Your existing saves work, you don't need to make a new one.

**Updating from 1.4.0:** close the game and replace `plugins\load-where-saved.asi`. The ini has not changed.

Needs GTA VI build 1.0.2.1, VODKA 0.8 or newer and [VISE](https://github.com/letilav0/VISE/releases/latest) (the plugin loader) 0.9 or newer. New here? See the [README](https://github.com/utachiwana/gta6-load-where-saved#readme).
