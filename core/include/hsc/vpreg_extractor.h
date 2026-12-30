#pragma once

#include "hsc/types.h"

#include <filesystem>
#include <string>

namespace hsc {

// Strictly read-only VPReg.ini extractor with:
// - UTF-8 BOM handling and case-insensitive key parsing
// - Best-section selection across multi-section files
// - Grand Champion handling (GrandChampion/GCScore + GrandChampionName/GCName)
// - Descending numeric score sorting (fixes out-of-order original table scripts)
// - Blank/zero placeholder row filtering when valid nonzero scores exist
ExtractionStatus ExtractVPRegIni(
    const std::filesystem::path& vpreg_path,
    const std::string& table_name,
    HighScoreData& out_data,
    std::string& detail_out);

} // namespace hsc
