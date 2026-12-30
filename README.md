# VPX HighScore Cards

Native C++20 plugin and standalone CLI for **Visual Pinball X 10.9** (`VPinballX_BGFX64.exe`, Windows x64) that extracts high scores and mode champions from PinMAME NVRAM (`.nv`) and `VPReg.ini` files and renders translucent animated `.apng` overlay cards directly inside the VPX 10.9 built-in frontend.

> **Current Release:** `v0.9.0-beta.1` — Feature-complete public beta tested on VPX 10.9 (`VPinballX_BGFX64.exe`). Feedback, bug reports, and custom ROM map contributions are very welcome!

## Live Frontend Previews

Real VPX 10.9 Frontend captures cycling through *Skateball* (`TranslucentDMD`, HSTD-only), *Sorcerer* (`FloatingHUD`, HSTD-only), *Space Station* (`TranslucentDMD`, 4-rank), and *Spider-Man Classic* (`FloatingHUD`, Grand Champion + 2-page Mode Champions):

| Cabinet Portrait (`9:16`) | Desktop & VR Landscape (`16:9` / `21:9`) |
| :---: | :---: |
| <img src="docs/concepts/demo_cabinet.webp" alt="Cabinet Portrait Frontend Demo" width="270" /> | <img src="docs/concepts/demo_desktop_vr.webp" alt="Desktop and VR Landscape Frontend Demo" width="600" /> |

## Highlights

- **Zero Runtime Dependencies:** Pure C++20 static core (`highscorecards_core`) linked into `plugin-highscorecards64.dll` and `highscorecards-cli.exe` (`KERNEL32.dll` only — no Python, .NET, or VC++ redistributable required).
- **Strictly Read-Only Score Extraction:** Reads VPX 10.9's bundled `plugins\pinmame\memmaps\` plus extensible `rom_aliases.json` and `custom_maps\*.json` supplements, with `user\VPReg.ini` fallback and clean skipping of Stern Spike 1/2 (`S1ST`/`S1NV`) containers.
- **Dual Playfield-First Visual Styles (FreeType + Compact APNG):**
  - `FloatingHUD`: Borderless feathered dark scrim, luminous gold Grand Champion header, crisp tabular sans-serif numerals, and subtle light-sweep shimmer.
  - `TranslucentDMD`: Smoked-glass gunmetal bezel with 1990s Williams/Bally glowing amber circular LED dot-matrix typography and phosphor bloom.
  - Automatically renders 2-page crossfading cards for tables with Mode Champions and compact single-score layouts for Early-SS HSTD-only tables.
- **Zero-Lag Gameplay Exit & Context-Aware F12 Menus:** Persistent `state_cache.json` hash gating skips unchanged tables in `<1 ms`, captures the active PinMAME ROM hint for multi-`.nv` tables, and exposes dedicated native VPX 10.9 `PagedUI` menus:
  - **Frontend Menu:** Global card defaults, auto-detected independent Portrait/Landscape `PosX`/`PosY` + uniform `Scale` (`10–200%`) theme layout sync, `Regenerate Missing Only`, and `Batch Regenerate All` with live progress & cancel.
  - **In-Game F12 Menu:** Focused per-table overrides (`EnableForTable` with automatic card removal/regeneration, `Style`, `BackgroundOpacity`, `HighlightInitials`) and `Regenerate This Table Now`.
- **Upgrade-Safe Deployment:** Installs into `%APPDATA%\VPinballX\10.9\plugins\HighScoreCards\` and syncs fenced `# BEGIN HighScoreCards` blocks in custom user themes without ever modifying VPX's bundled `assets\frontend\` themes.

## Documentation

- [Installation & F12 User Guide](INSTALL.md)
- [Design Specification](docs/SPEC.md)
- [Custom Maps & Aliases Format](assets/custom_maps/README.md)
- [License (GPL-3.0)](LICENSE)
- [Third-Party Licenses & Attributions](THIRD_PARTY_LICENSES.md)

## Building from Source (Windows x64)

Requires Visual Studio 2022 Build Tools (MSVC x64) and CMake 3.24+:

```powershell
# Configure, compile Release x64, and run unit tests
.\scripts\build.ps1 -Config Release

# Build, verify KERNEL32-only DLL imports, and create dist\HighScoreCards-v0.9.0-beta.1-win64.zip
.\scripts\package_release.ps1
```

## Standalone CLI Examples

```powershell
# Read-only audit across an entire VPX 10.9 Tables library (writes nothing)
.\build\Release\highscorecards-cli.exe --library "C:\Virtual Pinball X\Tables" --dry-run

# Generate cards only for tables missing a (HighScores) animation
.\build\Release\highscorecards-cli.exe --library "C:\Virtual Pinball X\Tables" --missing-only

# Render a single table card in TranslucentDMD style with personal initials highlighted
.\build\Release\highscorecards-cli.exe --table "C:\Virtual Pinball X\Tables\Attack from Mars" --style dmd --opacity 70 --highlight ACE --force

# Render a synthetic 2-page smoke preview card
.\build\Release\highscorecards-cli.exe --smoke-out ".\preview.apng" --style hud --opacity 65 --two-page
```

## License

Licensed under the [GNU General Public License v3.0](LICENSE). See [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) for all bundled libraries, headers, fonts, and upstream VPX assets.
