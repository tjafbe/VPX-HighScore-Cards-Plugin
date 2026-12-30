#include "hsc/theme_yaml_sync.h"
#include "hsc/atomic_io.h"
#include "hsc/path_utf8.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <optional>
#include <sstream>

namespace hsc {

namespace {

constexpr const char* kBeginMarker = "# BEGIN HighScoreCards";
constexpr const char* kEndMarker = "# END HighScoreCards";

std::string Trim(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

bool IsSubpathCaseInsensitive(const std::filesystem::path& child, const std::filesystem::path& parent) {
    std::error_code ec1, ec2;
    auto c = std::filesystem::weakly_canonical(child, ec1);
    auto p = std::filesystem::weakly_canonical(parent, ec2);
    if (ec1) c = child.lexically_normal();
    if (ec2) p = parent.lexically_normal();

    std::wstring cw = c.wstring();
    std::wstring pw = p.wstring();
    std::transform(cw.begin(), cw.end(), cw.begin(), [](wchar_t ch) { return ch == L'/' ? L'\\' : static_cast<wchar_t>(towlower(ch)); });
    std::transform(pw.begin(), pw.end(), pw.begin(), [](wchar_t ch) { return ch == L'/' ? L'\\' : static_cast<wchar_t>(towlower(ch)); });

    while (!pw.empty() && pw.back() == L'\\') pw.pop_back();
    if (pw.empty() || cw.size() < pw.size()) return false;
    if (cw.compare(0, pw.size(), pw) != 0) return false;
    return cw.size() == pw.size() || cw[pw.size()] == L'\\';
}

std::string FormatFloat(float v) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3) << v;
    return oss.str();
}

std::string BuildFencedBlock(
    const LayoutPlacement& placement,
    bool show_in_attract,
    float canvas_aspect,
    const std::string& indent,
    const std::string& eol)
{
    const NormalizedRect r = ComputeCardThemeRect(placement, canvas_aspect);

    std::ostringstream oss;
    oss << indent << kBeginMarker << eol
        << indent << "- type: media" << eol
        << indent << "  rect: [" << FormatFloat(r.x) << ", " << FormatFloat(r.y) << ", " << FormatFloat(r.w) << ", " << FormatFloat(r.h) << "]" << eol
        << indent << "  attract: " << (show_in_attract ? "true" : "false") << eol
        << indent << "  source: table-type:HighScores" << eol
        << indent << "  fit: contain" << eol
        << indent << "  start-trigger: show" << eol
        << indent << "  stop-trigger: none" << eol
        << indent << kEndMarker;
    return oss.str();
}

bool ParsePositiveIntStrict(std::string_view sv, int& out_val) {
    if (sv.empty() || sv.size() > 6) return false;
    int val = 0;
    for (char ch : sv) {
        if (ch < '0' || ch > '9') return false;
        val = val * 10 + (ch - '0');
    }
    if (val <= 0) return false;
    out_val = val;
    return true;
}

bool ParseLayoutAspectSuffix(std::string_view lower_stem, float& out_aspect) {
    constexpr std::string_view kPrefix = "layout-";
    if (lower_stem.size() <= kPrefix.size() || lower_stem.substr(0, kPrefix.size()) != kPrefix) {
        return false;
    }
    const std::string_view suffix = lower_stem.substr(kPrefix.size());
    const size_t x_pos = suffix.find('x');
    if (x_pos == std::string_view::npos || suffix.find('x', x_pos + 1) != std::string_view::npos) {
        return false;
    }
    int w = 0;
    int h = 0;
    if (!ParsePositiveIntStrict(suffix.substr(0, x_pos), w) ||
        !ParsePositiveIntStrict(suffix.substr(x_pos + 1), h)) {
        return false;
    }
    out_aspect = static_cast<float>(w) / static_cast<float>(h);
    return true;
}

std::vector<std::string> SplitYamlLines(const std::string& yaml_text) {
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos <= yaml_text.size()) {
        const size_t nl = yaml_text.find('\n', pos);
        if (nl == std::string::npos) {
            std::string s = yaml_text.substr(pos);
            if (!s.empty() && s.back() == '\r') s.pop_back();
            lines.push_back(std::move(s));
            break;
        }
        std::string s = yaml_text.substr(pos, nl - pos);
        if (!s.empty() && s.back() == '\r') s.pop_back();
        lines.push_back(std::move(s));
        pos = nl + 1;
    }
    return lines;
}

