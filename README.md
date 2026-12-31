# VPX HighScore Cards

A plugin for **Visual Pinball X 10.9** (Windows 64-bit) that reads your table high scores and displays them as an animated overlay card right on the VPX Frontend while you browse your tables.

It updates a table's card automatically whenever you finish a game, works on Portrait cabinets, Desktop monitors, and VR, and only reads your score files — it never edits your ROMs, NVRAM, or existing table media.

> **Beta notice (`v0.9.0-beta.4`):** This is an early public beta for VPX 10.9 (`VPinballX_BGFX64.exe`, **build `10.9.0-7546+`** for the included `base-highscores` theme). Bug reports, feedback, and custom ROM maps are very welcome!

---

## Previews

Recorded directly in the VPX 10.9 Frontend cycling through *Skateball*, *Sorcerer*, *Space Station*, and *Spider-Man Classic* (showing both the **Floating HUD** and **Translucent DMD** styles, plus 2-page Mode Champions):

| Cabinet (Portrait `9:16`) | Desktop & VR (Landscape `16:9` / `21:9`) |
| :---: | :---: |
| <img src="docs/concepts/demo_cabinet.webp" alt="Cabinet Portrait Frontend Demo" width="270" /> | <img src="docs/concepts/demo_desktop_vr.webp" alt="Desktop and VR Landscape Frontend Demo" width="600" /> |

---

## What It Does

- **Automatic high score cards:** Reads high scores and mode champions from PinMAME tables (`.nv` files — both table-local and centrally stored, including **Stern Spike 1 & Spike 2** tables via VPX PinMAME or VPMU) and original/scripted tables (`VPReg.ini`), and saves a `(HighScores)` animation inside each table's `medias` folder.
- **Two visual styles:** Switch anytime between **Floating HUD** (modern translucent look) and **Translucent DMD** (classic glowing orange dot-matrix display).
- **Flexible per-table or global settings:** Adjust background transparency, highlight your own 3-letter initials (e.g. `ACE`), or hide/style individual tables differently from the rest of your collection.
- **Separate Cabinet & Desktop/VR layouts:** Position and size settings for Portrait cabinets and Landscape (Desktop/VR) screens are stored independently, so adjusting one will not mess up the other.
- **Nothing extra to install:** Everything is self-contained — no Python, .NET, or extra runtimes needed.

