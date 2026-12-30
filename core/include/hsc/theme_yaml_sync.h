#pragma once

#include "hsc/types.h"

#include <filesystem>
#include <string>
#include <vector>

namespace hsc {

struct FrontendThemeInfo {
    std::string active_theme;
    std::vector<std::filesystem::path> theme_folders;
    std::vector<std::filesystem::path> table_folders;
    std::filesystem::path last_table;
};

struct PlayerDisplayInfo {
    int playfield_width = 0;
    int playfield_height = 0;
    int vr_mode = 0;
};

struct DiscoveredThemeLayout {
    std::filesystem::path path;
    std::string filename;
    float aspect = 0.0f;      // W / H for layout-WxH.yaml; <= 0 for unsuffixed fallback layout.yaml
    bool is_fallback = false; // true for unsuffixed layout.yaml (only returned when no layout-WxH.yaml exist)
    bool is_portrait = true;  // true when aspect < 1.0 (for suffixed variants)
};

// Reads [Frontend] Theme, ThemeFolders, TableFolders, and LastTable from VPinballX.ini.
bool ReadVpxIniFrontendTheme(
    const std::filesystem::path& vpinballx_ini,
    FrontendThemeInfo& out_info,
    std::string& error_out);

// Reads [Player] PlayfieldWidth/PlayfieldHeight (fallback Width/Height) and VRMode from VPinballX.ini.
bool ReadVpxIniPlayerDisplayInfo(
    const std::filesystem::path& vpinballx_ini,
    PlayerDisplayInfo& out_info,
    std::string& error_out);

// Detects whether the active VPX Frontend session uses a Portrait or Landscape layout.
// - viewport_rotation_deg near 90° or 270° -> Portrait (e.g. Cabinet on landscape monitor)
// - otherwise, if vr_mode != 1 and playfield_width < playfield_height -> Portrait (native portrait monitor)
// - otherwise -> Landscape (Desktop 16:9 / 21:9 or VR 16:9 virtual panel)
LayoutOrientation DetectActiveLayoutOrientation(
    float viewport_rotation_deg,
    int playfield_width,
    int playfield_height,
    int vr_mode);

// Discovers layout-*.yaml variants in a custom theme folder, matching VPX FrontendTheme rules:
// - layout-<W>x<H>.yaml (positive integers W, H) with aspect = W / H, sorted by filename.
// - Unsuffixed layout.yaml is included ONLY when zero layout-<W>x<H>.yaml variants exist.
std::vector<DiscoveredThemeLayout> DiscoverThemeLayouts(
    const std::filesystem::path& theme_dir);

// Returns a concise user-facing description of the active layout target, e.g.
// "Portrait (layout-9x16.yaml)" or "Landscape (layout-21x9.yaml)".
std::string DescribeActiveThemeLayout(
    const std::filesystem::path& vpx_pref_dir,
    const std::filesystem::path& vpx_app_dir,
    LayoutOrientation orientation);

// Checks a table's local <Table>.ini (if present) for `[Plugin.HighScoreCards] EnableForTable`.
// Returns false only if explicitly disabled (0 / false); defaults to true.
bool ReadTableEnableForTableOverride(const std::filesystem::path& table_dir);

struct NormalizedRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

// Computes the exact aspect-matched [x, y, w, h] rect for a 16:9 HighScore card
// centered at (placement.center_x, placement.center_y) with uniform placement.scale_pct (10..200)
// on a frontend canvas with aspect ratio `canvas_aspect` (e.g., 9/16, 16/9, or 21/9).
NormalizedRect ComputeCardThemeRect(
    const LayoutPlacement& placement,
    float canvas_aspect = 9.0f / 16.0f);

// Updates or inserts the fenced `# BEGIN HighScoreCards` ... `# END HighScoreCards` block
// in YAML text, preserving all surrounding comments and elements.
std::string UpdateHighScoreBlockInYamlText(
    const std::string& yaml_text,
    const LayoutPlacement& placement,
    bool show_in_attract,
    float canvas_aspect = 9.0f / 16.0f);

// Updates only the `attract: true/false` property inside an existing fenced HighScoreCards block
// (preserving any existing rect unchanged), or inserts a full block using `fallback_placement` if absent.
std::string UpdateHighScoreAttractInYamlText(
    const std::string& yaml_text,
    bool show_in_attract,
    const LayoutPlacement& fallback_placement,
    float canvas_aspect = 9.0f / 16.0f);

// Checks that the active theme resides under a user Frontend.ThemeFolders directory
// (strictly refusing bundled assets\frontend\ themes), discovers layout-<W>x<H>.yaml
// (or fallback layout.yaml), and atomically syncs only the files matching `scope`.
bool SyncActiveCustomThemeYaml(
    const std::filesystem::path& vpx_pref_dir,
    const std::filesystem::path& vpx_app_dir,
    const ThemeSyncConfig& cfg,
    ThemeSyncScope scope,
    std::string& status_message);

// Convenience overload syncing all scopes (Portrait, Landscape, Attract).
bool SyncActiveCustomThemeYaml(
    const std::filesystem::path& vpx_pref_dir,
    const std::filesystem::path& vpx_app_dir,
    const ThemeSyncConfig& cfg,
    std::string& status_message);

} // namespace hsc
