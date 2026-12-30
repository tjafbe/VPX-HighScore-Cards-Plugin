# Installing & Using VPX HighScore Cards (`v0.9.0-beta.1`)

> **Beta Notice:** This is an early public beta (`v0.9.0-beta.1`) for **Visual Pinball X 10.9** (Windows x64 BGFX). It is strictly read-only on your NVRAM (`.nv`), `VPReg.ini`, and existing table media, and only writes `(HighScores) <TableName>.apng` overlay files into each table's `medias\` folder plus its own cache/log inside `%APPDATA%\VPinballX\10.9\plugins\HighScoreCards\`.

---

## Requirements

- **Visual Pinball X 10.9** (`VPinballX_BGFX64.exe`, Windows x64) with built-in Frontend enabled
- Self-contained VPX 10.9 table folders (`<TableFolder>\pinmame\nvram\*.nv` and/or `<TableFolder>\user\VPReg.ini`)
- **Zero external runtimes required** — no Python, .NET, or Visual C++ Redistributable needed (`plugin-highscorecards64.dll` depends on `KERNEL32.dll` only)

---

## Quick Install (3 Steps)

### Step 1 — Install the Upgrade-Safe Plugin

1. Open `%APPDATA%\VPinballX\10.9\plugins\` in Windows Explorer (paste `%APPDATA%\VPinballX\10.9\plugins` into the Explorer address bar; create the `plugins` folder if it does not exist yet).
2. Copy the entire `plugins\HighScoreCards\` folder from the release archive into `%APPDATA%\VPinballX\10.9\plugins\`, so you end up with:
   ```text
   %APPDATA%\VPinballX\10.9\plugins\HighScoreCards\
   ├── plugin.cfg
   ├── plugin-highscorecards64.dll
   ├── rom_aliases.json
   ├── custom_maps\
   │   ├── README.md
   │   └── trucksp3.json
   └── fonts\
       ├── Inter-Bold.ttf
       ├── Inter-SemiBold.ttf
       ├── Inter-OFL.txt
       ├── Silkscreen-Regular.ttf
       └── Silkscreen-OFL.txt
   ```
   Installing in `%APPDATA%` keeps the plugin intact whenever you upgrade to a newer VPX 10.9 build.

### Step 2 — Install the Custom Frontend Theme (`base-highscores`)

VPX 10.9's bundled themes inside `VPinballX\assets\frontend\` are read-only and should never be edited directly. Instead, install the included upgrade-safe custom theme:

1. Copy the `themes\base-highscores\` folder from the release archive into your VPX custom themes folder (for example, `C:\Virtual Pinball X\VPX themes\base-highscores\`).
2. Make sure `Frontend.ThemeFolders` in your `VPinballX.ini` points to your custom themes folder (for example, `ThemeFolders = C:\Virtual Pinball X\VPX themes`).
3. Launch `VPinballX_BGFX64.exe` into the Frontend, open the **Frontend Settings** menu, and select **`base-highscores`** as your active theme.

> **Using your own custom theme?** You can keep using any custom theme inside `Frontend.ThemeFolders`. As soon as you adjust any layout slider in the plugin's Frontend menu, the plugin safely inserts and maintains a fenced `# BEGIN HighScoreCards` ... `# END HighScoreCards` block in your custom theme's `layout-*.yaml` without touching any other elements.

### Step 3 — Enable the Plugin & Generate Initial Cards

1. Launch the VPX 10.9 Frontend, open the **Plugins** menu, and enable **HighScore Cards** (if not enabled automatically).
2. Open **Plugins → HighScore Cards** and choose **`Regenerate Missing Only`**.
   - A background worker scans your `Frontend.TableFolders`, shows live progress, and generates `medias\(HighScores) <TableName>.apng` for every supported table.
   - You can cancel safely at any time with **`Cancel Batch`**.
3. Restart the Frontend (or launch and exit any table) to see your HighScore cards animate cleanly over the playfield.

From then on, whenever you finish playing a table, HighScore Cards automatically checks if scores changed (`<1 ms` skip if unchanged) and updates that table's card before returning to the Frontend.

---

## Using the F12 / Plugins Menus

HighScore Cards presents two context-aware native VPX 10.9 menus:

### Frontend Menu (Global Defaults & Library Management)

- **Default Card Appearance:**
  - `Style` — `FloatingHUD` (borderless feathered dark scrim + gold header) or `TranslucentDMD` (smoked-glass bezel + amber circular LED dots)
  - `BackgroundOpacity` — `0%` (pure floating text/LEDs) to `100%` (solid dark backdrop); default `65%`
  - `HighlightInitials` — Optional comma-separated 3-letter initials to highlight in cyan/gold (e.g. `ACE` or `ACE,VPX`); leave blank to disable