std::string JoinYamlLines(const std::vector<std::string>& lines, const std::string& eol) {
    std::ostringstream oss;
    for (size_t i = 0; i < lines.size(); ++i) {
        oss << lines[i];
        if (i + 1 < lines.size()) {
            oss << eol;
        }
    }
    return oss.str();
}

enum class ActiveThemeResolveStatus {
    Ok,
    MissingIni,
    NoActiveTheme,
    BundledReadOnly,
    NotInThemeFolders
};

ActiveThemeResolveStatus ResolveActiveCustomThemeDir(
    const std::filesystem::path& vpx_pref_dir,
    const std::filesystem::path& vpx_app_dir,
    FrontendThemeInfo& out_info,
    std::filesystem::path& out_theme_dir,
    std::string& out_detail)
{
    out_theme_dir.clear();
    out_detail.clear();

    const std::filesystem::path ini_path = vpx_pref_dir / "VPinballX.ini";
    std::string err;
    if (!ReadVpxIniFrontendTheme(ini_path, out_info, err)) {
        out_detail = err;
        return ActiveThemeResolveStatus::MissingIni;
    }

    if (out_info.active_theme.empty()) {
        out_detail = "Frontend.Theme is not set in VPinballX.ini";
        return ActiveThemeResolveStatus::NoActiveTheme;
    }

    const std::filesystem::path bundled_root = vpx_app_dir / "assets" / "frontend";
    for (const auto& folder : out_info.theme_folders) {
        const std::filesystem::path candidate = folder / out_info.active_theme;
        std::error_code ec;
        if (std::filesystem::is_directory(candidate, ec)) {
            if (!vpx_app_dir.empty() && IsSubpathCaseInsensitive(candidate, bundled_root)) {
                out_detail = "active theme '" + out_info.active_theme + "' is inside bundled assets\\frontend\\. Select 'base-highscores' or another custom theme.";
                return ActiveThemeResolveStatus::BundledReadOnly;
            }
            if (IsSubpathCaseInsensitive(candidate, folder)) {
                out_theme_dir = candidate;
                return ActiveThemeResolveStatus::Ok;
            }
        }
    }

    out_detail = "active theme '" + out_info.active_theme + "' is not in user Frontend.ThemeFolders (bundled themes are read-only; select 'base-highscores').";
    return ActiveThemeResolveStatus::NotInThemeFolders;
}

} // namespace

NormalizedRect ComputeCardThemeRect(const LayoutPlacement& placement, float canvas_aspect) {
    constexpr float kCardAspect = 16.0f / 9.0f;
    const float safe_aspect = (canvas_aspect > 0.05f) ? canvas_aspect : (9.0f / 16.0f);
    const float cx = std::clamp(placement.center_x, 0.0f, 1.0f);
    const float cy = std::clamp(placement.center_y, 0.0f, 1.0f);
    const float scale = static_cast<float>(std::clamp(placement.scale_pct, 10, 200)) / 100.0f;

    // Uniform aspect-matched sizing so `fit: contain` has zero letterboxing slack and
    // (center_x, center_y) = (0.50, 0.50) places the visual center dead-center on screen.
    // - Portrait canvases (aspect < 1.0, e.g. 9:16): 100% -> 50% canvas width, 200% -> 100% width.
    // - Landscape canvases (aspect >= 1.0, e.g. 16:9 / 21:9): 100% -> 32% canvas height, 200% -> 64% height.
    float w = 0.0f;
    float h = 0.0f;
    if (safe_aspect < 1.0f) {
        w = 0.50f * scale;
        h = w * (safe_aspect / kCardAspect);
    } else {
        h = 0.32f * scale;
        w = h * (kCardAspect / safe_aspect);
    }

    NormalizedRect out;
    out.w = w;
    out.h = h;
    out.x = cx - w * 0.5f;
    out.y = cy - h * 0.5f;
    return out;
}

