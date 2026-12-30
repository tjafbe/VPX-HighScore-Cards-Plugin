#pragma once

#include "hsc/types.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace hsc {

constexpr uint32_t kCardWidth = 960;
constexpr uint32_t kCardHeight = 540;

struct DebugFrameSnapshot {
    std::string name;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;
};

// Production FreeType dual-style APNG renderer (Style 1: FloatingHUD, Style 2: TranslucentDMD).
// Uses compact sub-rect dirty frames for ambient shimmer sweeps and frame-delay dedupe for static holds.
bool RenderHighScoreCardApng(
    const HighScoreData& data,
    const RenderSettings& settings,
    const std::filesystem::path& assets_dir,
    std::vector<uint8_t>& out_apng_bytes,
    std::string& error_out,
    std::vector<DebugFrameSnapshot>* debug_frames = nullptr);

// Locates the assets directory containing fonts/, rom_aliases.json, and custom_maps/.
std::filesystem::path FindDefaultAssetsDir(const std::filesystem::path& hint_dir = {});

// Builds a deterministic 2-page synthetic dataset for unit tests and visual previews.
HighScoreData MakeSyntheticSmokeData(const std::string& table_name = "Smoke Test");

} // namespace hsc
