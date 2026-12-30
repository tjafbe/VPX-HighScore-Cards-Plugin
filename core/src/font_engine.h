#pragma once

#include "render_common.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace hsc::render {

struct MonoBitmap {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> bits; // 0 or 1, size = width * height

    uint8_t At(int x, int y) const {
        if (x < 0 || y < 0 || x >= width || y >= height) return 0;
        return bits[static_cast<size_t>(y) * width + x];
    }
};

struct TextShadow {
    bool enabled = true;
    int offset_x = 0;
    int offset_y = 2;
    int blur_radius = 4;
    Color color = { 0, 0, 0, 215 };
};

class FontFace {
public:
    FontFace();
    ~FontFace();

    FontFace(const FontFace&) = delete;
    FontFace& operator=(const FontFace&) = delete;

    bool Load(const std::filesystem::path& ttf_path, std::string& error_out);
    bool IsLoaded() const { return face_ != nullptr; }

    // Measures pixel width of a string at pixel_size with optional tracking and forced tabular digit cells.
    int MeasureWidth(const std::string& text, int pixel_size, float tracking_px = 0.0f, bool tabular_digits = false) const;

    // Draws anti-aliased text onto canvas with optional soft blurred drop shadow and tabular digit alignment.
    void DrawTextAA(
        Canvas& canvas,
        const std::string& text,
        int x,
        int baseline_y,
        int pixel_size,
        Color color,
        float tracking_px = 0.0f,
        bool tabular_digits = false,
        const TextShadow& shadow = {}) const;

    // Rasterizes a string to a crisp 1-bit monochrome bitmap (for 1:1 LED dot-matrix rendering).
    MonoBitmap RasterizeMono(
        const std::string& text,
        int pixel_size,
        int tracking_px = 1,
        bool tabular_digits = false) const;

private:
    int ComputeTabularDigitAdvance(int pixel_size) const;

    void* library_ = nullptr; // FT_Library
    void* face_ = nullptr;    // FT_Face
    std::vector<uint8_t> font_bytes_; // Kept alive for FT_New_Memory_Face lifetime
};

} // namespace hsc::render