bool ReadVpxIniFrontendTheme(
    const std::filesystem::path& vpinballx_ini,
    FrontendThemeInfo& out_info,
    std::string& error_out)
{
    error_out.clear();
    out_info = {};

    std::ifstream ifs(vpinballx_ini);
    if (!ifs) {
        error_out = "Unable to open VPinballX.ini: " + PathToUtf8(vpinballx_ini);
        return false;
    }

    bool in_frontend = false;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = Trim(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        if (t.front() == '[' && t.back() == ']') {
            in_frontend = (ToLowerAscii(Trim(t.substr(1, t.size() - 2))) == "frontend");
            continue;
        }
        if (!in_frontend) continue;

        const size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = ToLowerAscii(Trim(t.substr(0, eq)));
        const std::string val = Trim(t.substr(eq + 1));

        if (key == "theme") {
            out_info.active_theme = val;
        } else if (key == "lasttable" && !val.empty()) {
            out_info.last_table = PathFromUtf8OrNative(val);
        } else if ((key == "themefolders" || key == "tablefolders") && !val.empty()) {
            auto& dst = (key == "themefolders") ? out_info.theme_folders : out_info.table_folders;
            // VPX separates multiple folder entries with ';' (or '|')
            std::string cur;
            for (char ch : val) {
                if (ch == ';' || ch == '|') {
                    const std::string p = Trim(cur);
                    if (!p.empty()) dst.push_back(PathFromUtf8OrNative(p));
                    cur.clear();
                } else {
                    cur.push_back(ch);
                }
            }
            const std::string p = Trim(cur);
            if (!p.empty()) dst.push_back(PathFromUtf8OrNative(p));
        }
    }

    return true;
}

bool ReadVpxIniPlayerDisplayInfo(
    const std::filesystem::path& vpinballx_ini,
    PlayerDisplayInfo& out_info,
    std::string& error_out)
{
    error_out.clear();
    out_info = {};

    std::ifstream ifs(vpinballx_ini);
    if (!ifs) {
        error_out = "Unable to open VPinballX.ini: " + PathToUtf8(vpinballx_ini);
        return false;
    }

    int fallback_w = 0;
    int fallback_h = 0;
    bool in_player = false;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = Trim(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        if (t.front() == '[' && t.back() == ']') {
            in_player = (ToLowerAscii(Trim(t.substr(1, t.size() - 2))) == "player");
            continue;
        }
        if (!in_player) continue;

        const size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = ToLowerAscii(Trim(t.substr(0, eq)));
        const std::string val = Trim(t.substr(eq + 1));
        if (val.empty()) continue;

        try {
            if (key == "playfieldwidth") {
                out_info.playfield_width = std::stoi(val);
            } else if (key == "playfieldheight") {
                out_info.playfield_height = std::stoi(val);
            } else if (key == "width") {
                fallback_w = std::stoi(val);
            } else if (key == "height") {
                fallback_h = std::stoi(val);
            } else if (key == "vrmode") {
                out_info.vr_mode = std::stoi(val);
            }
        } catch (...) {
            // Ignore malformed numeric values
        }
    }

    if (out_info.playfield_width <= 0) out_info.playfield_width = fallback_w;
    if (out_info.playfield_height <= 0) out_info.playfield_height = fallback_h;
    return true;
}

LayoutOrientation DetectActiveLayoutOrientation(
    float viewport_rotation_deg,
    int playfield_width,
    int playfield_height,
    int vr_mode)
{
    float norm = std::fmod(viewport_rotation_deg, 360.0f);
    if (norm < 0.0f) norm += 360.0f;
    // Cabinet mode on a landscape display rotates the playfield UI by 90° or 270°.
    // VPX forces viewportRotation = 0° in VR mode (STEREO_VR).
    if (std::fabs(norm - 90.0f) < 1.0f || std::fabs(norm - 270.0f) < 1.0f) {
        return LayoutOrientation::Portrait;
    }
    // Native Windows-portrait monitor (no rotation applied by VPX, non-VR):
    if (vr_mode != 1 && playfield_width > 0 && playfield_height > 0 && playfield_width < playfield_height) {
        return LayoutOrientation::Portrait;
    }
    return LayoutOrientation::Landscape;
}

