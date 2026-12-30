#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace hsc {

constexpr uint8_t kApngDisposeOpNone       = 0;
constexpr uint8_t kApngDisposeOpBackground = 1;
constexpr uint8_t kApngDisposeOpPrevious   = 2;

constexpr uint8_t kApngBlendOpSource = 0;
constexpr uint8_t kApngBlendOpOver   = 1;

struct ApngFrame {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t x_offset = 0;
    uint32_t y_offset = 0;
    uint16_t delay_num = 100; // Delay in seconds = delay_num / delay_den
    uint16_t delay_den = 1000;
    uint8_t dispose_op = kApngDisposeOpBackground;
    uint8_t blend_op = kApngBlendOpSource;
    std::vector<uint8_t> rgba; // Straight (unpremultiplied) 32-bit RGBA, size = width * height * 4
};

// Encodes one or more RGBA frames (including compact sub-rect dirty frames) into a valid PNG / APNG buffer using zlib.
// num_plays = 0 loops infinitely. Frame 0 must match the full canvas dimensions (width x height, offset 0,0).
bool EncodeApng(
    uint32_t width,
    uint32_t height,
    const std::vector<ApngFrame>& frames,
    uint32_t num_plays,
    std::vector<uint8_t>& out_bytes,
    std::string& error_out);

// Convenience helper to encode a single static 32-bit RGBA PNG (used for --dump-frames visual inspection).
bool EncodeStaticPng(
    uint32_t width,
    uint32_t height,
    const std::vector<uint8_t>& rgba,
    std::vector<uint8_t>& out_bytes,
    std::string& error_out);

} // namespace hsc
