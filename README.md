<p align="center"><b>English</b> · <a href="README.ru.md">Русский</a></p>

<p align="center">
  <img src="assets/banner.svg" alt="GTA VI Load Where Saved. Save anywhere, load right there" width="100%">
</p>

<p align="center">
  <img alt="version" src="https://img.shields.io/badge/version-1.4.2-ff2e88?style=for-the-badge">
  <img alt="game build" src="https://img.shields.io/badge/GTA%20VI%20build-1.0.2.1-ff9a5a?style=for-the-badge">
  <img alt="VISE" src="https://img.shields.io/badge/VISE-0.9%2B-7a8bff?style=for-the-badge">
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

<h3 align="center">Save anywhere. Load right there.</h3>

<p align="center">
  <b>Load Where Saved</b> makes loading in GTA VI work the way it does in other games.<br>
  Same spot, same vehicle, same weapons, same boosts.<br>
  And you <a href="#-settings">choose what comes back</a>.
</p>

<p align="center"><sub>A GTA 6 (Grand Theft Auto VI) mod for <a href="https://github.com/skuza-oss/vodka">VODKA</a> and <a href="https://github.com/letilav0/VISE">VISE</a></sub></p>

> Also known as: GTA 6 load at save location, GTA VI spawn where you saved, GTA 6 save/load position fix, GTA VI no respawn animation after load, GTA 6 keep weapons after loading a save, GTA VI exact save load mod.