std::vector<DiscoveredThemeLayout> DiscoverThemeLayouts(const std::filesystem::path& theme_dir) {
    std::vector<DiscoveredThemeLayout> variants;
    std::optional<DiscoveredThemeLayout> fallback;

    std::error_code ec;
    if (!std::filesystem::is_directory(theme_dir, ec)) {
        return variants;
    }

    for (const auto& entry : std::filesystem::directory_iterator(theme_dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const auto& path = entry.path();
        if (ToLowerAscii(PathToUtf8(path.extension())) != ".yaml") continue;

        const std::string stem_lower = ToLowerAscii(PathToUtf8(path.stem()));
        if (stem_lower == "layout") {
            DiscoveredThemeLayout fb;
            fb.path = path;
            fb.filename = PathToUtf8(path.filename());
            fb.aspect = -1.0f;
            fb.is_fallback = true;
            fb.is_portrait = true;
            fallback = std::move(fb);
            continue;
        }

        float ar = 0.0f;
        if (ParseLayoutAspectSuffix(stem_lower, ar)) {
            DiscoveredThemeLayout item;
            item.path = path;
            item.filename = PathToUtf8(path.filename());
            item.aspect = ar;
            item.is_fallback = false;
            item.is_portrait = (ar < 1.0f);
            variants.push_back(std::move(item));
        }
    }

    if (!variants.empty()) {
        std::sort(variants.begin(), variants.end(), [](const DiscoveredThemeLayout& a, const DiscoveredThemeLayout& b) {
            return ToLowerAscii(a.filename) < ToLowerAscii(b.filename);
        });
        return variants;
    }

    if (fallback.has_value()) {
        variants.push_back(std::move(*fallback));
    }
    return variants;
}

std::string DescribeActiveThemeLayout(
    const std::filesystem::path& vpx_pref_dir,
    const std::filesystem::path& vpx_app_dir,
    LayoutOrientation orientation)
{
    const std::string orient_name = (orientation == LayoutOrientation::Portrait) ? "Portrait" : "Landscape";
    FrontendThemeInfo info;
    std::filesystem::path active_theme_dir;
    std::string detail;
    const auto status = ResolveActiveCustomThemeDir(vpx_pref_dir, vpx_app_dir, info, active_theme_dir, detail);

    if (status == ActiveThemeResolveStatus::BundledReadOnly || status == ActiveThemeResolveStatus::NotInThemeFolders) {
        return orient_name + " (bundled theme is read-only; select a custom theme)";
    }
    if (status != ActiveThemeResolveStatus::Ok) {
        return orient_name;
    }

    const auto layouts = DiscoverThemeLayouts(active_theme_dir);
    std::vector<std::string> matched;
    for (const auto& l : layouts) {
        if (l.is_fallback ||
            (orientation == LayoutOrientation::Portrait && l.is_portrait) ||
            (orientation == LayoutOrientation::Landscape && !l.is_portrait)) {
            matched.push_back(l.filename);
        }
    }

    if (matched.empty()) {
        return orient_name + " (no matching layout-*.yaml in '" + info.active_theme + "')";
    }

    std::string joined;
    for (size_t i = 0; i < matched.size(); ++i) {
        if (i > 0) joined += ", ";
        joined += matched[i];
    }
    return orient_name + " (" + joined + ")";
}

bool ReadTableEnableForTableOverride(const std::filesystem::path& table_dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(table_dir, ec)) return true;

    // Prefer <TableVpxStem>.ini if a .vpx file is present, else check any .ini in table_dir root.
    std::vector<std::filesystem::path> ini_candidates;
    for (const auto& entry : std::filesystem::directory_iterator(table_dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = ToLowerAscii(PathToUtf8(entry.path().extension()));
        if (ext == ".vpx") {
            auto matching_ini = entry.path();
            matching_ini.replace_extension(".ini");
            if (std::filesystem::is_regular_file(matching_ini, ec)) {
                ini_candidates.insert(ini_candidates.begin(), matching_ini);
            }
        } else if (ext == ".ini") {
            ini_candidates.push_back(entry.path());
        }
    }

    for (const auto& ini_path : ini_candidates) {
        std::ifstream ifs(ini_path);
        if (!ifs) continue;
        bool in_section = false;
        std::string line;
        while (std::getline(ifs, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            // Strip UTF-8 BOM if present
            if (line.size() >= 3 &&
                static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB &&
                static_cast<unsigned char>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
            const std::string t = Trim(line);
            if (t.empty() || t[0] == ';' || t[0] == '#') continue;
            if (t.front() == '[' && t.back() == ']') {
                in_section = (ToLowerAscii(Trim(t.substr(1, t.size() - 2))) == "plugin.highscorecards");
                continue;
            }
            if (!in_section) continue;
            const size_t eq = t.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = ToLowerAscii(Trim(t.substr(0, eq)));
            if (key == "enablefortable") {
                const std::string val = ToLowerAscii(Trim(t.substr(eq + 1)));
                if (val == "0" || val == "false" || val == "no" || val == "off") {
                    return false;
                }
                if (val == "1" || val == "true" || val == "yes" || val == "on") {
                    return true;
                }
            }
        }
    }
    return true;
}

std::string UpdateHighScoreBlockInYamlText(
    const std::string& yaml_text,
    const LayoutPlacement& placement,
    bool show_in_attract,
    float canvas_aspect)
{
    const std::string eol = (yaml_text.find("\r\n") != std::string::npos) ? "\r\n" : "\n";
    const auto lines = SplitYamlLines(yaml_text);

    // Check for existing fenced markers
    int begin_idx = -1;
    int end_idx = -1;
    std::string indent = "  ";
    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
        const std::string trimmed = Trim(lines[i]);
        if (begin_idx < 0 && trimmed == kBeginMarker) {
            begin_idx = i;
            const size_t first_non_space = lines[i].find_first_not_of(" \t");
            indent = (first_non_space == std::string::npos) ? "  " : lines[i].substr(0, first_non_space);
        } else if (begin_idx >= 0 && trimmed == kEndMarker) {
            end_idx = i;
            break;
        }
    }

    const std::string block_str = BuildFencedBlock(placement, show_in_attract, canvas_aspect, indent, eol);

    std::vector<std::string> out_lines;
    if (begin_idx >= 0 && end_idx >= begin_idx) {
        for (int i = 0; i < begin_idx; ++i) out_lines.push_back(lines[i]);
        out_lines.push_back(block_str);
        for (int i = end_idx + 1; i < static_cast<int>(lines.size()); ++i) out_lines.push_back(lines[i]);
    } else {
        // Find insertion point just before `- type: wheel` or `- type: hint-bar`
        int insert_idx = -1;
        for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
            const std::string t = Trim(lines[i]);
            if (t == "- type: wheel" || t == "- type: hint-bar") {
                const size_t first_non_space = lines[i].find_first_not_of(" \t");
                indent = (first_non_space == std::string::npos) ? "  " : lines[i].substr(0, first_non_space);
                // Walk back past immediately preceding comment block describing wheel/hint-bar
                insert_idx = i;
                while (insert_idx > 0 && !Trim(lines[insert_idx - 1]).empty() && Trim(lines[insert_idx - 1])[0] == '#') {
                    --insert_idx;
                }
                break;
            }
        }
        const std::string new_block = BuildFencedBlock(placement, show_in_attract, canvas_aspect, indent, eol);
        if (insert_idx >= 0) {
            for (int i = 0; i < insert_idx; ++i) out_lines.push_back(lines[i]);
            out_lines.push_back(new_block);
            out_lines.push_back("");
            for (int i = insert_idx; i < static_cast<int>(lines.size()); ++i) out_lines.push_back(lines[i]);
        } else {
            out_lines = lines;
            out_lines.push_back("");
            out_lines.push_back(new_block);
        }
    }

    return JoinYamlLines(out_lines, eol);
}

std::string UpdateHighScoreAttractInYamlText(
    const std::string& yaml_text,
    bool show_in_attract,
    const LayoutPlacement& fallback_placement,
    float canvas_aspect)
{
    const std::string eol = (yaml_text.find("\r\n") != std::string::npos) ? "\r\n" : "\n";
    auto lines = SplitYamlLines(yaml_text);

    int begin_idx = -1;
    int end_idx = -1;
    std::string block_indent = "  ";
    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
        const std::string trimmed = Trim(lines[i]);
        if (begin_idx < 0 && trimmed == kBeginMarker) {
            begin_idx = i;
            const size_t first_non_space = lines[i].find_first_not_of(" \t");
            block_indent = (first_non_space == std::string::npos) ? "  " : lines[i].substr(0, first_non_space);
        } else if (begin_idx >= 0 && trimmed == kEndMarker) {
            end_idx = i;
            break;
        }
    }

    if (begin_idx < 0 || end_idx < begin_idx) {
        return UpdateHighScoreBlockInYamlText(yaml_text, fallback_placement, show_in_attract, canvas_aspect);
    }

    const std::string val_str = show_in_attract ? "true" : "false";
    int rect_idx = -1;
    bool updated_attract = false;
    for (int i = begin_idx + 1; i < end_idx; ++i) {
        const std::string trimmed = Trim(lines[i]);
        const std::string lower = ToLowerAscii(trimmed);
        if (lower.rfind("attract:", 0) == 0) {
            const size_t first_non_space = lines[i].find_first_not_of(" \t");
            const std::string prop_indent = (first_non_space == std::string::npos) ? (block_indent + "  ") : lines[i].substr(0, first_non_space);
            lines[i] = prop_indent + "attract: " + val_str;
            updated_attract = true;
            break;
        }
        if (rect_idx < 0 && lower.rfind("rect:", 0) == 0) {
            rect_idx = i;
        }
    }

    if (!updated_attract) {
        const int insert_after = (rect_idx >= 0) ? rect_idx : std::min(begin_idx + 1, end_idx - 1);
        lines.insert(lines.begin() + insert_after + 1, block_indent + "  attract: " + val_str);
    }

    return JoinYamlLines(lines, eol);
}

