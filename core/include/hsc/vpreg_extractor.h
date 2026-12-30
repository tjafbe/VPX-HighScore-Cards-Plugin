#pragma once

#include "hsc/types.h"

#include <filesystem>
#include <map>
#include <string>

namespace hsc {

struct VPRegSectionInfo {
    std::string name;         // Original-case section name
    std::string body_digest;  // Normalized section key=value lines for diffing
    bool has_score_keys = false;
};

struct VPRegSectionSnapshot {
    // Keyed by lowercase section name
    std::map<std::string, VPRegSectionInfo> sections;
};

// Snapshots all [Section] blocks in a VPReg.ini file so OnGameEnd can diff which section
// was written during gameplay in a shared/central VPReg.ini.
VPRegSectionSnapshot SnapshotVPRegSections(const std::filesystem::path& vpreg_path);

// Compares before/after snapshots of a shared VPReg.ini and returns the single changed/added
// section that contains HighScore/GrandChampion keys. Returns empty string if zero or
// multiple score sections changed (strict safety: never guesses another table's section).
std::string DiffChangedVPRegSection(
    const VPRegSectionSnapshot& before,
    const VPRegSectionSnapshot& after);

// Strictly read-only VPReg.ini extractor with:
// - UTF-8 BOM handling and case-insensitive key parsing
// - Best-section selection across table-local files, OR strict single-section filtering
//   when `required_section` is non-empty (essential for shared/central VPReg.ini)
// - Grand Champion handling (GrandChampion/GCScore + GrandChampionName/GCName)
// - Descending numeric score sorting (fixes out-of-order original table scripts)
// - Blank/zero placeholder row filtering when valid nonzero scores exist
ExtractionStatus ExtractVPRegIni(
    const std::filesystem::path& vpreg_path,
    const std::string& table_name,
    HighScoreData& out_data,
    std::string& detail_out,
    const std::string& required_section = "");

} // namespace hsc
