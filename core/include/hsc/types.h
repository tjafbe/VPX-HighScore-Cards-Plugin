#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace hsc {

// Bump whenever rendered output visuals change so cached state hashes invalidate cleanly.
inline constexpr const char* kRendererVersion = "2.0.0";

enum class ScoreSourceType {
    Unknown,
    PinMAME,
    VPReg
};

enum class ExtractionStatus {
    Ok,
    SkippedSpike,
    SkippedUnmapped,
    SkippedNoSource,
    SkippedCentralNvram,
    Error
};

struct HighScoreEntry {
    std::string label;
    std::string short_label;
    std::string initials;
    std::string score_formatted;
    uint64_t score_numeric = 0;
    bool is_grand_champion = false;
};

struct ModeChampionEntry {
    std::string label;
    std::string short_label;
    std::string initials;
    std::string value_formatted;
};

struct HighScoreData {
    std::string table_name;
    ScoreSourceType source_type = ScoreSourceType::Unknown;
    std::string rom_name;
    std::string vpreg_section;
    bool is_central_source = false;
    std::vector<HighScoreEntry> high_scores;
    std::vector<ModeChampionEntry> mode_champions;
    bool is_hstd_only = false;

    bool Empty() const {
        return high_scores.empty() && mode_champions.empty();
    }
};

struct ExtractionResult {
    ExtractionStatus status = ExtractionStatus::Error;
    HighScoreData data;
    std::filesystem::path source_file;
    std::string detail;

    bool Ok() const { return status == ExtractionStatus::Ok; }
};

enum class CardStyle {
    FloatingHUD = 0,
    TranslucentDMD = 1
};

struct RenderSettings {
    CardStyle style = CardStyle::FloatingHUD;
    int background_opacity = 65; // 0..100
    std::string highlight_initials;
    bool force_two_page_smoke = false; // Optional synthetic 2-page test mode
    std::string smoke_banner;          // Optional debug banner
};

enum class LayoutOrientation {
    Portrait = 0,
    Landscape = 1
};

enum class ThemeSyncScope : uint8_t {
    None      = 0,
    Portrait  = 1 << 0,
    Landscape = 1 << 1,
    Attract   = 1 << 2,
    All       = Portrait | Landscape | Attract
};

inline constexpr ThemeSyncScope operator|(ThemeSyncScope a, ThemeSyncScope b) {
    return static_cast<ThemeSyncScope>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
}

inline constexpr ThemeSyncScope operator&(ThemeSyncScope a, ThemeSyncScope b) {
    return static_cast<ThemeSyncScope>(static_cast<uint8_t>(a) & static_cast<uint8_t>(b));
}

inline constexpr ThemeSyncScope& operator|=(ThemeSyncScope& a, ThemeSyncScope b) {
    a = a | b;
    return a;
}

inline constexpr bool HasSyncScope(ThemeSyncScope mask, ThemeSyncScope flag) {
    return (static_cast<uint8_t>(mask) & static_cast<uint8_t>(flag)) != 0;
}

struct LayoutPlacement {
    // Normalized center position on the frontend canvas (0.50, 0.50 = dead center).
    float center_x = 0.50f;
    float center_y = 0.50f;
    // Uniform scale percentage (10..200; 200% = full 9:16 canvas width).
    int scale_pct = 140;
};

struct ThemeSyncConfig {
    LayoutPlacement portrait{ 0.50f, 0.50f, 140 };
    LayoutPlacement landscape{ 0.50f, 0.38f, 95 };
    bool show_in_attract = true;
};

std::string FormatScoreWithCommas(uint64_t value);
std::string ExtractionStatusToString(ExtractionStatus status);

} // namespace hsc
