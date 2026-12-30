#pragma once

#include "hsc/memmap_loader.h"
#include "hsc/types.h"

#include <filesystem>
#include <string>
#include <vector>

namespace hsc {

struct ExtractionContext {
    std::string preferred_rom;
    std::string preferred_vpreg_section;
    std::vector<std::filesystem::path> central_nvram_dirs;
    std::filesystem::path central_vpreg_path;
};

// Unified read-only table extractor:
// 1. Table-local PinMAME NVRAM under <TableDir>\pinmame\nvram (preferred_rom or newest mapped mtime)
// 2. Table-local <TableDir>\user\VPReg.ini
// 3. Central PinMAME NVRAM directories (strictly exact <preferred_rom>.nv only; returns
//    SkippedCentralNvram when central dirs exist and preferred_rom is empty)
// 4. Central / fallback VPReg.ini (strictly restricted to preferred_vpreg_section only)
ExtractionResult ExtractTableHighScores(
    const std::filesystem::path& table_dir,
    const MemmapLoader& loader,
    const ExtractionContext& ctx);

// Convenience overload for table-local extraction with optional preferred_rom.
ExtractionResult ExtractTableHighScores(
    const std::filesystem::path& table_dir,
    const MemmapLoader& loader,
    const std::string& preferred_rom = "");

// Resolves the newest installed VPinballX 10.9 build's plugins\pinmame\memmaps directory under vpx_root.
std::filesystem::path FindDefaultMemmapsDir(const std::filesystem::path& vpx_root = R"(C:\Virtual Pinball X)");

} // namespace hsc