*Note: Stern Spike 1/2 tables render their main High Scores leaderboard (`GC` + `#1–#4`) without per-ROM Mode Champions; non-Spike VPMU systems (CGC, Pedretti, Spooky, American Pinball) and legacy flat `Tables\` folders (multiple `.vpx` files directly in one shared folder) are skipped cleanly.*

---

## Installation

### Requirements

- **Visual Pinball X 10.9** (`VPinballX_BGFX64.exe`, Windows 64-bit) using the built-in Frontend:
  - **Recommended / required for the included `base-highscores` theme:** build **`10.9.0-7546+`** (VPX switched Frontend Backglass, ScoreView, and Topper displays to theme-driven `display:` elements in `10.9.0-7546`; using the updated `base-highscores` theme on older pre-7546 builds is not supported).
  - *Still on an older VPX 10.9 beta (e.g. `10.9.0-7482`)?* The plugin DLL itself still works, but instead of copying `themes\base-highscores\`, copy your own VPX build's `assets\frontend\base\` folder into your `ThemeFolders` directory and follow **Option B** below.
- **One folder per table** (may be organized in nested category/manufacturer subfolders under `Frontend.TableFolders`, e.g. `Tables\Williams\Attack from Mars\`).
  - **Self-contained score files** (`pinmame\nvram\` and/or `user\VPReg.ini` inside each table folder) work with both automatic updates and full batch generation.
  - **Centrally stored PinMAME / VPMU NVRAM & shared `VPReg.ini`** (configured via `[Plugin.PinMAME]` / `[Plugin.VPMU]` `PinMAMEPath`, legacy Visual PinMAME Windows Registry `nvram_directory`, or `<VPX>\user\VPReg.ini`) are supported automatically when you play a table! Because a shared folder holds many tables' files together, **unplayed tables cannot be batch-discovered** — play each table once to generate its card, and future **Batch Regenerate All** runs will automatically rebuild previously played tables when you change global style/opacity/initials.
  - *Legacy flat `Tables\` folders (multiple `.vpx` files in a single directory sharing one `medias\` folder) are automatically skipped to prevent media bleed-through across sibling tables in the VPX 10.9 Frontend.*

### Step 1 — Download and Extract

1. Go to the **[Releases](https://github.com/tjafbe/VPX-HighScore-Cards-Plugin/releases)** page and download the latest `HighScoreCards-v...-win64.zip`.
2. Right-click the downloaded `.zip` file and click **Extract All...**.

Inside the extracted folder, you will find:
- `plugins\HighScoreCards\` — the plugin folder
- `themes\base-highscores\` — a ready-to-use copy of VPX's default Frontend theme with High Score Cards already set up
- `cli\` — an optional command-line tool for power users (you can ignore this for normal use)

### Step 2 — Install the Plugin

1. Open Windows File Explorer, click the address bar at the top, paste this path, and press **Enter**:
   ```text
   %APPDATA%\VPinballX\10.9\plugins
   ```
   *(If Windows says that folder doesn't exist yet, open `%APPDATA%\VPinballX\10.9` and create a new folder named `plugins`.)*
2. Copy the **`HighScoreCards`** folder from `plugins\` in the zip into that `plugins` folder.

When finished, you should have:
```text
%APPDATA%\VPinballX\10.9\plugins\HighScoreCards\
├── plugin.cfg
├── plugin-highscorecards64.dll
├── rom_aliases.json
├── custom_maps\
└── fonts\
```
Installing in `%APPDATA%` keeps the plugin safely installed whenever you upgrade to a newer VPX 10.9 build.

*Upgrading from an earlier beta?* Copy the new `HighScoreCards` folder over your existing `%APPDATA%\VPinballX\10.9\plugins\HighScoreCards\` folder — your VPX settings, `state_cache.json`, and any custom maps you added are preserved. If you upgraded VPX to **`10.9.0-7546+`**, also update your `base-highscores` theme folder from `themes\base-highscores\` in the zip (and re-apply your card position slider in the Frontend menu if you customized it) so your Backglass, ScoreView, and Topper screens render in the Frontend.

### Step 3 — Set Up Your Frontend Theme

VPX needs a media slot in your Frontend theme to know where to draw the high score card. Choose **Option A** (easiest) or **Option B** (if you already use your own custom theme).

#### Option A — Use the Included `base-highscores` Theme (Recommended, VPX `10.9.0-7546+`)

1. Copy the **`base-highscores`** folder from `themes\` in the zip into your VPX custom themes folder (for example `C:\Virtual Pinball X\VPX themes\base-highscores\`).
   - Requires **VPX `10.9.0-7546+`** (includes the theme-driven `Backglass`, `ScoreView`, and `Topper` ancillary output elements introduced in that build).
   - Make sure `ThemeFolders` under `[Frontend]` in your `VPinballX.ini` points to your custom themes folder (for example `ThemeFolders = C:\Virtual Pinball X\VPX themes`).
   - *Do not copy it into VPX's built-in `assets\frontend\` folder — the plugin will not edit built-in themes, and VPX updates can overwrite that folder.*
2. Launch the VPX 10.9 Frontend, open **Frontend Settings**, and select **`base-highscores`** as your theme.

#### Option B — Add High Score Cards to Your Own Custom Theme

If you already have your own custom theme inside your `ThemeFolders` directory, open its layout file in Notepad (`layout-9x16.yaml` for a portrait cabinet, or `layout-21x9.yaml` / `layout-16x9.yaml` for desktop and VR), find the `- type: wheel` section near the bottom, and paste the matching snippet right above it.

**For a Portrait Cabinet (`layout-9x16.yaml`):**
```yaml
  # BEGIN HighScoreCards
  - type: media
    rect: [0.150, 0.389, 0.700, 0.221]
    attract: true
    source: table-type:HighScores
    fit: contain
    start-trigger: show
    stop-trigger: none
  # END HighScoreCards
```

**For Desktop or VR (`layout-21x9.yaml` or `layout-16x9.yaml`):**
```yaml
  # BEGIN HighScoreCards
  - type: media
    rect: [0.384, 0.228, 0.232, 0.304]
    attract: true
    source: table-type:HighScores
    fit: contain
    start-trigger: show
    stop-trigger: none
  # END HighScoreCards
```

**Tips when editing your own theme:**
- Make sure the indentation (2 spaces before `- type: media`) matches the other elements in your file.
- Keep the `# BEGIN HighScoreCards` and `# END HighScoreCards` comment lines intact — that is how the plugin's position and size sliders know which block to update without touching the rest of your theme.
- You can also skip manual editing if your custom theme is inside `ThemeFolders`: moving any position or scale slider in the plugin menu will automatically add this block for you.

### Step 4 — Enable the Plugin and Generate Your Cards

1. Start the VPX 10.9 Frontend, open the **Plugins** menu, and make sure **HighScore Cards** is turned on.
2. Open **Plugins → HighScore Cards** and select **Regenerate Missing Only**.
3. The plugin will scan your table folders and build cards for every supported table (progress is shown on screen, and you can cancel anytime).
4. Restart the Frontend (or start and exit any table) to see your high score cards appear!

From then on, every time you finish playing a table, its card updates automatically if a score changed.

---

