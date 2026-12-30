#include "font_engine.h"
#include "hsc/path_utf8.h"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <vector>

namespace hsc::render {

namespace {

void BoxBlurHorizontal(const std::vector<float>& src, std::vector<float>& dst, int w, int h, int radius) {
    if (radius <= 0) {
        dst = src;
        return;
    }
    dst.assign(src.size(), 0.0f);
    const float inv = 1.0f / static_cast<float>(2 * radius + 1);
    for (int y = 0; y < h; ++y) {
        const size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x) {
            float sum = 0.0f;
            for (int k = -radius; k <= radius; ++k) {
                const int sx = std::clamp(x + k, 0, w - 1);
                sum += src[row + sx];
            }
            dst[row + x] = sum * inv;
        }
    }
}

void BoxBlurVertical(const std::vector<float>& src, std::vector<float>& dst, int w, int h, int radius) {
    if (radius <= 0) {
        dst = src;
        return;
    }
    dst.assign(src.size(), 0.0f);
    const float inv = 1.0f / static_cast<float>(2 * radius + 1);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float sum = 0.0f;
            for (int k = -radius; k <= radius; ++k) {
                const int sy = std::clamp(y + k, 0, h - 1);
                sum += src[static_cast<size_t>(sy) * w + x];
            }
            dst[static_cast<size_t>(y) * w + x] = sum * inv;
        }
    }
}

} // namespace

FontFace::FontFace() = default;

FontFace::~FontFace() {
    if (face_ != nullptr) {
        FT_Done_Face(static_cast<FT_Face>(face_));
        face_ = nullptr;
    }
    font_bytes_.clear();
    if (library_ != nullptr) {
        FT_Done_FreeType(static_cast<FT_Library>(library_));
        library_ = nullptr;
    }
}

bool FontFace::Load(const std::filesystem::path& ttf_path, std::string& error_out) {
    error_out.clear();
    if (face_ != nullptr) {
        FT_Done_Face(static_cast<FT_Face>(face_));
        face_ = nullptr;
    }
    font_bytes_.clear();

    if (library_ == nullptr) {
        FT_Library lib = nullptr;
        const FT_Error err = FT_Init_FreeType(&lib);
        if (err != 0) {
            error_out = "FT_Init_FreeType failed with code " + std::to_string(err);
            return false;
        }
        library_ = lib;
    }

    // Read via wide-path std::ifstream and load with FT_New_Memory_Face so non-ASCII /
    // Unicode Windows user profiles (%APPDATA%) never fail ANSI fopen or throw on .string().
    std::ifstream ifs(ttf_path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        error_out = "Failed to open font file '" + PathToUtf8(ttf_path) + "'";
        return false;
    }
    const std::streamsize size = ifs.tellg();
    if (size <= 0) {
        error_out = "Font file is empty or unreadable: '" + PathToUtf8(ttf_path) + "'";
        return false;
    }
    font_bytes_.resize(static_cast<size_t>(size));
    ifs.seekg(0, std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(font_bytes_.data()), size)) {
        font_bytes_.clear();
        error_out = "Failed to read font file '" + PathToUtf8(ttf_path) + "'";
        return false;
    }

    FT_Face ft_face = nullptr;
    const FT_Error err = FT_New_Memory_Face(
        static_cast<FT_Library>(library_),
        font_bytes_.data(),
        static_cast<FT_Long>(font_bytes_.size()),
        0,
        &ft_face);
    if (err != 0) {
        font_bytes_.clear();
        error_out = "FT_New_Memory_Face failed for '" + PathToUtf8(ttf_path) + "' (code " + std::to_string(err) + ")";
        return false;
    }
    face_ = ft_face;
    return true;
}

int FontFace::ComputeTabularDigitAdvance(int pixel_size) const {
    if (face_ == nullptr) return 0;
    FT_Face ft = static_cast<FT_Face>(face_);
    FT_Set_Pixel_Sizes(ft, 0, static_cast<FT_UInt>(pixel_size));
    int max_adv = 0;
    for (char d = '0'; d <= '9'; ++d) {
        if (FT_Load_Char(ft, static_cast<FT_ULong>(d), FT_LOAD_DEFAULT) == 0) {
            const int adv = static_cast<int>((ft->glyph->advance.x + 32) >> 6);
            if (adv > max_adv) max_adv = adv;
        }
    }
    return max_adv;
}