|  |  |
| --- | --- |
| Mod version | **1.4.2** |
| Game build | **1.0.2.1** |
| Launcher | **VODKA 0.8 or newer** |
| Required | **[VISE](https://github.com/letilav0/VISE/releases/latest) 0.9 or newer** |
| OS | Windows 10/11 x64 |
| Mode | Offline single player |

<img src="assets/divider.svg" alt="" width="100%">

## 🌅 What it fixes

Without the mod, loading a story save in GTA VI does not put you where you saved. The game picks one of its prepared spawn points (sometimes hundreds of metres or even kilometres away, near your house), plays a "wake up / standing by the wall" animation scene, and takes away the weapons you were carrying.

<p align="center">
  <img src="assets/before-after.svg" alt="Without the mod: moved to a prepared spawn point, weapons taken away. With the mod: you carry on where you saved, with your weapons." width="100%">
</p>

With **Load Where Saved**

- **You are where you were**, facing the same way. No waking up against a wall.
- **Your weapons and items are still on you.** So are the bags on your back and in your hands, with everything in them.
- **You wear what you wore**, mask, glasses and cap included.
- **Health, armour, boosts and the weapon in your hands** are as you left them, down to the rounds in the clip.
- So are the **map waypoint, the time of day, the weather and the direction of the camera**.
- **Your vehicles are where you parked them**, dents and all, across the map or in the impound. The one you used last also keeps its lights, open doors and convertible roof.
- **The vehicle you stole is still there.**
- **Saved behind the wheel, on a boat or mid-air?** You carry on from there.
- **Your partner is still with you**, next to you or in the same vehicle, at the wheel if they were driving. Their health, armour, boosts and clothes are kept too.
- **Saved in a shop?** If the way out is locked after the load, the mod opens it.
- **You do not see things jump into place.** The screen stays black for a few seconds until everything is where it was.

It works with manual saves, autosaves and story saves, and [everything above can be switched on or off](#-settings). Your save files stay normal. You can remove the mod at any time and the saves still load.

When a load is *not* a plain "continue from where you saved" (mission checkpoints, saves made in your home bed), the mod stays out of the way and the game loads as usual.

<img src="assets/divider.svg" alt="" width="100%">

## 🌴 Requirements

1. **GTA VI build 1.0.2.1** run through **VODKA 0.8 or newer**. You must supply your own copy of the game. This mod contains no game files.
2. **VISE 0.9 or newer**.

## 🚗 Installation

**Step 1. Install VISE**, if you do not have it yet. In the VODKA launcher open **Mods → VISE**. Or download `VISE-Runner-Bundle-*-windows-x64.zip` from the [VISE releases](https://github.com/letilav0/VISE/releases/latest), extract it and run `Install-VISE.cmd`.

**Step 2. Get the mod**, as a ready-made release or built by yourself.

### A. Ready-made release

1. Download `load-where-saved-v1.4.2.zip` from the [Releases](../../releases/latest) page.
2. Close the game and extract the ZIP into your VODKA folder, the one with `vodka.exe`.

### B. Build from source

See [Building from source](#-building-from-source).

### Step 3. Check

Start the game. `vise.log`, next to `vodka.exe`, should have the line `load where saved 1.4.2: ready`. Then make a new save.

Before the first start it is worth copying your saves from `%APPDATA%\app.skuza.vodka\data\<profile>\saves`.

To remove the mod, delete `load-where-saved.asi` and `load-where-saved.ini` from the `plugins` folder.

## 🎮 How to use

Save and load as usual.

Saves made before you installed the mod also load in place, but health, clothes, your partner, vehicles, time and the rest exist only in saves made with the mod. After an update, make a new save once.

<img src="assets/divider.svg" alt="" width="100%">

## 🧰 Settings

The settings are in `<VODKA folder>\plugins\load-where-saved.ini`. `1` is on, `0` is as in the original game. Changes apply after a game restart. The main switch is also in the game, **Settings → Display → Load Where Saved**.

**Main switch**

| Key | `1` (default) | `0` |
| --- | --- | --- |
| `exact_load` | You load where and how you saved. | Load like the original game. All switches below do nothing. |

**Vehicles**

| Key | `1` (default) | `0` |
| --- | --- | --- |
| `keep_personal_vehicles` | Your own vehicles are where you left them. | The game moves them home, or near you if there is no home parking. |
| `keep_stolen_vehicles` | Stolen and borrowed vehicles you used do not disappear. | The game drops them on load. |
| `restore_vehicle_damage` | Vehicle damage is as it was. | No damage. |
| `sit_in_vehicle` | If you saved sitting in a vehicle, you sit in it again. | You stand next to it. |
| `restore_vehicle_details` | The convertible roof, the lights and open doors are as they were. | The game decides. |

When the game moves your own vehicle (`keep_personal_vehicles=0`), it repairs it itself, whatever `restore_vehicle_damage` says.

The two `keep_` switches do not depend on each other:

| You want | `keep_personal_vehicles` | `keep_stolen_vehicles` |
| --- | --- | --- |
| Everything exactly as it was | `1` | `1` |
| My own vehicle brought back to me, the stolen one kept | `0` | `1` |
| My vehicles stay where they are, no stolen ones | `1` | `0` |
| Vehicles as in the original game | `0` | `0` |

With `0` and `1` only the last stolen vehicle comes back, without its paint and tuning.

**Partner** (the other main character, when they go along with you)

| Key | `1` (default) | `0` |
| --- | --- | --- |
| `keep_partner` | They go along with you again. | They go their own way after a load. |
| `restore_partner_state` | Their health, armour, boosts and clothes are as they were. | The game decides. |

Their health, armour and clothes also follow the switches for yours below. With `restore_armour=0`, for example, nobody gets their armour back.

**Character**

| Key | `1` (default) | `0` |
| --- | --- | --- |
| `keep_carried_items` | Weapons and items you carry stay with you. | The game takes them away. |
| `keep_bags` | Bags on the back and in the hands stay, your partner's too. | Lost on load. |
| `restore_outfit` | Clothes, masks, glasses and caps stay on. | The game decides (it resets them). |
| `restore_health` | Health as it was. | The game decides. |
| `restore_armour` | Body armour comes back. | The game decides. |
| `restore_weapon_in_hand` | You hold the weapon you held. | The game decides. |
| `restore_ammo_in_clip` | That weapon has as many rounds loaded as before. | The game decides. |
| `keep_health_boost` | Health boost comes back. | Lost on load. |
| `keep_stamina_boost` | Stamina boost comes back. | Lost on load. |
| `keep_focus_boost` | Focus boost comes back. | Lost on load. |
| `restore_focus_meter` | The focus meter is as full as it was. | The game decides. |

**World**

| Key | `1` (default) | `0` |
| --- | --- | --- |
| `restore_camera` | The camera looks where it looked. | The game decides. |
| `restore_waypoint` | The map waypoint comes back. | No waypoint. |
| `restore_time` | Time of day as saved. | The game decides. |
| `restore_weather` | Weather as saved. | The game decides. |
| `unlock_exit_doors` | If you saved indoors and the way out is locked after the load, it is opened. | The doors stay as the game sets them. |

**Technical**

| Key | Default | Meaning |
| --- | --- | --- |
| `cover_screen` | `1` | After a load the screen stays black for a few seconds, until you, your vehicle and your partner are in place. `0` shows it all at once. |
| `pause_keys` | `0x1B` | Keyboard keys that open the pause menu, if you have moved it from Esc. Controllers need no setting. |
| `log_events` | `1` | How detailed `vise.log` is, from `0` to `2`. |

## 🧩 Limitations

- Game build 1.0.2.1 only.
- Wanted level and drunkness are not restored.
- If your partner does not join by themselves, they stand next to you and the game's own prompt takes them along.
- If the driver was somebody else and is not back after the load, you take the wheel.
- If the game does not keep the vehicle you sat in, the mod creates the same model without its paint and tuning.
- If you switch off keeping the kind of vehicle you were flying, a save made in flight loads you in mid-air.
- If the game loses a stolen vehicle, the mod makes the same model in its place, without its paint and tuning. One that stood far away appears when you come near.
- A vehicle left in a traffic lane stands there again after the load, and other cars can run into it.
- Dents in the bodywork do not come back after a load. The damage of the parts does.
- Mods that change how the game loads may conflict with this one.

<img src="assets/divider.svg" alt="" width="100%">

## 🔧 How it works

<p align="center">
  <img src="assets/how-it-works.svg" alt="The five steps of a load and what the mod does at each" width="100%">
</p>

The mod edits neither the game's memory nor the game's own data in your saves. Details are in the [development notes](docs/DEVELOPMENT.md).

<img src="assets/divider.svg" alt="" width="100%">

## 🆘 Something went wrong? Open an issue

Open a [new issue](../../issues/new/choose), say how you saved and what did not come back, and attach `vise.log` from the folder with `vodka.exe`. The log can contain folder paths from your PC.

## 🛠 Building from source

Needs mingw-w64 (or Docker) and a checkout of [VISE](https://github.com/letilav0/VISE) at tag `v0.9.1` for its headers.

```sh
git clone --branch v0.9.1 https://github.com/letilav0/VISE
VISE_SRC=$PWD/VISE ./build.sh            # mingw-w64 g++ (posix threads) on PATH
VISE_SRC=$PWD/VISE ./build.sh --docker   # or inside Docker, see docker/Dockerfile
```

The result is `dist/load-where-saved.asi`. Put it into `<VODKA folder>\plugins\` together with `release/load-where-saved.ini`.

## 🌆 More mods by the author

| Mod | What it does |
| --- | --- |
| [**Honest Races**](https://github.com/utachiwana/gta6-honest-races) | Races without catch-up: opponents behind get no extra speed and leaders are not slowed down. |

## 💜 Credits and license

- [VISE](https://github.com/letilav0/VISE) by letilav0 (MIT), the script extender this plugin is written against.
- [VODKA](https://github.com/skuza-oss/vodka) by skuza.
- Released under the [MIT License](LICENSE).

<p align="center">
  <a href="https://github.com/utachiwana/gta6-load-where-saved"><img src="assets/star.svg" alt="Star this repo" width="300"></a>
</p>

<p align="center"><sub>Found it useful? Press <b>Star</b> at the top of the page (or click the button) and tell a friend who plays on VODKA.</sub></p>

<sub>This is an unofficial fan mod. It is not affiliated with, endorsed by or sponsored by Rockstar Games or Take-Two Interactive. "Grand Theft Auto" and "GTA" are trademarks of their respective owners. The project contains no game files, game code, assets or saves.</sub>