## Adjusting Settings in VPX

The plugin gives you two menus depending on where you open it:

### Frontend Menu (`Plugins → HighScore Cards`)

Use this for global defaults, card placement, and bulk generation:

- **Card Style:** Choose between `FloatingHUD` and `TranslucentDMD`.
- **Background Opacity:** `0%` (completely transparent behind the text/dots) up to `100%` (solid dark background). Default is `65%`.
- **Highlight Initials:** Optional. Enter your 3-letter initials (for example `ACE`, or `ACE,BOB` for multiple players) to highlight your scores on the card. Leave blank to disable.
- **Card Center X / Card Center Y / Card Scale:** Move and resize the card on screen. Changes only affect the orientation you are currently using (Portrait vs. Landscape) and take effect after restarting the Frontend or exiting a table.
- **Show in Attract Mode:** Choose whether cards stay visible during Frontend Attract / Jukebox mode.
- **Regenerate Missing Only:** Generates cards only for tables that do not have one yet (great after adding new tables). *Tables using centrally stored NVRAM that have never been played yet are skipped and generate automatically after you play them once.*
- **Batch Regenerate All:** Rebuilds every card across your library (use this after changing your global style, opacity, or highlighted initials). *Rebuilds self-contained tables and any previously played central-NVRAM tables.*

### In-Game Menu (`F12 → Plugins → HighScore Cards`)

Press **F12** while playing a table to customize just that table (remember to save as a **Table Override** in VPX):

- **Enable Card For This Table:** Turn **OFF** to skip this table and remove its high score card on exit. Turn back **ON** to bring it back.
- **Card Style / Background Opacity / Highlight Initials:** Override the look for this table only.
- **Regenerate This Table Now:** Immediately rebuilds this table's card.

---

## Troubleshooting

- **Cards were generated, but aren't showing up yet:** Restart the VPX Frontend (or start and exit any table) so VPX reloads its media list.
- **Position / Scale sliders didn't move the card:** Check that you selected `base-highscores` (or another custom theme stored inside your `ThemeFolders` folder) rather than VPX's built-in `base` theme, and restart the Frontend after moving a slider.
- **A specific ROM isn't showing high scores:** VPX 10.9 ships a built-in PinMAME memory map database that this plugin uses automatically. If a clone ROM or older table isn't mapped yet, you can add an alias in `rom_aliases.json` or drop a custom JSON map into `custom_maps\` — see [assets/custom_maps/README.md](assets/custom_maps/README.md).
- **Tables skipped during Batch Generation with a central NVRAM folder:** When using centrally stored PinMAME NVRAM (`PinMAMEPath` or legacy VPinMAME Registry `nvram_directory`), the plugin cannot map unplayed tables to a `.nv` file until PinMAME reports the ROM during gameplay. Play each table once and its card generates automatically on exit (and will also rebuild in future **Batch Regenerate All** runs).
- **Checking logs:** If something looks wrong, check `%APPDATA%\VPinballX\10.9\plugins\HighScoreCards\highscorecards.log` and `%APPDATA%\VPinballX\10.9\vpinball.log`.

---

## Advanced & Developer Info

<details>
<summary>Standalone Command-Line Tool (CLI)</summary>

The release zip includes `cli\highscorecards-cli.exe` if you prefer running batch jobs from PowerShell without opening VPX:

```powershell
# Audit your table library without writing any files
.\highscorecards-cli.exe --library "C:\Virtual Pinball X\Tables" --dry-run

# Generate only missing cards
.\highscorecards-cli.exe --library "C:\Virtual Pinball X\Tables" --missing-only --style hud --opacity 65

# Force rebuild all cards in DMD style with initials highlighted
.\highscorecards-cli.exe --library "C:\Virtual Pinball X\Tables" --style dmd --opacity 70 --highlight ACE --force

# Rebuild a single table folder (supports optional --central-nvram / --central-vpreg / --vpreg-section)
.\highscorecards-cli.exe --table "C:\Virtual Pinball X\Tables\Attack from Mars" --style hud --opacity 65 --force
```

</details>

<details>
<summary>Building from Source (Windows x64)</summary>

Requires Visual Studio 2022 Build Tools (MSVC x64) and CMake 3.24+:

```powershell
# Configure, build Release x64, and run unit tests
.\scripts\build.ps1 -Config Release

# Build, verify KERNEL32.dll-only imports, and create dist\HighScoreCards-v0.9.0-beta.4-win64.zip
.\scripts\package_release.ps1
```

Technical documentation:
- [Design Specification](docs/SPEC.md)
- [Custom Maps & ROM Aliases Guide](assets/custom_maps/README.md)

</details>

---

## License

Licensed under the [GNU General Public License v3.0](LICENSE). See [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) for attributions of bundled libraries, fonts, and upstream VPX assets.
