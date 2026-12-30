#pragma once

#include "hsc/memmap_loader.h"
#include "hsc/types.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace hsc {

// Detects Stern Spike 1/2 VPMU container headers ("S1ST" / "S1NV").
bool IsSternSpikeNvram(const std::vector<uint8_t>& bytes);

// Strictly read-only PinMAME .nv extractor using MemmapLoader.
// Supports bcd, ch, int, packed, endian, nibble (including 2-nibble ASCII reassembly),
// scale (integer and floating-point), offset, suffix, units, mask, offsets, length,
// null:"terminate", char_map, default/default_value, mode_champions counter/score, and HSTD-only tables.
ExtractionStatus ExtractPinMameNv(
    const std::filesystem::path& nv_path,
    const MemmapLoader& loader,
    const std::string& table_name,
    HighScoreData& out_data,
    std::string& detail_out);

// Selects and extracts the best .nv file from <TableDir>/pinmame/nvram:
// 1. If preferred_rom is non-empty and maps cleanly, prefer <preferred_rom>.nv.
// 2. Otherwise pick the mapped .nv file with the newest filesystem mtime.
// 3. Gracefully classifies Stern Spike / unmapped / empty directories.
ExtractionResult ExtractPinMameFromTableDir(
    const std::filesystem::path& table_dir,
    const MemmapLoader& loader,
    const std::string& preferred_rom = "");

// Extracts strictly `<preferred_rom>.nv` (case-insensitive) from one or more central PinMAME
// NVRAM directories. Never guesses another ROM when `preferred_rom` is empty: returns
// ExtractionStatus::SkippedCentralNvram when central directories exist and no ROM is known.
ExtractionResult ExtractPinMameFromCentralDirs(
    const std::vector<std::filesystem::path>& central_nvram_dirs,
    const std::string& table_name,
    const std::string& preferred_rom,
    const MemmapLoader& loader);

// Resolves the exact `<rom_name>.nv` file path (case-insensitive) inside `central_nvram_dirs`,
// or returns an empty path if not found.
std::filesystem::path FindCentralNvramFile(
    const std::vector<std::filesystem::path>& central_nvram_dirs,
    const std::string& rom_name);

} // namespace hsc
