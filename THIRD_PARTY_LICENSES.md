# Third-Party Licenses & Attributions

**VPX HighScore Cards** bundles or links against the following open-source libraries, headers, and fonts. All runtime binaries (`plugin-highscorecards64.dll` and `highscorecards-cli.exe`) are statically linked and self-contained.

---

## C++ Libraries & Headers

| Component | Version / Pin | License | Source |
| --- | --- | --- | --- |
| **nlohmann/json** | `v3.11.3` | MIT License | https://github.com/nlohmann/json |
| **zlib** | `v1.3.1` | zlib License | https://github.com/madler/zlib |
| **FreeType** | `VER-2-13-3` | FreeType License (FTL) / GPLv2 | https://freetype.org |
| **Visual Pinball X Plugin API Headers** (`MsgPlugin.h`, `VPXPlugin.h`, `LoggingPlugin.h`, `PagedUIPlugin.h`, `PluginStrings.h`, `ControllerPlugin.h`, `MediaPlugin.h`) | `vpinball/vpinball@3c0fa80d6` | Visual Pinball X / GPLv3 (upstream) | https://github.com/vpinball/vpinball |

> **FreeType Notice:** Portions of this software are copyright © 2024 The FreeType Project (www.freetype.org). All rights reserved.

---

## Bundled Fonts (`assets/fonts/`)

Both bundled fonts are distributed unmodified under the **SIL Open Font License 1.1 (OFL-1.1)**, with their full license texts shipped in `assets/fonts/`:

| Font | Files | Author / Project | License | License File |
| --- | --- | --- | --- | --- |
| **Inter** | `Inter-SemiBold.ttf`, `Inter-Bold.ttf` (`v4.1`, `Inter_24pt-*`) | Rasmus Andersson | SIL OFL 1.1 | `assets/fonts/Inter-OFL.txt` |
| **Silkscreen** | `Silkscreen-Regular.ttf` | Jason Kottke | SIL OFL 1.1 | `assets/fonts/Silkscreen-OFL.txt` |

---

## Runtime Data Sources & Derived Theme Assets

- **Pinball Memory Maps (`memmaps`):** Loaded dynamically at runtime from the user's installed Visual Pinball X 10.9 `plugins\pinmame\memmaps\` directory (not redistributed in this repository). Upstream project: https://github.com/tomlogic/pinball-memory-maps (ODbL v1.0).
- **Reference Frontend Theme (`assets/themes/base-highscores/`):** Derived from Visual Pinball X 10.9's bundled `base` frontend theme (`layout-9x16.yaml`, `layout-21x9.yaml`, `overlay-21x9.webm`) under GPLv3+ (https://github.com/vpinball/vpinball), adding the fenced `# BEGIN HighScoreCards` media slot.
- **Community Custom Maps & Aliases (`assets/custom_maps/`, `assets/rom_aliases.json`):** Original JSON map supplements authored for this project.
