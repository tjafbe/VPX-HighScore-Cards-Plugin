# VPX HighScore Cards — Design Specification

> **Status:** Finalized Specification (Authoritative Design Reference)
> **Repository:** `VPX-HighScore-Cards-Plugin`
> **Target Runtime:** Visual Pinball X 10.9 (`VPinballX_BGFX64.exe`, native x64 `MsgPlugin` architecture)
> **Distribution Goal:** Clean, zero-dependency community-releasable VPX 10.9 plugin + standalone CLI

---

## 1. Overview & Goals

**VPX HighScore Cards** extracts high scores (and mode champions) from VPX 10.9 tables and renders them as alpha-transparent animated overlay cards (`medias\(HighScores) <TableName>.apng`) displayed directly inside the VPX 10.9 built-in frontend.

### Core Design Principles
1. **Upgrade-Safe & Zero Runtime Dependencies:** Delivered as a self-contained native C++20 VPX 10.9 plugin installed in `AppData\Roaming\VPinballX\10.9\plugins\HighScoreCards\`. End users require no Python, .NET, or external runtimes.
2. **Non-Destructive:** Strictly read-only on all table score data (`.nv`, `VPReg.ini`) and existing table media/metadata. Never edits VPX's bundled frontend themes under `assets\frontend\`.
3. **Playfield-First Aesthetics:** Translucent, high-contrast animated overlays that let the cabinet playfield art shine through, selectable live from the VPX F12 / Plugins menu.
4. **Zero-Lag Gameplay Exit:** Hash-gated extraction skips unchanged tables in <1 ms; rendering occurs only when scores or visual settings actually change.
5. **Community-Ready Architecture:** Built with upstream VPX plugin conventions (C++20, CMake, MSVC x64, `MsgPlugin` API) so it can be packaged and shared with the broader VPX 10.9 community.

---

## 2. Visual Design, Styles & Animation

### 2.1 Reference Previews
Visual references live in `docs\concepts\`:
- **Style 1 — Minimalist Floating HUD:** `docs\concepts\style1_floating_hud.png`
- **Style 2 — Translucent Pinball DMD:** `docs\concepts\style2_translucent_dmd.png`

### 2.2 Canvas & Aspect Ratio
- **Resolution:** `960 × 540` pixels (**16:9 landscape**), 32-bit RGBA with full alpha channel.
- **Rationale:** Low vertical footprint over a portrait cabinet playfield while scaling cleanly inside 21:9 desktop/VR layouts with `fit: contain`.
- **Safe Margins:** Inner content stays inside a 4% safe inset so subtle glow/shadow effects never clip at frame edges.

### 2.3 Selectable Visual Styles (F12 Toggle)

#### Style 1: `FloatingHUD` — Minimalist Floating HUD
- **Backdrop:** Borderless, feathered dark translucent scrim (soft radial/vertical alpha gradient fading smoothly to 0% alpha at the edges). Peak scrim opacity is controlled by the **`BackgroundOpacity`** F12 slider (`0%` = pure drop-shadowed floating text; `65%` default = balanced soft scrim; `100%` = dense dark scrim).
- **Header:** Tracked-out uppercase `HIGH SCORES` (or `MODE CHAMPIONS` on Page 2) above a thin luminous gold hairline rule with a subtle animated light sweep.
- **Grand Champion Row:** Radiant gold typography (`GRAND CHAMPION` micro-label, 3-letter initials left-aligned, right-aligned comma-formatted tabular score), separated from ranks `#1–#4` by a crisp thin divider.
- **Ranked Rows (`#1`–`#4`):** Crisp bright white sans-serif + tabular monospace numerals with dark soft drop shadows for effortless readability over bright playfield inserts.
- **Pagination Footer (2-page cards only):** Minimalist glowing dot indicator (`● ○` / `○ ●`) plus subtle label (`MODE CHAMPIONS`).

#### Style 2: `TranslucentDMD` — Translucent Pinball DMD
- **Backdrop & Bezel:** Sleek slim rounded dark smoked-glass/gunmetal bezel enclosing a semi-transparent dark tinted dot-matrix grid. Matrix backdrop opacity is controlled by **`BackgroundOpacity`** (`0%` = bare floating LED dots over the playfield; `70%` default = smoked-glass translucency letting playfield lights and rails softly glow through; `100%` = classic opaque black plasma DMD).
- **LED Typography:** Classic 1990s Williams/Bally glowing amber-orange dot-matrix glyphs rendered onto a crisp dot grid with warm orange phosphor bloom and a subtle ambient shimmer/scanline sheen.
- **Header:** Bright amber `★ HIGH SCORES ★` (or `★ MODE CHAMPIONS ★` on Page 2).
- **Grand Champion Row:** Brighter golden-amber `GC  <INIT>  <SCORE>` to stand out above ranks `1)`–`4)`.
- **Pagination Footer (2-page cards only):** Dot indicators (`● ○`) + `1/2 MODE CHAMPS` / `2/2 HIGH SCORES`.

