#pragma once

#include "hsc/types.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace hsc {

// Quickly checks whether a file begins with a Stern Spike 1/2 container header ("S1ST" or "S1NV").
bool IsSternSpikeNvramFile(const std::filesystem::path& nv_path);

// Strictly read-only Stern Spike 1 & Spike 2 NVRAM extractor.
// Parses S1ST (wrapping S1NV) or bare S1NV virtual filesystems, locates the newest valid
// /data/nv/<game>/LKRAM/<seq> snapshot (falling back to older snapshots on checksum/format errors),
// walks NFI2 -> NSEC (0x990324DE) -> NMEM (0xEE0420DD), validates record stride (40 = Spike 1,
// 96 = Spike 2) and 1's-complement checksums, and extracts Grand Champion + High Scores #1-#4.
// Returns ExtractionStatus::SkippedSpike (never Error) when a container is truncated, unverified,
// or uses an unknown layout/stride.
ExtractionStatus ExtractSternSpikeNvBytes(
    const std::vector<uint8_t>& bytes,
    const std::string& rom_name,
    const std::string& table_name,
    HighScoreData& out_data,
    std::string& detail_out);

} // namespace hsc