int FontFace::MeasureWidth(const std::string& text, int pixel_size, float tracking_px, bool tabular_digits) const {
    if (face_ == nullptr || text.empty()) return 0;
    FT_Face ft = static_cast<FT_Face>(face_);
    FT_Set_Pixel_Sizes(ft, 0, static_cast<FT_UInt>(pixel_size));

    const int tab_adv = tabular_digits ? ComputeTabularDigitAdvance(pixel_size) : 0;
    float pen = 0.0f;
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char ch = static_cast<unsigned char>(text[i]);
        if (FT_Load_Char(ft, ch, FT_LOAD_DEFAULT) != 0) continue;
        const int adv = (tabular_digits && ch >= '0' && ch <= '9')
            ? tab_adv
            : static_cast<int>((ft->glyph->advance.x + 32) >> 6);
        pen += static_cast<float>(adv);
        if (i + 1 < text.size()) {
            pen += tracking_px;
        }
    }
    return static_cast<int>(std::lround(pen));
}

void FontFace::DrawTextAA(
    Canvas& canvas,
    const std::string& text,
    int x,
    int baseline_y,
    int pixel_size,
    Color color,
    float tracking_px,
    bool tabular_digits,
    const TextShadow& shadow) const
{
    if (face_ == nullptr || text.empty()) return;
    FT_Face ft = static_cast<FT_Face>(face_);
    FT_Set_Pixel_Sizes(ft, 0, static_cast<FT_UInt>(pixel_size));

    const int tab_adv = tabular_digits ? ComputeTabularDigitAdvance(pixel_size) : 0;

    struct PlacedGlyph {
        int gx = 0;
        int gy = 0;
        int bw = 0;
        int bh = 0;
        std::vector<uint8_t> buf;
    };

    std::vector<PlacedGlyph> glyphs;
    glyphs.reserve(text.size());

    int min_x = 1000000, min_y = 1000000;
    int max_x = -1000000, max_y = -1000000;

    float pen = static_cast<float>(x);
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char ch = static_cast<unsigned char>(text[i]);
        if (FT_Load_Char(ft, ch, FT_LOAD_RENDER) != 0) continue;

        const FT_GlyphSlot slot = ft->glyph;
        const int raw_adv = static_cast<int>((slot->advance.x + 32) >> 6);
        const bool is_digit = (ch >= '0' && ch <= '9');
        const int use_adv = (tabular_digits && is_digit) ? tab_adv : raw_adv;
        const int center_shift = (tabular_digits && is_digit) ? ((tab_adv - raw_adv) / 2) : 0;

        if (slot->bitmap.width > 0 && slot->bitmap.rows > 0) {
            PlacedGlyph pg;
            pg.gx = static_cast<int>(std::lround(pen)) + center_shift + slot->bitmap_left;
            pg.gy = baseline_y - slot->bitmap_top;
            pg.bw = static_cast<int>(slot->bitmap.width);
            pg.bh = static_cast<int>(slot->bitmap.rows);
            pg.buf.resize(static_cast<size_t>(pg.bw) * pg.bh);
            for (int r = 0; r < pg.bh; ++r) {
                const uint8_t* src_row = slot->bitmap.buffer + r * slot->bitmap.pitch;
                std::copy_n(src_row, pg.bw, pg.buf.data() + static_cast<size_t>(r) * pg.bw);
            }
            min_x = std::min(min_x, pg.gx);
            min_y = std::min(min_y, pg.gy);
            max_x = std::max(max_x, pg.gx + pg.bw);
            max_y = std::max(max_y, pg.gy + pg.bh);
            glyphs.push_back(std::move(pg));
        }

        pen += static_cast<float>(use_adv);
        if (i + 1 < text.size()) {
            pen += tracking_px;
        }
    }

    if (glyphs.empty()) return;

    // 1. Optional soft blurred drop shadow pass (2-pass box blur approximates Gaussian cleanly)
    if (shadow.enabled && shadow.color.a > 0) {
        const int pad = std::max(2, shadow.blur_radius * 2 + 2);
        const int mw = (max_x - min_x) + pad * 2;
        const int mh = (max_y - min_y) + pad * 2;
        if (mw > 0 && mh > 0) {
            std::vector<float> mask(static_cast<size_t>(mw) * mh, 0.0f);
            for (const auto& pg : glyphs) {
                for (int r = 0; r < pg.bh; ++r) {
                    const int my = (pg.gy - min_y) + pad + r;
                    for (int c = 0; c < pg.bw; ++c) {
                        const int mx = (pg.gx - min_x) + pad + c;
                        const float v = pg.buf[static_cast<size_t>(r) * pg.bw + c] / 255.0f;
                        float& dst = mask[static_cast<size_t>(my) * mw + mx];
                        dst = std::max(dst, v);
                    }
                }
            }

            std::vector<float> tmp, blurred;
            const int r1 = std::max(1, shadow.blur_radius / 2);
            BoxBlurHorizontal(mask, tmp, mw, mh, r1);
            BoxBlurVertical(tmp, blurred, mw, mh, r1);
            BoxBlurHorizontal(blurred, tmp, mw, mh, r1);
            BoxBlurVertical(tmp, blurred, mw, mh, r1);

            for (int my = 0; my < mh; ++my) {
                const int cy = (min_y - pad) + my + shadow.offset_y;
                if (cy < 0 || cy >= static_cast<int>(canvas.h)) continue;
                for (int mx = 0; mx < mw; ++mx) {
                    const float a = blurred[static_cast<size_t>(my) * mw + mx];
                    if (a <= 0.005f) continue;
                    const int cx = (min_x - pad) + mx + shadow.offset_x;
                    Color sc = shadow.color;
                    sc.a = static_cast<uint8_t>(std::clamp(static_cast<int>(sc.a * a + 0.5f), 0, 255));
                    canvas.BlendPixel(cx, cy, sc);
                }
            }
        }
    }

    // 2. Crisp foreground glyph pass
    for (const auto& pg : glyphs) {
        for (int r = 0; r < pg.bh; ++r) {
            const int cy = pg.gy + r;
            if (cy < 0 || cy >= static_cast<int>(canvas.h)) continue;
            for (int c = 0; c < pg.bw; ++c) {
                const uint8_t cov = pg.buf[static_cast<size_t>(r) * pg.bw + c];
                if (cov == 0) continue;
                Color pc = color;
                pc.a = static_cast<uint8_t>((static_cast<uint32_t>(color.a) * cov + 127) / 255);
                canvas.BlendPixel(pg.gx + c, cy, pc);
            }
        }
    }
}

