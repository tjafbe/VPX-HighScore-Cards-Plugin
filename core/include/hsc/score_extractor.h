#pragma once

#include "hsc/memmap_loader.h"
#include "hsc/types.h"

#include <filesystem>
#include <string>

namespace hsc {

// Unified read-only table extractor:
// 1. PinMAME NVRAM under <TableDir>/pinmame/nvram (preferred_rom or newest mapped mtime)
// 2. Fallback to <TableDir>\user\VPReg.ini
ExtractionResult ExtractTableHighScores(
    const std::filesystem::path& table_dir,
    const MemmapLoader& loader,
    const std::string& preferred_rom = "");

// Resolves the newest installed VPinballX 10.9 build's plugins\pinmame\memmaps directory under vpx_root.
std::filesystem::path FindDefaultMemmapsDir(const std::filesystem::path& vpx_root = R"(C:\Virtual Pinball X)");

} // namespace hsc