### 2.4 Card Content Rules & Special Cases
- **Early-SS HSTD-Only Tables (no initials, single numeric High Score to Date):** Render a clean, compact single-champion layout (`HIGH SCORE TO DATE` + prominent centered score) on a single page with subtle ambient shimmer.
- **Mode Champions (Page 2):**
  - Included automatically on tables whose PinMAME memory map defines `mode_champions` (44 of 96 mapped ROMs in the reference library).
  - **Capped to 1 extra page (top 5 entries)** to keep the attract/browse cycle snappy and readable.
  - Long mode labels (e.g., `CASTLE CHAMPION`, `LOOP CHAMPION`) auto-abbreviate or scale gracefully without colliding with initials/scores.
- **Factory Default Scores:** Rendered normally so every readable table displays an authentic arcade leaderboard to beat.
- **Personal Initials Highlight:** Off by default (all non-GC rows styled uniformly; Grand Champion emphasized). An optional `HighlightInitials` plugin setting (comma-separated, default empty `""`) highlights matching initials (e.g., `ACE`) with a distinct accent color/glow when configured by the user.

### 2.5 Animation Behavior & Container Format
- **Always Animated:** Every generated card carries subtle, low-CPU ambient motion so cards feel alive without harming readability:
  - **Single-page cards:** Gentle periodic shimmer/glow sweep across the gold accent line (`FloatingHUD`) or subtle phosphor sheen (`TranslucentDMD`), seamlessly looping every `~4.0s`.
  - **Two-page cards (High Scores + Mode Champions):** Hold Page 1 steady for `4.5s` (with subtle ambient shimmer) → `0.4s` smooth crossfade → hold Page 2 steady for `4.5s` → `0.4s` smooth crossfade back to Page 1.