- **Frontend Overlay Layout (Theme-Global, Auto-Detected Orientation):**
  - The plugin automatically detects whether your Frontend is running in **Portrait** (Cabinet `9:16`) or **Landscape** (Desktop `16:9`/`21:9` or VR, which VPX 10.9 renders on a `16:9` virtual panel) and binds the sliders to that layout only:
    - `Card Center X` (`0–100%`, default `50%`) — Horizontal center of the card on screen (`PosX` for Portrait, `LandscapePosX` for Landscape)
    - `Card Center Y` (`0–100%`, default `50%` Portrait / `38%` Landscape) — Vertical center of the card on screen (`PosY` for Portrait, `LandscapePosY` for Landscape)
    - `Card Scale` (`10–200%`, default `140%` Portrait / `95%` Landscape) — Aspect-exact card scale (`Scale` for Portrait, `LandscapeScale` for Landscape)
    - `Show in Attract Mode` (`true`/`false`) — Toggles card display during Jukebox / Attract mode without overwriting layout positions
  - Adjusting sliders in **Cabinet (Portrait)** mode updates only portrait `layout-*.yaml` files (e.g., `layout-9x16.yaml`), leaving landscape files (`layout-21x9.yaml`, `layout-16x9.yaml`) untouched—and vice versa in **Desktop / VR (Landscape)** mode. Any `layout-<W>x<H>.yaml` (or fallback `layout.yaml`) inside your active custom theme is discovered automatically, and you can also edit the theme YAML directly at any time.
  - *Note:* VPX 10.9 parses theme layout YAML when the Frontend initializes, so layout slider changes take effect after restarting the Frontend or exiting a table.
- **Library Actions:**
  - `Regenerate Missing Only` — Safe after adding new tables; generates cards only where none exist yet
  - `Batch Regenerate All` — Overwrites all enabled `(HighScores)` cards across your library (useful after changing global `Style` or `BackgroundOpacity`)

### In-Game F12 Menu (Current Table Focus)

Press **F12 → Plugins → HighScore Cards** while playing a table to customize just that table (save as **Table Override** in VPX):

- `Enable Card For This Table` — Turn **OFF** to skip generation and automatically remove that table's `(HighScores)` card on exit; turn back **ON** to auto-regenerate it
- `Style`, `BackgroundOpacity`, `HighlightInitials` — Per-table appearance overrides
- `Regenerate This Table Now` — Forces an immediate re-extraction and render for the active table

---

## Optional Standalone CLI (`cli\highscorecards-cli.exe`)

Power users can audit or batch-generate from PowerShell without opening VPX:

```powershell
# Read-only library audit (writes nothing)
.\highscorecards-cli.exe --library "C:\Virtual Pinball X\Tables" --dry-run

# Generate only missing cards in FloatingHUD style
.\highscorecards-cli.exe --library "C:\Virtual Pinball X\Tables" --missing-only --style hud --opacity 65

# Force regenerate all cards in TranslucentDMD style with personal initials highlighted
.\highscorecards-cli.exe --library "C:\Virtual Pinball X\Tables" --style dmd --opacity 70 --highlight ACE --force

# Render a single table folder
.\highscorecards-cli.exe --table "C:\Virtual Pinball X\Tables\Attack from Mars" --style hud --opacity 65 --force
```

---

## Supported Score Sources & Troubleshooting

- **PinMAME NVRAM (`.nv`):** Automatically uses VPX 10.9's bundled `plugins\pinmame\memmaps\` database, plus `rom_aliases.json` and `custom_maps\*.json` inside the plugin folder. For tables with multiple `.nv` files, the plugin uses the active ROM played in the session (or the newest mapped `.nv` file).
- **Original / Non-ROM Tables (`user\VPReg.ini`):** Automatically extracts `GrandChampion` and `HighScoreN` / `HighScoreNName` entries and sorts them descending.
- **Stern Spike 1/2 (`S1ST`/`S1NV`):** Currently skipped cleanly with zero errors.
- **Logs & Cache:** Check `%APPDATA%\VPinballX\10.9\plugins\HighScoreCards\highscorecards.log` and `%APPDATA%\VPinballX\10.9\vpinball.log` if a card does not appear.
- **Extending Unmapped ROMs:** See `plugins\HighScoreCards\custom_maps\README.md` to add clone aliases in `rom_aliases.json` or custom JSON maps without recompiling.
