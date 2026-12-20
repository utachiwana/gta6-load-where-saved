<p align="center">
  <img src="assets/banner.svg" alt="GTA VI Load Where Saved: spawn exactly where you saved" width="100%">
</p>

<p align="center">
  <img alt="version" src="https://img.shields.io/badge/version-1.0.0-ff2e88?style=for-the-badge">
  <img alt="game build" src="https://img.shields.io/badge/GTA%20VI%20build-1.0.2.1-ff9a5a?style=for-the-badge">
  <img alt="VISE" src="https://img.shields.io/badge/VISE-0.9.1%2B-7a8bff?style=for-the-badge">
  <img alt="license" src="https://img.shields.io/badge/license-MIT-2ff0d0?style=for-the-badge">
</p>

<p align="center">
  <a href="#-what-it-fixes">What it fixes</a> ·
  <a href="#-installation">Installation</a> ·
  <a href="#-settings">Settings</a> ·
  <a href="#-how-it-works">How it works</a> ·
  <a href="#-something-went-wrong-open-an-issue">Report a problem</a> ·
  <a href="#-building-from-source">Build</a>
</p>

**Load your save exactly where you saved it.** A GTA 6 (Grand Theft Auto VI) mod for [VODKA](https://github.com/skuza-oss/vodka) + [VISE](https://github.com/letilav0/VISE): no more waking up at a random spawn point with the respawn animation, no more weapons lost from your inventory or stuck as `(-)` / `(lock)` in the car trunk.

> Also known as: GTA 6 load at save location, GTA VI spawn where you saved, GTA 6 save/load position fix, GTA VI no respawn animation after load, GTA 6 keep weapons after loading a save, GTA VI exact save load mod.

|  |  |
| --- | --- |
| Mod version | **1.0.0** |
| Game build | **1.0.2.1** (the Xbox Series build that VODKA runs). On other builds the mod switches itself off and writes why to `vise.log` |
| Launcher | **VODKA** (tested with 0.7.4) |
| Required | **[VISE](https://github.com/letilav0/VISE/releases/latest) 0.9.1 or newer** (script extender / mod loader; plugin ABI 1.10) |
| OS | Windows 10/11 x64 |
| Mode | Offline single player |

<img src="assets/divider.svg" alt="" width="100%">

## 🌅 What it fixes

Without the mod, loading a story save in GTA VI does not put you where you saved. The game picks one of its prepared spawn points (sometimes hundreds of metres or even kilometres away, near your house), plays a "wake up / standing by the wall" animation scene, and strips the weapons you were carrying. Weapons you took out of the car trunk are removed from you or pushed back into the trunk, which leaves them greyed out as `(-)` / `(lock)`.

<p align="center">
  <img src="assets/before-after.svg" alt="Without the mod: moved to a prepared spawn point, weapons taken away. With the mod: you load exactly where you saved and keep your weapons." width="100%">
</p>

With **Load Where Saved**:

- You appear **at the exact spot where you saved**, facing the same way, **without the respawn animation**.
- **Weapons and items you carry stay with you.** The game no longer takes them away or stows them in the trunk during the load.
- **Health, the weapon in your hands, time of day and weather** come back as they were.
- **Your vehicle** (the one you were driving or had just left) is put back where it was, and you sit in it if you were in it. (Best effort, see [Limitations](#-limitations).)
- Works for **manual saves, autosaves and story saves**.
- Your save files stay normal. You can remove the mod at any time and the saves still load (the game simply ignores the small extra block the mod adds).

When a load is *not* a plain "continue from where you saved" (mission checkpoints, saves made in your home bed), the mod stays out of the way and the game loads as usual.

<img src="assets/divider.svg" alt="" width="100%">

## 🌴 Requirements

1. **GTA VI build 1.0.2.1** run through **VODKA**. You must supply your own copy of the game. This mod contains no game files.
2. **VISE 0.9.1 or newer** installed into the VODKA folder.

The plugin is a normal VISE plugin and should work on any runner VISE supports, but it has only been tested on VODKA.

## 🚗 Installation

1. **Install VISE** (skip if you already have 0.9.1+). Either
   - in the VODKA launcher open **Mods → VISE** and install/update it, or
   - download `VISE-Runner-Bundle-*-windows-x64.zip` from the [VISE releases](https://github.com/letilav0/VISE/releases/latest), extract it and run `Install-VISE.cmd`.
2. **Download** `load-where-saved-v1.0.0.zip` from the [Releases](../../releases/latest) page.
3. **Close the game.** Extract the ZIP into your **VODKA folder** (the one with `vodka.exe`). It adds two files to the `plugins` folder:
   ```
   plugins\load-where-saved.asi
   plugins\load-where-saved.ini
   ```
   If you prefer to copy by hand, put both files into `<VODKA folder>\plugins\`.
4. **Start the game.** Open `vise.log` (next to `vodka.exe`) and look for:
   ```
   load where saved 1.0.0: ready (exact load on, log_events 1, hooks: spawn ok, inventory ok)
   ```
   If you see it, the mod is active.
5. Optional: in the game open **Settings → Display → Load Where Saved** and check **Exact load (VISE)**. (VISE reuses a stock settings row for it, so the hint text under it may be a different one. The switch itself is correct.)

**Back up your saves before first use** (`%APPDATA%\app.skuza.vodka\data\<profile>\saves`). The mod only adds one small extra block to your saves and does not touch the game's own data, but a backup is always a good idea.

**Uninstall:** delete `plugins\load-where-saved.asi` and `plugins\load-where-saved.ini`. Saves made with the mod load normally without it.

## 🎮 How to use

Just play.

1. **Save the game** as usual (pause menu or autosave). The mod notes where you are at that moment.
2. **Load** that save the usual way. You show up where you saved.

Saves made **before** you installed the mod also load in place, but the extras (facing, health, weapon in hand, time, weather, vehicle) only exist for saves made **with** the mod, so make a new save once.

## ⚙️ Settings

`plugins\load-where-saved.ini`:

| Key | Default | Meaning |
| --- | --- | --- |
| `exact_load` | `1` | `1` load where saved, `0` load like the original game. Also a switch in the game's Settings. |
| `pause_keys` | `0x1B` | Extra keys (Windows virtual-key codes, comma separated) that count as "pause menu opened". `0x1B` is Esc. A controller's Start always counts. |
| `log_events` | `1` | How much goes to `vise.log`: `0` summary only, `1` also what happened during each load, `2` everything (large, only when asked). |

## 🧩 Limitations

- Build **1.0.2.1** only. The mod hooks game functions by their exact location and checks their code first, so on another build it refuses to hook and does nothing.
- The vehicle restore is best effort. It looks for your own vehicle near its saved spot and moves it there, or creates one of the same model if it is gone. Paint and tuning of a recreated vehicle are not restored.
- If another mod hooks the same game functions, VISE allows only one of them. The log says so (`another plugin hooks it`).
- Only tested on VODKA.

<img src="assets/divider.svg" alt="" width="100%">

## 🔧 How it works

Everything below was found by reading the game's own story scripts and by logging what the game calls while a save loads (build 1.0.2.1). Nothing in the game's memory is edited: the mod only changes the answers to two questions, and only during a load.

<p align="center">
  <img src="assets/how-it-works.svg" alt="The five steps of a load and what the mod answers at each" width="100%">
</p>

### What the game does on a normal load

1. You press Load. The game asks the save system for the **respawn coordinates**. This is the real position where you saved, and the story script first puts you there.
2. Then it asks a second question: "is there a **prepared spawn point** near here?" (a spot with a set-up animation scene, like standing by a wall). It looks around the save position, and for some saves around your home, kilometres away. If it finds one, you are moved to it and the animation scene plays.
3. The story **"stash"** step walks through your characters' weapon slots. Every item it finds is either removed or put back into your car's trunk (the item gets a "this is in the trunk" mark). That mark is why a weapon you took out of the trunk shows up as `(-)` / `(lock)` after loading, until you open the trunk again.

### What the mod changes

| Step | Mod's answer |
| --- | --- |
| Respawn coordinates | Passed through unchanged. The mod only notes the position and marks "a load has started". |
| "Prepared spawn point for the player?" | **"None."** The game then keeps you at the saved position and plays no animation scene. Only the first such question after a load starts, for the player's own character, is answered this way. |
| Stash scans of weapon slots | **"Empty"** while the loading screen is up, only for the characters' own inventories and only for the four slots the stash uses. The stash finds nothing to take, so nothing is removed or moved to the trunk and the items keep exactly the data they were saved with. Outside a load the answers are real. |
| Item removal calls | Skipped during the same load window (a safety net for the previous point). |

### The extra state in your save

When you save, the mod records: position, facing, health, weapon in hand, time, weather and the nearby vehicle (model, position, condition, whether you were in it). This goes into a **separate named block** of the save file (VISE save data). The game does not read blocks it does not know and keeps them untouched, so saves are fully compatible with and without the mod.

- **Manual saves:** recorded the moment the pause menu opens (Esc or controller Start), because the world is frozen while the game saves.
- **Autosaves / story saves:** VISE (through ViceHook) holds the save request for a moment, the mod records the state, then the save continues. Without that hook the mod records the state every 2 seconds instead.

### After the loading screen

When the loading screen is gone and the world is up, the mod checks the saved block and, only if it belongs to this load, restores facing, health, weapon in hand, time of day and weather, and then the vehicle:

- finds your own vehicle of that model within 300 m (the game parks it near the spawn), moves it back to the saved spot and sits you in it if you were in it;
- or, if it is gone, creates one of the same model there.

The block is ignored if: exact load is off, the load was not placed by the mod (mission checkpoint, home bed), the block's position is more than 15 m from the game's save position, it is for the other character, a mission is running, or its checksum is wrong.

**Safety net:** if the game still put you more than 5 m away from the saved position (it sometimes tries its home spawn first), the mod moves you back to the exact saved spot and logs it.

<img src="assets/divider.svg" alt="" width="100%">

## 🆘 Something went wrong? Open an issue

The mod writes everything it does into **`vise.log`**, next to `vodka.exe`, in lines starting with `load where saved`. They show whether the load was recognised, what the game asked for, what the mod answered and which inventory slots it protected. That is normally enough to find the cause without asking you to repeat anything.

1. Reproduce the problem **once**, then close the game (the log is written while you play).
2. Open a [new issue](../../issues/new/choose) and fill in the versions.
3. Attach `vise.log`, or only its relevant lines:
   ```powershell
   Select-String -Path .\vise.log -Pattern 'load where saved' | ForEach-Object Line | Set-Content lws-lines.txt
   ```
4. Mention how you saved (pause menu / autosave / after a mission) and whether you had a weapon taken from the trunk or were in a vehicle.

The log can contain folder paths from your PC. Remove them if you do not want to share them.

<details>
<summary><b>Reading <code>vise.log</code>: what each line means</b></summary>

<br>

All lines start with `load where saved`.

| Line | Meaning |
| --- | --- |
| `load where saved 1.0.0: ready (...)` | The plugin loaded. `hooks: spawn ok, inventory ok` means all game functions were found. |
| `no hook on ...: the function starts with other bytes` | Not game build 1.0.2.1. The mod stays off. |
| `save loaded (generation N): it carries the mod's state` | The loaded save has the mod's block. |
| `ev ... respawn-coords (x, y, z)` | The game asked for the save position (event log, `log_events` 1). |
| `ev ... spawn-query ... -> BLOCKED` | The prepared-spawn question was answered "none" (what we want). Other results say why not: `window closed`, `other ped`, ... |
| `ev ... slot-count inv=0xC0000002 slot=0x7A78C04D real=13 hidden=1` | The stash scan of 13 items in a weapon slot of Lucia (`0xC0000002`; Jason is `0xC0000003`) was answered "empty". |
| `carried items left alone on load (N slot scan(s) hidden ...)` | Summary of the above. |
| `restored facing, health ..., weapon 0x..., time ...` | The extras were restored. |
| `player was at (...), N m from the saved spot; moving back` | The safety net moved you. Worth reporting with the log. |
| `this load was the game's own ...` | The mod did not take part (exact load off, mission checkpoint or home bed). |
| `not placed: ...` | Same, with the numbers behind the decision. Useful in a bug report. |
| `diag respawn calls=...` | Counters of what the hooks saw during the load. |

</details>

## 🛠 Building from source

Needs mingw-w64 (or Docker) and a checkout of [VISE](https://github.com/letilav0/VISE) at tag `v0.9.1` for its headers.

```sh
git clone --branch v0.9.1 https://github.com/letilav0/VISE
VISE_SRC=$PWD/VISE ./build.sh            # mingw-w64 g++ (posix threads) on PATH
VISE_SRC=$PWD/VISE ./build.sh --docker   # or inside Docker, see docker/Dockerfile
```

The result is `dist/load-where-saved.asi`.

## 💜 Credits and license

- [VISE](https://github.com/letilav0/VISE) by letilav0 (MIT), the script extender this plugin is written against.
- [VODKA](https://github.com/skuza-oss/vodka) by skuza.
- Released under the [MIT License](LICENSE).

<p align="center">
  <a href="https://github.com/utachiwana/gta6-load-where-saved"><img src="assets/star.svg" alt="Star this repo" width="300"></a>
</p>

<p align="center"><sub>Found it useful? Press <b>Star</b> at the top of the page (or click the button) and tell a friend who plays on VODKA.</sub></p>

<sub>This is an unofficial fan mod. It is not affiliated with, endorsed by or sponsored by Rockstar Games or Take-Two Interactive. "Grand Theft Auto" and "GTA" are trademarks of their respective owners. The project contains no game files, game code, assets or saves.</sub>
