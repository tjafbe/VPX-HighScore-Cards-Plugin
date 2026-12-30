#pragma once

#include "hsc/types.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace hsc {

// Self-contained FIPS 180-4 SHA-256 hex digest (64 lowercase hex characters).
std::string Sha256Hex(const uint8_t* data, size_t len);
std::string Sha256Hex(const std::string& text);

// Normalizes a comma-separated HighlightInitials list into deduplicated sorted uppercase tokens.
std::vector<std::string> ParseHighlightInitials(const std::string& raw);

// Computes the canonical render-state SHA-256 hash covering:
//   scores + mode champions + visual settings (Style, BackgroundOpacity, HighlightInitials) + renderer_version.
std::string ComputeRenderStateHash(
    const HighScoreData& data,
    const RenderSettings& settings,
    const char* renderer_version = kRendererVersion);

} // namespace hsc