- **Frame Rate:** `15–20 fps` (steady hold periods leverage APNG frame delay durations so idle hold frames encode with near-zero extra bytes!).
- **Primary Format:** **Animated PNG (`.apng`)** — lossless crisp typography, exact 32-bit RGBA alpha transparency, zero external encoder binaries (encoded natively in C++ over `zlib`, using `APNG_DISPOSE_OP_BACKGROUND` + `APNG_BLEND_OP_SOURCE` to prevent alpha buildup across frames). VPX 10.9 decodes 32-bit RGBA `.apng` smoothly via FFmpeg with zero errors or halos.
  - Output filename: `<TableDir>\medias\(HighScores) <TableFolderName>.apng` *(fixed stable filename required — VPX 10.9's `table-catalog.cache` logs a `ShowMessage` error if a previously cached filename disappears between sessions, and Windows FFmpeg locks open files while playing).*

---

## 3. Frontend Theme Integration & F12 Controls

### 3.1 Upgrade-Safe Reference Theme (`base-highscores`)
- Ship a ready-to-use custom copy of VPX 10.9's bundled `base` theme (matching **`10.9.0-7546+`**, including theme-driven `display: Backglass`, `display: ScoreView`, and `display: Topper` ancillary outputs) under `<Frontend.ThemeFolders>\base-highscores\` (and included in community release packages):
  - `layout-9x16.yaml` (portrait cabinet default)
  - `layout-21x9.yaml` (desktop / landscape / VR default)
  - Copied `overlay-21x9.webm` asset from `base` so the custom theme is completely self-contained.
- **Strict Safety Rule:** Never modify VPX's bundled themes inside `VPinballX-10.9.0-xxxx\assets\frontend\`.

### 3.2 Tagged YAML Sync for Any Active Custom Theme
Because VPX 10.9's frontend positions media slots via `layout-*.yaml` rather than a live runtime rect API, the plugin bridges F12 placement settings cleanly to the active custom theme:
1. Resolve the active theme (`Frontend.Theme`) and user theme roots (`Frontend.ThemeFolders`) from `VPinballX.ini`.
2. Confirm the active theme folder resides inside a user `Frontend.ThemeFolders` path (if the user is currently on a bundled read-only theme inside `assets\frontend\`, skip YAML edits and log a clear hint to select `base-highscores` or another custom theme).
3. Discover custom theme layout files dynamically, matching VPX's `FrontendTheme::SelectBestVariant` semantics:
   - Scan for any `layout-<W>x<H>.yaml` files (positive integers `W`, `H`), deriving `canvas_aspect = W / H` directly from the filename and classifying each file as **Portrait** (`W < H`, e.g., `layout-9x16.yaml`) or **Landscape** (`W >= H`, e.g., `layout-16x9.yaml`, `layout-21x9.yaml`).
   - Fall back to unsuffixed `layout.yaml` **only** when zero `layout-<W>x<H>.yaml` variants exist in the folder.
4. Manage an explicitly fenced element block inside each targeted layout file:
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
5. **Orientation-Isolated Atomic Sync:**
   - Moving Portrait sliders (`PosX`, `PosY`, `Scale`) updates **only** portrait `layout-<W>x<H>.yaml` files, leaving landscape files (including any manual YAML edits) completely untouched.
   - Moving Landscape sliders (`LandscapePosX`, `LandscapePosY`, `LandscapeScale`) updates **only** landscape `layout-<W>x<H>.yaml` files, leaving portrait files completely untouched.
   - Toggling `ShowInAttract` updates only the `attract: true/false` property inside existing fenced blocks across layouts without clobbering custom or untouched `rect:` values (inserting the full block if absent).
   - If a targeted custom theme layout has no fenced block yet, insert it just before the `wheel` or `hint-bar` element.
6. Changes take effect automatically when returning from a table to the frontend (since VPX initializes a fresh `FrontendUI` session on table exit) or on frontend restart.

### 3.3 F12 / Plugins Menu Settings (`[Plugin.HighScoreCards]`)
All settings and actions are registered via VPX 10.9's native `PagedUIPlugin.h` sheet API (`id = "settings"`, `isRoot = 1`) so they appear natively in both the in-game **F12 → Plugins** menu and the frontend **Plugins** tab, persisted in `VPinballX.ini` (with per-table overrides in `<Table>.ini` supported for `Style`, `BackgroundOpacity`, `HighlightInitials`, and `EnableForTable`, while theme layout controls carry `PAGEDUI_ITEMF_GLOBAL_ONLY`):

| Setting / Action Key | Type | Scope | Range / Values | Default | Behavior |
| --- | --- | --- | --- | --- | --- |
| `Style` | Enum | Per-table or Global | `0 = FloatingHUD`, `1 = TranslucentDMD` | `0` (`FloatingHUD`) | Visual style used for the table's generated card (supports VPX table overrides). |
| `BackgroundOpacity` | Int Slider | Per-table or Global | `0` – `100` (%) | `65` | Controls HUD feathered scrim peak alpha or DMD smoked-glass backdrop alpha (`0` = transparent, `100` = solid). |
| `HighlightInitials` | String | Per-table or Global | Comma-separated (e.g. `ACE`) | `""` | Optional personal initials highlight (disabled when empty). |
| `EnableForTable` | Bool | Per-table (In-Game visible; hidden in Frontend) | `false` / `true` | `true` | When `false`, skips generation and auto-removes that table's `(HighScores) <Table>.apng` + cache entry on exit; re-enabling auto-regenerates it. |
| `PosX` | Int Slider | Theme-Global (`GLOBAL_ONLY`, Frontend Portrait active) | `0` – `100` (%) | `50` (`0.50`) | Horizontal center of the HighScore card for **Portrait** layouts (`50%` = dead center); hidden when Landscape is active. Syncs portrait `layout-*.yaml` only. |
| `PosY` | Int Slider | Theme-Global (`GLOBAL_ONLY`, Frontend Portrait active) | `0` – `100` (%) | `50` (`0.50`) | Vertical center of the HighScore card for **Portrait** layouts (`50%` = dead center); hidden when Landscape is active. Syncs portrait `layout-*.yaml` only. |
| `Scale` | Int Slider | Theme-Global (`GLOBAL_ONLY`, Frontend Portrait active) | `10` – `200` (%) | `140` | Uniform aspect-exact card scale for **Portrait** layouts (`140%` default = 70% of 9:16 width, `200%` = 100% width); hidden when Landscape is active. |
| `LandscapePosX` | Int Slider | Theme-Global (`GLOBAL_ONLY`, Frontend Landscape active) | `0` – `100` (%) | `50` (`0.50`) | Horizontal center of the HighScore card for **Landscape (Desktop & VR)** layouts; hidden when Portrait is active. Syncs landscape `layout-*.yaml` only. |
| `LandscapePosY` | Int Slider | Theme-Global (`GLOBAL_ONLY`, Frontend Landscape active) | `0` – `100` (%) | `38` (`0.38`) | Vertical center of the HighScore card for **Landscape (Desktop & VR)** layouts (`38%` centers above the bottom wheel); hidden when Portrait is active. |
| `LandscapeScale` | Int Slider | Theme-Global (`GLOBAL_ONLY`, Frontend Landscape active) | `10` – `200` (%) | `95` | Uniform aspect-exact card scale for **Landscape (Desktop & VR)** layouts (`95%` default fits cleanly inside the `21:9` playfield strip); hidden when Portrait is active. |
| `ShowInAttract` | Bool | Theme-Global (`GLOBAL_ONLY`, Frontend Only) | `false` / `true` | `true` | Updates `attract: true/false` on the HighScores element for Jukebox/Attract mode without overwriting layout rects. |
| `Regenerate Missing Only` | Action | Frontend Only | `PAGEDUI_ITEM_ACTION` | — | Background batch generating cards only for tables in `Frontend.TableFolders` with no existing `(HighScores)` file. |
| `Batch Regenerate All` | Action | Frontend Only | `PAGEDUI_ITEM_ACTION` | — | Background batch overwriting all enabled `(HighScores)` animations across `Frontend.TableFolders` with explicit warning: ***"WARNING: Overwrites all existing `(HighScores)` animations across your table library."*** |
| `Cancel Batch` | Action | Frontend Only (while running) | `PAGEDUI_ITEM_ACTION` | — | Cleanly cancels a running background batch after the active table and persists completed `state_cache.json` entries. |
| `Regenerate This Table Now` | Action | In-Game Only | `PAGEDUI_ITEM_ACTION` | — | Forces immediate re-extraction & render for the active table even if scores/settings are unchanged. |

### 3.4 Context-Aware Frontend vs. In-Game F12 Menus (`PagedUIPlugin.h`)
VPX 10.9's native `PagedUIPlugin.h` API re-enumerates sheet items dynamically and supports `PAGEDUI_ITEMF_GLOBAL_ONLY`, `PAGEDUI_ITEM_INFO`, `PAGEDUI_ITEM_ACTION`, `PAGEDUI_ITEM_SUBPAGE`, and `RequestSheetRefresh`. Because `OnGameStart:1` reports an empty `VPXTableInfo::path` in the Frontend and the active `.vpx` path during gameplay, the plugin dynamically presents **two purpose-built menus**:

- **Frontend Menu (Global Defaults & Library Management):**
  - Header banner (`PAGEDUI_ITEM_INFO`): explicitly states *"Global HighScore Cards defaults & frontend theme layout (applies across your library)."*
  - **Default Card Appearance (Global):** `Style`, `BackgroundOpacity`, `HighlightInitials` (with `EnableForTable` kept `PAGEDUI_ITEMF_HIDDEN` so host storage remains consistent).
  - **Frontend Overlay Layout (Theme-Global — Auto-Detected Active Orientation):** Displays the auto-detected active layout target (e.g., `Active layout: Portrait (layout-9x16.yaml)` on Cabinet, or `Active layout: Landscape (layout-21x9.yaml)` in Desktop/VR) plus a restart notice, followed by a single clean set of `Card Center X`, `Card Center Y`, `Card Scale`, and `Show in Attract Mode` controls (all `PAGEDUI_ITEMF_GLOBAL_ONLY`). The inactive orientation's 3 keys stay declared with `PAGEDUI_ITEMF_HIDDEN` so VPX persists both Portrait and Landscape coordinates independently in `VPinballX.ini`.
  - **Library Actions (Frontend Only):**
    - `Regenerate Missing Only` (`PAGEDUI_ITEM_ACTION`) — generates cards only for tables with no `(HighScores)` file yet (safe after adding new tables; respects per-table `EnableForTable = 0`).
    - `Batch Regenerate All` (`PAGEDUI_ITEM_ACTION`) — overwrites all enabled `(HighScores)` animations across `Frontend.TableFolders` (explicit overwrite warning).
    - While a batch runs, `RunOnMainThread` → `RequestSheetRefresh` dynamically updates a live progress line (e.g., *"Generating 42 / 115: Medieval Madness..."*) and exposes a **`Cancel Batch`** action button. Clean cancellation and thread join occur automatically on `PluginUnload`.
- **In-Game Menu (Current Table Focus — Per-Table Only):**
  - Header banner (`PAGEDUI_ITEM_INFO`): *"Card settings for `<TableName>`. Save as **Table Override** for per-table style/opacity, or **Global** for defaults. Frontend layout position is configured in the Frontend Plugins menu."*
  - **This Table Appearance (Supports Table Override):** `EnableForTable` (bool, default `true` — when disabled, skips generation and auto-removes the table's existing `(HighScores) <TableName>.apng` and cache entry cleanly on exit; re-enabling auto-regenerates it), `Style`, `BackgroundOpacity`, `HighlightInitials`.
  - **This Table Actions:** `Regenerate This Table Now` (`PAGEDUI_ITEM_ACTION` — forces immediate re-extraction & render even if scores did not change).
  - Global theme placement (`PosX`/`PosY`/`Scale`, `LandscapePosX`/`LandscapePosY`/`LandscapeScale`, `ShowInAttract`) is kept **Frontend-only** so the In-Game F12 menu stays strictly focused on table-specific settings (per-table position override remains a future enhancement per Section 3.6).

### 3.5 Center-Based Aspect-Matched Theme Geometry & Desktop vs. VR Audit
- Because VPX 10.9's `FrontendUI::UpdateTheme()` only re-parses `layout-*.yaml` on Frontend reload/restart and external Win32 overlays cannot reliably composite above fullscreen NVIDIA OpenGL playfield scanout, the plugin keeps frontend placement simple and predictable:
  - **Portrait (`aspect < 1.0`, e.g., `layout-9x16.yaml`):** `PosX` / `PosY` (`50% / 50%` default) and `Scale` (`140%` default; `w = 0.50 * scale`, `h = w * (aspect / (16/9))`, so `200%` = full portrait width with zero `fit: contain` slack).
  - **Landscape (`aspect >= 1.0`, e.g., `layout-16x9.yaml` / `layout-21x9.yaml`):** `LandscapePosX` / `LandscapePosY` (`50% / 38%` default) and `LandscapeScale` (`95%` default; `h = 0.32 * scale`, `w = h * ((16/9) / aspect)`). On `base-highscores/layout-21x9.yaml`, the default computes `[0.384, 0.228, 0.232, 0.304]`, fitting cleanly inside the `0.236`-wide center playfield strip above the bottom wheel.
- **Desktop vs. VR Frontend Finding (Verified against `vpinball/vpinball@60138bc76`):**
  - `VRDevice.cpp` (`m_uiSurfaceWidth = max(m_eyeWidth, 1280)`, `m_uiSurfaceHeight = width * 9 / 16`) and `LiveUI.cpp` lay out VPX 10.9's VR Frontend on a fixed **`16:9` virtual panel**, matching a standard `16:9` Desktop monitor.
  - `FrontendTheme::SelectLayoutFile()` selects strictly by aspect ratio (`layout-<W>x<H>.yaml`, falling back to `layout.yaml` only when no ratio variants exist) and has no VR-specific filename suffix—so Desktop `16:9` and VR always resolve to the same landscape layout file (`layout-21x9.yaml` in `base-highscores`, center-cropped cleanly onto `16:9`).
  - Orientation auto-detection uses `VPXPluginAPI::GetActiveViewSetup()` (`viewportRotation` 90°/270° → Portrait on rotated cabinets; `0°` in VR and Desktop) with a `VPinballX.ini` `[Player]` `PlayfieldWidth < PlayfieldHeight` fallback for native Windows-portrait monitors. Edge-case setups can always edit their custom theme's `layout-*.yaml` directly without the plugin overwriting the other orientation.

### 3.6 Per-Table Position Override (Future Exploration)
- **Current Constraint:** VPX 10.9's `layout-*.yaml` specifies a single global `rect: [x, y, w, h]` for `table-type:HighScores` shared by every table using that theme. By contrast, `Style`, `BackgroundOpacity`, `HighlightInitials`, and `EnableForTable` naturally support per-table overrides via `<Table>.ini` because they are baked into each table's own `(HighScores) <Table>.apng`.
- **Potential Approach:** Rather than altering VPX's theme engine, per-table positioning could be implemented purely inside the generated `.apng` by giving the theme a wider/taller transparent container slot (e.g., `rect: [0.0, 0.12, 1.0, 0.62]` or full playfield `rect: [0.0, 0.0, 1.0, 1.0]`) and positioning the rendered card inside that transparent canvas according to per-table `TablePosX` / `TablePosY` / `TableScale` overrides (empty RGBA `0,0,0,0` regions compress to near-zero bytes in PNG/zlib, though GPU texture memory increases modestly). The lightweight `960 × 540` theme-positioned mode remains the default baseline.

---

## 4. Score Extraction Scope & Edge Cases

All extractors operate **strictly read-only** and produce a normalized internal `HighScoreData` model:
- `table_name`, `source_type` (`PinMAME` | `VPReg`), `rom_name` (if applicable)
- `high_scores`: ordered list of `{label, initials, score_formatted, score_numeric, is_grand_champion}`
- `mode_champions`: ordered list of `{label, initials, value_formatted}` (capped to top 5 for Page 2)
- `is_hstd_only`: boolean (true when table has only a single score with no initials)

### 4.1 Extraction Sources & Resolution Rules

1. **PinMAME NVRAM (`.nv`) via VPX Bundled `memmaps`:**
   - Dynamically locate `<ActiveVPXDir>\plugins\pinmame\memmaps\` (`index.json`, `platforms\`, `maps\`) at runtime so map updates shipped with future VPX 10.9 builds are picked up automatically.
   - Support all encodings used across real tables (`bcd`, `ch`, `int`, plus standard `pinball-memory-maps` attributes: `packed`, `endian`, `nibble`, `scale`, `suffix`, `mask`, `offsets`, `length`, `char_map`, `default_value`).
   - Format numeric scores with locale-consistent thousands separators (e.g., `1,248,590,000`) and preserve non-numeric/unit suffixes (e.g., `12 LOOPS`, `45 SEC`) on Mode Champions.

2. **Local Clone Aliases & Custom Maps Override Layer:**
   - Load `rom_aliases.json` from the plugin folder before failing a lookup (e.g., `quicksic` → `quicksil`).
   - Load optional custom map definitions from `custom_maps\<rom>.json` inside the plugin folder for verified unmapped classics (e.g., `trucksp3` / *Truck Stop* Bally 6803 once verified against a local fixture).

3. **Multi-`.nv` Table Folders (e.g., *Twilight Zone*: `tz_94ch.nv` & `tz_94h.nv`):**
   - When multiple `.nv` files exist in `<TableDir>\pinmame\nvram\`:
     1. If the active ROM name is known from the just-ended session, prefer `<active_rom>.nv`.
     2. Otherwise, filter to `.nv` files that resolve to a valid memory map (via bundled `memmaps`, `rom_aliases.json`, or `custom_maps\`) and select the one with the **newest filesystem modification timestamp (`mtime`)**.

4. **Non-ROM / Original Tables (`user\VPReg.ini`):**
   - Scan `<TableDir>\user\VPReg.ini` sections for `HighScoreN` / `HighScoreNName` key pairs (case-insensitive, plus safe handling of `GrandChampion` / `GCScore` / `GCName` if present).
   - **Sort entries descending by numeric score** (essential because some original table scripts write slots out of order, e.g. *Darkest Dungeon* where `HighScore4 < HighScore5`).
   - Ignore blank/zero-score placeholder rows if valid nonzero scores exist.

5. **Stern Spike 1 & Spike 2 NVRAM (`S1ST` / `S1NV` containers via VPX PinMAME or VPMU):**
   - Directly parses the read-only `S1ST` (wrapping `S1NV`) or bare `S1NV` virtual filesystem without requiring VPMU at runtime.
   - Selects the newest valid `/data/nv/<game>/LKRAM/<seq>` snapshot (falling back to older rotating snapshots if the newest fails validation), walks `NFI2` → `NSEC (0x990324DE)` → `NMEM (0xEE0420DD)`, validates known record strides (`40` bytes for Spike 1, `96` bytes for Spike 2) and 16-bit 1's-complement checksums (`~sum & 0xFFFF`), and extracts `Grand Champion` + `High Scores #1–#4` (enforcing monotonic descending order so shorter leaderboards never leak mode-champion slots).
   - Mode Champions are omitted (1-page card) since Spike `.nv` files do not store mode label strings.
   - Truncated/corrupt containers, unknown strides, or missing `0xEE0420DD` chunks skip gracefully as `SkippedSpike`.
   - Central path resolution also checks `[Plugin.VPMU] PinMAMEPath`, `RefreshActiveRomHint()` accepts both `pinmame` and `vpmu` controller namespaces, and `OnGameEnd` uses a wider settle window (up to `900 ms`, still exiting early after 2 stable polls) when a Spike `.nv` is tracked.

6. **Centrally Stored PinMAME / VPMU NVRAM & Shared `VPReg.ini` (Self-Contained Table Folders):**
   - **Resolution order (matching upstream VPX 10.9 `PinMAMEPlugin.cpp`, VPMU, & `FileLocator.cpp`):**
     1. Table-local `<TableDir>\pinmame\nvram\` and `<TableDir>\user\VPReg.ini` always take priority.
     2. Central PinMAME / VPMU NVRAM: `[Plugin.PinMAME] PinMAMEPath` and `[Plugin.VPMU] PinMAMEPath` (table `.ini` override first, then `VPinballX.ini`) → `<PinMAMEPath>\nvram` (deduplicated); if `[Plugin.PinMAME] PinMAMEPath` is unset on Windows, dynamically query Visual PinMAME Registry (`HKCU\Software\Freeware\Visual PinMame\globals\nvram_directory`, else registered VPinMAME CLSID install folder or first `rompath` parent + `\nvram`) via `LoadLibraryW(L"advapi32.dll")` so `plugin-highscorecards64.dll` keeps `KERNEL32.dll`-only PE imports.
     3. Central/fallback `VPReg.ini`: `<VPXAppDir>\user\VPReg.ini`.
   - **Strict safety rules (never read another table's scores):**
     - Central NVRAM directories are **only** queried by exact `<rom>.nv` match (from live `CTLPI_CONTROLLERS` ROM hint during gameplay or a previously learned `rom_name` in `state_cache.json`). Unplayed central-NVRAM tables return `SkippedCentralNvram` during batch runs, with clear notices in the Frontend Plugins menu, batch summary/toast, log, and CLI.
     - Shared `VPReg.ini` sections are **only** extracted when identified via `OnGameStart`→`OnGameEnd` section diffing (`DiffChangedVPRegSection`) or a previously cached `vpreg_section` in `state_cache.json`. Unmodified first plays skip cleanly.
   - **Recursive `TableFolders` & Flat-Folder Guard:**
     - Batch enumeration scans `Frontend.TableFolders` recursively (skipping VPX asset subfolders: `medias`, `cache`, `user`, `autosave`, `music`, `altsound`, `altcolor`, `pinmame`, `pupvideos`, `serum`, `vni`, `scripts`, `dmd`).
     - Flat multi-`.vpx` directories (`>1` `.vpx`/`.vpz` directly in one directory) are safely guarded and skipped on both `OnGameEnd` and batch runs to prevent colliding `(HighScores)` media files and VPX 10.9 `TableCatalog::SelectMediaSet` (`matchRank = 0`) bleed-through onto sibling tables.

7. **Graceful Skip Policy (Zero Errors / Zero Broken Files):**
   - **Unsupported/corrupt Stern Spike containers** (unknown stride, failed checksum across all `LKRAM` snapshots, truncated archive): log an `INFO` skip message (`SKIP_SPIKE`) and exit cleanly without writing or deleting anything.
   - **Non-Spike VPMU systems** (CGC, Pedretti, Spooky, American Pinball), **tables with no score file yet**, or **unmapped/corrupt classic `.nv` files**: skip cleanly (`SKIP_UNMAPPED` / `SKIP_NO_SOURCE`) and log concisely.

---

## 5. Plugin Architecture, Toolchain & Runtime Lifecycle

### 5.1 Pure C++20 Shared-Core Architecture
To support clean community distribution with zero runtime dependencies and zero logic duplication, all core parsing and rendering lives in a shared static library linked into both the VPX plugin DLL and the standalone CLI:

```text
VPX-HighScore-Cards-Plugin\
├── CMakeLists.txt
├── docs\
│   ├── SPEC.md                          # This authoritative specification
│   └── concepts\
│       ├── style1_floating_hud.png
│       └── style2_translucent_dmd.png
├── external\                            # VPX MsgPlugin.h / VPXPlugin.h headers (pinned)
├── core\                                # Static lib: highscorecards_core
│   ├── include\hsc\
│   └── src\
│       ├── memmap_loader.cpp            # Bundled VPX memmaps + rom_aliases + custom_maps
│       ├── spike_nvram_extractor.cpp    # Stern Spike 1/2 S1ST/S1NV LKRAM NFI2/NMEM parser
│       ├── nvram_extractor.cpp          # Binary .nv decoding (bcd/ch/int) + Spike & multi-.nv picker
│       ├── vpreg_extractor.cpp          # VPReg.ini parser + descending score sort
│       ├── score_extractor.cpp          # Unified PinMAME -> VPReg extractor
│       ├── content_hash.cpp             # Canonical FIPS 180-4 SHA-256 render-state hash
│       ├── state_cache.cpp              # Persistent AppData state_cache.json (atomic JSON I/O)
│       ├── batch_generator.cpp          # Shared hash-gated single-table & cancellable batch runner
│       ├── font_engine.cpp              # Static FreeType 2.13.3 rasterizer & glyph cache
│       ├── card_renderer.cpp            # Card style dispatcher & debug frame capture
│       ├── renderer_hud.cpp             # Style 1: Minimalist Floating HUD + shimmer/fade frames
│       ├── renderer_dmd.cpp             # Style 2: Translucent Pinball DMD + dot grid/bloom frames
│       ├── apng_encoder.cpp             # Self-contained APNG writer over zlib (sub-rect dedupe)
│       ├── theme_yaml_sync.cpp          # Safe atomic fenced-block updater + VPinballX.ini parser
│       ├── atomic_io.cpp                # Temp file + MoveFileExW(MOVEFILE_REPLACE_EXISTING)
│       └── logger.cpp                   # Rotating file logger + VPX MsgPlugin log sink
├── plugin\                              # Shared lib: plugin-highscorecards64.dll
│   ├── plugin.cfg                       # VPX 10.9 plugin manifest
│   └── src\
│       ├── plugin_main.cpp              # PluginLoad/Unload, Controller ROM hint, worker & batch threads
│       └── paged_ui_sheet.cpp           # Context-aware PagedUIPlugin.h Frontend & In-Game sheet builder
├── cli\                                 # Executable: highscorecards-cli.exe
│   └── src\
│       └── main.cpp                     # Fixture rendering, single-table, dry-run audit, batch regen
├── assets\
│   ├── fonts\                           # Bundled open-licensed .ttf fonts (sans/tabular + pixel/dot)
│   ├── rom_aliases.json                 # Clone aliases (e.g., quicksic -> quicksil)
│   ├── custom_maps\                     # Verified custom maps (e.g., trucksp3.json)
│   └── themes\base-highscores\          # Reference 9:16 + 21:9 upgrade-safe custom theme
├── tests\                               # Copied local .nv / VPReg.ini fixtures + unit tests
└── scripts\
    ├── build.ps1                        # CMake configure & MSVC x64 Release build
    └── deploy.ps1                       # Deploy plugin bundle to AppData & theme (with backups)
```

### 5.2 Build Toolchain & C++ Dependencies
- **Toolchain:** **CMake** + **Visual Studio 2022 Build Tools (`MSVC` x64 `cl.exe`)**, matching upstream VPX 10.9 Windows releases and C ABI cleanly.
- **Dependencies (managed cleanly via CMake `FetchContent` / vendored source):**
  - `nlohmann/json` (header-only, MIT) — `memmaps` & config/cache JSON
  - `FreeType` (FTL/BSD) — high-precision anti-aliased & hinted glyph rasterization for tabular numerals and crisp UI text
  - `zlib` — deflate compression for native APNG `IDAT`/`fdAT` chunks
  - VPX official plugin headers (`MsgPlugin.h`, `VPXPlugin.h`) pinned from VPX 10.9 source

### 5.3 Runtime Deployment Layout (Upgrade-Safe)
Deployed via `scripts\deploy.ps1` to `$HOME\AppData\Roaming\VPinballX\10.9\plugins\HighScoreCards\` (`%APPDATA%\VPinballX\10.9\plugins\HighScoreCards\`):
```text
AppData\Roaming\VPinballX\10.9\plugins\HighScoreCards\
├── plugin.cfg
├── plugin-highscorecards64.dll
├── rom_aliases.json
├── custom_maps\
├── fonts\
├── state_cache.json                     # Per-table content hash cache (kept out of Tables\)
└── highscorecards.log                   # Rotating log (max 2 MB, 1 rotated backup)
```

### 5.4 `OnGameEnd:1` Flush Timing & Async Execution
1. **`OnGameStart:1`:** Record the active table's directory, `.vpx` stem (via `VPXPlugin::GetTableInfo`), and initial mtime/size snapshots of any `.nv` / `VPReg.ini` score files.
2. **`OnGameEnd:1` (Pure ASYNC + Clean Unload Join):**
   - **Engine Flush Timing:** Both PinMAME `.nv` (`~31–32 ms`) and VBScript `VPReg.ini` (`~16 ms`) flush **on the main thread *after* `OnGameEnd:1` returns**. Blocking synchronously inside `OnGameEnd:1` observes stale pre-game files. Because VPX 10.9 unloads and reloads plugins when transitioning from a table back to the Frontend, joining our async worker thread inside `HighScoreCardsPluginUnload()` guarantees both (a) fresh post-flush score reads and (b) atomic `.apng` completion on disk *before* `FrontendUI` initializes (~500–600 ms later).
   - **Settle Poll:** The async worker polls tracked score file mtimes every `15 ms` (up to `300 ms`, or `900 ms` when a Stern Spike `S1ST`/`S1NV` `.nv` is tracked), exiting after 2 consecutive stable polls following a detected change (`~47–64 ms` typical for classic PinMAME) or after `120 ms` (`350 ms` for Spike) if no score file was modified.
   - **Hash-Gated Fast Path:** Extract `HighScoreData` and compute the canonical **render state hash**:
     `Hash(canonical_scores_json + Style + BackgroundOpacity + HighlightInitials + renderer_version)`.
     Compare against `state_cache.json`. If identical and `<TableDir>\medias\(HighScores) <TableFolderName>.apng` exists, return immediately (<1 ms overhead, zero disk writes).
   - **Render Path (Changed):** Render the `.apng` natively in C++ (`~50 ms` for 1-page cards, `~230 ms` for 2-page cards) on the tracked worker thread.
3. **Atomic Writes:** Write to `<TableDir>\medias\.hsc_tmp_<pid>_<seq>_*.apng`, flush (`FlushFileBuffers`), and atomically replace `<TableDir>\medias\(HighScores) <TableFolderName>.apng` via `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)` so VPX's folder watcher never reads a partial image.
4. **Thread Safety & Shutdown:** Track the persistent worker thread cleanly; signal completion and `join()` during `HighScoreCardsPluginUnload()` (while ignoring empty `table_dir` on `OnGameEnd:1` when closing the Frontend shell itself).

### 5.5 Standalone Batch CLI (`highscorecards-cli.exe`)
Linked against the exact same `highscorecards_core.lib` for local fixture testing, visual tuning, and power-user batch runs:
- `highscorecards-cli.exe --table "<TableDir>" [--style hud|dmd] [--opacity 65] [--force]`
- `highscorecards-cli.exe --library "C:\Virtual Pinball X\Tables" [--dry-run] [--force] [--style hud|dmd] [--opacity 65]`
- `highscorecards-cli.exe --fixture "<FixtureDir>" --out "<OutFile>"` (fast visual iteration during development without touching live tables)