bool SyncActiveCustomThemeYaml(
    const std::filesystem::path& vpx_pref_dir,
    const std::filesystem::path& vpx_app_dir,
    const ThemeSyncConfig& cfg,
    ThemeSyncScope scope,
    std::string& status_message)
{
    status_message.clear();
    if (scope == ThemeSyncScope::None) {
        status_message = "Theme sync skipped: empty sync scope";
        return true;
    }

    FrontendThemeInfo info;
    std::filesystem::path active_theme_dir;
    std::string detail;
    const auto resolve_status = ResolveActiveCustomThemeDir(vpx_pref_dir, vpx_app_dir, info, active_theme_dir, detail);
    if (resolve_status != ActiveThemeResolveStatus::Ok) {
        if (resolve_status == ActiveThemeResolveStatus::BundledReadOnly) {
            status_message = "Theme sync refused: " + detail;
        } else {
            status_message = "Theme sync skipped: " + detail;
        }
        return false;
    }

    const auto layouts = DiscoverThemeLayouts(active_theme_dir);
    if (layouts.empty()) {
        status_message = "Theme sync skipped: no layout-*.yaml or layout.yaml found in " + PathToUtf8(active_theme_dir);
        return false;
    }

    const bool sync_portrait = HasSyncScope(scope, ThemeSyncScope::Portrait);
    const bool sync_landscape = HasSyncScope(scope, ThemeSyncScope::Landscape);
    const bool sync_attract = HasSyncScope(scope, ThemeSyncScope::Attract);

    int updated_count = 0;
    int targeted_count = 0;
    std::string err;

    for (const auto& layout : layouts) {
        bool update_rect = false;
        bool update_attract_only = false;
        LayoutPlacement placement = cfg.portrait;
        float aspect = layout.aspect;

        if (layout.is_fallback) {
            // Single universal layout.yaml (no layout-WxH.yaml variants exist in this theme):
            if (sync_landscape && !sync_portrait) {
                update_rect = true;
                placement = cfg.landscape;
                aspect = 16.0f / 9.0f;
            } else if (sync_portrait) {
                update_rect = true;
                placement = cfg.portrait;
                aspect = 9.0f / 16.0f;
            } else if (sync_attract) {
                update_attract_only = true;
                placement = cfg.portrait;
                aspect = 9.0f / 16.0f;
            }
        } else if (layout.is_portrait) {
            placement = cfg.portrait;
            if (sync_portrait) {
                update_rect = true;
            } else if (sync_attract) {
                update_attract_only = true;
            }
        } else {
            placement = cfg.landscape;
            if (sync_landscape) {
                update_rect = true;
            } else if (sync_attract) {
                update_attract_only = true;
            }
        }

        if (!update_rect && !update_attract_only) {
            continue; // Leave unrelated orientation file completely untouched
        }

        ++targeted_count;
        std::ifstream ifs(layout.path, std::ios::binary);
        if (!ifs) {
            status_message = "Failed to read theme YAML: " + PathToUtf8(layout.path);
            return false;
        }
        std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ifs.close();

        const std::string updated = update_rect
            ? UpdateHighScoreBlockInYamlText(content, placement, cfg.show_in_attract, aspect)
            : UpdateHighScoreAttractInYamlText(content, cfg.show_in_attract, placement, aspect);

        if (updated != content) {
            if (!WriteStringAtomic(layout.path, updated, err)) {
                status_message = "Failed to write theme YAML '" + PathToUtf8(layout.path) + "': " + err;
                return false;
            }
            ++updated_count;
        }
    }

    if (targeted_count == 0) {
        status_message = "Theme sync skipped: no matching layout files in '" + info.active_theme + "' for requested orientation";
        return false;
    }

    status_message = "Synced custom theme '" + info.active_theme + "' (" + std::to_string(updated_count) + "/" + std::to_string(targeted_count) + " layout file(s) updated)";
    return true;
}

bool SyncActiveCustomThemeYaml(
    const std::filesystem::path& vpx_pref_dir,
    const std::filesystem::path& vpx_app_dir,
    const ThemeSyncConfig& cfg,
    std::string& status_message)
{
    return SyncActiveCustomThemeYaml(vpx_pref_dir, vpx_app_dir, cfg, ThemeSyncScope::All, status_message);
}

} // namespace hsc
