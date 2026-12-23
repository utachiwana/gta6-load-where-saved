## GTA VI Load Where Saved 1.2.0

**Save anywhere. Load right there.** Load Where Saved makes loading in GTA VI work the way it does in other games. Same spot, same vehicle, same weapons, same boosts.

**Needs:** GTA VI build **1.0.2.1** on **VODKA**, and **[VISE](https://github.com/letilav0/VISE/releases/latest) 0.9.1 or newer**.

### What's new in 1.2.0
- **Clothes stay on.** Outfit, mask, glasses and cap are as you left them. The original game resets them on every load. Switch: `restore_outfit`.
- **Every vehicle in its place.** All vehicles the game keeps around you go back exactly where they stood, facing the same way and in the same condition, not only the last one you used.
- **No locked shops.** If you saved indoors and the way out is locked after the load, the mod opens it. Works with older saves too. Switch: `unlock_exit_doors`.
- **Saving right after a load** stores the current state.
- **Less work per frame** while you play.

Updating from an older version: replace both files, then make a new save once so it stores your clothes and all vehicles. Older saves still load. If you changed the ini, set your switches again in the new one.

Full list: [CHANGELOG](https://github.com/utachiwana/gta6-load-where-saved/blob/main/CHANGELOG.md).

### What it does
- You load where and how you saved, from a manual save, an autosave or a story save.
- Weapons, items and clothes stay on you.
- Health, armour, boosts, the weapon in your hands, the map waypoint, time of day and weather are as you left them.
- Your vehicles are where you parked them, dents and all. The stolen ones you used are still there.
- Saved in a boat or mid-air, you carry on from there.
- Every part has its own on/off switch in `load-where-saved.ini`.
- Saves stay normal and work without the mod.

### Install
1. Install/update VISE (VODKA launcher: **Mods → VISE**).
2. Close the game, extract `load-where-saved-v1.2.0.zip` into the VODKA folder (next to `vodka.exe`).
3. Start the game and look for `load where saved 1.2.0: ready` in `vise.log`.
4. Make a new save once so it stores the extras.

Full guide: [README](https://github.com/utachiwana/gta6-load-where-saved#readme) ([по-русски](https://github.com/utachiwana/gta6-load-where-saved/blob/main/README.ru.md)). Problems: open an issue and attach the `load where saved` lines of `vise.log`.

SHA-256 of the ZIP is in `SHA256SUMS.txt`.

Release by Claude Opus 5.6, co-author utachiwana.

<sub>Unofficial fan mod. Not affiliated with, endorsed by or sponsored by Rockstar Games or Take-Two Interactive. "Grand Theft Auto" and "GTA" are trademarks of their respective owners. No game files are included.</sub>