MonoBitmap FontFace::RasterizeMono(
    const std::string& text,
    int pixel_size,
    int tracking_px,
    bool tabular_digits) const
{
    MonoBitmap out;
    if (face_ == nullptr || text.empty()) return out;
    FT_Face ft = static_cast<FT_Face>(face_);
    FT_Set_Pixel_Sizes(ft, 0, static_cast<FT_UInt>(pixel_size));

    const int tab_adv = tabular_digits ? ComputeTabularDigitAdvance(pixel_size) : 0;

    struct MonoGlyph {
        int gx = 0;
        int gy = 0;
        int bw = 0;
        int bh = 0;
        std::vector<uint8_t> bits;
    };

    std::vector<MonoGlyph> glyphs;
    glyphs.reserve(text.size());

    int min_x = 1000000, min_y = 1000000;
    int max_x = -1000000, max_y = -1000000;
    int pen_x = 0;

    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char ch = static_cast<unsigned char>(text[i]);
        if (FT_Load_Char(ft, ch, FT_LOAD_RENDER | FT_LOAD_TARGET_MONO) != 0) continue;

        const FT_GlyphSlot slot = ft->glyph;
        const int raw_adv = static_cast<int>((slot->advance.x + 32) >> 6);
        const bool is_digit = (ch >= '0' && ch <= '9');
        const int use_adv = (tabular_digits && is_digit) ? tab_adv : raw_adv;
        const int center_shift = (tabular_digits && is_digit) ? ((tab_adv - raw_adv) / 2) : 0;

        const int bw = static_cast<int>(slot->bitmap.width);
        const int bh = static_cast<int>(slot->bitmap.rows);
        if (bw > 0 && bh > 0) {
            MonoGlyph mg;
            mg.gx = pen_x + center_shift + slot->bitmap_left;
            mg.gy = -slot->bitmap_top;
            mg.bw = bw;
            mg.bh = bh;
            mg.bits.assign(static_cast<size_t>(bw) * bh, 0);
            for (int r = 0; r < bh; ++r) {
                const uint8_t* src_row = slot->bitmap.buffer + r * slot->bitmap.pitch;
                for (int c = 0; c < bw; ++c) {
                    const uint8_t byte_val = src_row[c >> 3];
                    const uint8_t bit = (byte_val & (0x80 >> (c & 7))) ? 1 : 0;
                    mg.bits[static_cast<size_t>(r) * bw + c] = bit;
                }
            }
            min_x = std::min(min_x, mg.gx);
            min_y = std::min(min_y, mg.gy);
            max_x = std::max(max_x, mg.gx + bw);
            max_y = std::max(max_y, mg.gy + bh);
            glyphs.push_back(std::move(mg));
        }

        pen_x += use_adv;
        if (i + 1 < text.size()) {
            pen_x += tracking_px;
        }
    }

    if (glyphs.empty()) return out;

    out.width = max_x - min_x;
    out.height = max_y - min_y;
    out.bits.assign(static_cast<size_t>(out.width) * out.height, 0);

    for (const auto& mg : glyphs) {
        for (int r = 0; r < mg.bh; ++r) {
            const int dy = (mg.gy - min_y) + r;
            for (int c = 0; c < mg.bw; ++c) {
                if (mg.bits[static_cast<size_t>(r) * mg.bw + c]) {
                    const int dx = (mg.gx - min_x) + c;
                    out.bits[static_cast<size_t>(dy) * out.width + dx] = 1;
                }
            }
        }
    }
    return out;
}

} // namespace hsc::render
