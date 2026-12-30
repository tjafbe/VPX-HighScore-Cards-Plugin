#include "hsc/card_renderer.h"

#include "render_common.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace hsc {

namespace {

bool HasFontAssets(const std::filesystem::path& dir) {
    std::error_code ec;
    return std::filesystem::is_regular_file(dir / "fonts" / "Inter-Bold.ttf", ec) &&
           std::filesystem::is_regular_file(dir / "fonts" / "Silkscreen-Regular.ttf", ec);
}

std::filesystem::path GetCurrentModuleDir() {
#ifdef _WIN32
    HMODULE hm = nullptr;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&GetCurrentModuleDir),
            &hm)) {
        wchar_t buf[MAX_PATH * 2] = {};
        const DWORD len = GetModuleFileNameW(hm, buf, static_cast<DWORD>(std::size(buf)));
        if (len > 0) {
            return std::filesystem::path(buf).parent_path();
        }
    }
#endif
    return {};
}

} // namespace

std::filesystem::path FindDefaultAssetsDir(const std::filesystem::path& hint_dir) {
    if (!hint_dir.empty()) {
        if (HasFontAssets(hint_dir)) return hint_dir;
        if (HasFontAssets(hint_dir / "assets")) return hint_dir / "assets";
    }

    const auto mod_dir = GetCurrentModuleDir();
    if (!mod_dir.empty()) {
        if (HasFontAssets(mod_dir)) return mod_dir;
        if (HasFontAssets(mod_dir / "assets")) return mod_dir / "assets";
        // Typical build layout: <repo>\build\Release\<exe> -> <repo>\assets
        const auto p1 = mod_dir.parent_path();
        if (HasFontAssets(p1 / "assets")) return p1 / "assets";
        const auto p2 = p1.parent_path();
        if (HasFontAssets(p2 / "assets")) return p2 / "assets";
    }

    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    if (!cwd.empty()) {
        if (HasFontAssets(cwd / "assets")) return cwd / "assets";
        if (HasFontAssets(cwd)) return cwd;
    }

    return hint_dir;
}

HighScoreData MakeSyntheticSmokeData(const std::string& table_name) {
    HighScoreData d;
    d.table_name = table_name;
    d.source_type = ScoreSourceType::PinMAME;
    d.rom_name = "smoke";
    d.high_scores = {
        {"Grand Champion", "GC", "ACE", "1,248,590,000", 1248590000ULL, true},
        {"First Place", "1st", "JBL", "842,100,000", 842100000ULL, false},
        {"Second Place", "2nd", "KME", "715,400,000", 715400000ULL, false},
        {"Third Place", "3rd", "GNR", "602,350,000", 602350000ULL, false},
        {"Fourth Place", "4th", "SAM", "510,000,000", 510000000ULL, false},
    };
    d.mode_champions = {
        {"Martian Champion", "Martian Champ", "ACE", "29 MARTIANS"},
        {"Castle Champion", "Castle Champ", "JBL", "12 CASTLES"},
        {"Loop Champion", "Loop Champ", "KME", "48 LOOPS"},
        {"Destroy Ring Champion", "Destroy Ring", "GNR", "45.23 SEC"},
        {"Rule the Universe", "Rule Universe", "SAM", "CHAMPION"},
    };
    return d;
}

bool RenderHighScoreCardApng(
    const HighScoreData& data,
    const RenderSettings& settings,
    const std::filesystem::path& assets_dir,
    std::vector<uint8_t>& out_apng_bytes,
    std::string& error_out,
    std::vector<DebugFrameSnapshot>* debug_frames)
{
    const auto resolved_assets = FindDefaultAssetsDir(assets_dir);
    if (settings.style == CardStyle::TranslucentDMD) {
        return render::RenderDmdCardApng(data, settings, resolved_assets, out_apng_bytes, error_out, debug_frames);
    }
    return render::RenderHudCardApng(data, settings, resolved_assets, out_apng_bytes, error_out, debug_frames);
}

} // namespace hsc
