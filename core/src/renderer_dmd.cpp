#include "font_engine.h"
#include "render_common.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

namespace hsc::render {

namespace {

// Style 2: Translucent Pinball DMD (matching docs\concepts\style2_translucent_dmd.jpg)
// Slim rounded gunmetal bezel + smoked-glass matrix with 1990s Williams/Bally glowing circular LED dots.
constexpr int kBezelX0 = 26;
constexpr int kBezelY0 = 20;
constexpr int kBezelX1 = 934;
constexpr int kBezelY1 = 520;
constexpr float kBezelRadius = 22.0f;
constexpr float kBezelThickness = 10.0f;

// Virtual LED dot matrix mapped inside the smoked-glass interior
constexpr int kDotPitch = 6;
constexpr int kDotOriginX = 42; // 42 .. 918 = 876px = 146 cols
constexpr int kDotOriginY = 36; // 36 .. 504 = 468px = 78 rows
constexpr int kDotCols = 146;
constexpr int kDotRows = 78;

enum class LedStyle : uint8_t {
    Off = 0,
    HeaderAmber,
    GcGold,
    RowAmber,
    HighlightCyan,
    FooterAmber,
    DotActiveGold,
    DotInactive
};

struct LedMatrix {
    std::vector<LedStyle> cells;

    LedMatrix() : cells(static_cast<size_t>(kDotCols) * kDotRows, LedStyle::Off) {}

    void Set(int col, int row, LedStyle st) {
        if (col < 0 || row < 0 || col >= kDotCols || row >= kDotRows) return;
        cells[static_cast<size_t>(row) * kDotCols + col] = st;
    }

    LedStyle Get(int col, int row) const {
        if (col < 0 || row < 0 || col >= kDotCols || row >= kDotRows) return LedStyle::Off;
        return cells[static_cast<size_t>(row) * kDotCols + col];
    }

    void BlitMono(const MonoBitmap& bm, int start_col, int start_row, LedStyle st, int scale = 1) {
        for (int r = 0; r < bm.height; ++r) {
            for (int c = 0; c < bm.width; ++c) {
                if (bm.At(c, r)) {
                    for (int sy = 0; sy < scale; ++sy) {
                        for (int sx = 0; sx < scale; ++sx) {
                            Set(start_col + c * scale + sx, start_row + r * scale + sy, st);
                        }
                    }
                }
            }
        }
    }

    void DrawStar(int start_col, int start_row, LedStyle st) {
        // Classic 7x7 dot-matrix pinball star matching concept art
        static constexpr std::array<uint8_t, 7> kStar = {
            0b0001000,
            0b0011100,
            0b1111111,
            0b0111110,
            0b0011100,
            0b0110110,
            0b1100011
        };
        for (int r = 0; r < 7; ++r) {
            for (int c = 0; c < 7; ++c) {
                if (kStar[r] & (1 << (6 - c))) {
                    Set(start_col + c, start_row + r, st);
                }
            }
        }
    }
};

struct LedPaletteEntry {
    Color core;
    Color hot;
    uint8_t glow_r, glow_g, glow_b;
    float glow_strength;
};

LedPaletteEntry PaletteFor(LedStyle st) {
    switch (st) {
        case LedStyle::HeaderAmber:
            return { { 255, 166, 44, 255 }, { 255, 232, 165, 255 }, 255, 112, 12, 0.56f };
        case LedStyle::GcGold:
            return { { 255, 210, 82, 255 }, { 255, 248, 210, 255 }, 255, 155, 24, 0.64f };
        case LedStyle::RowAmber:
            return { { 255, 146, 26, 255 }, { 255, 224, 140, 255 }, 255, 92, 8, 0.52f };
        case LedStyle::HighlightCyan:
            return { { 112, 242, 255, 255 }, { 232, 252, 255, 255 }, 50, 215, 255, 0.62f };
        case LedStyle::FooterAmber:
            return { { 238, 128, 24, 245 }, { 255, 200, 115, 255 }, 235, 86, 10, 0.42f };
        case LedStyle::DotActiveGold:
            return { { 255, 208, 76, 255 }, { 255, 246, 205, 255 }, 255, 155, 25, 0.65f };
        case LedStyle::DotInactive:
            return { { 130, 84, 46, 175 }, { 150, 100, 58, 175 }, 110, 62, 22, 0.14f };
        case LedStyle::Off:
        default:
            return { { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, 0, 0, 0, 0.0f };
    }
}

float RoundedRectSDF(float px, float py, float x0, float y0, float x1, float y1, float r) {
    const float cx = (x0 + x1) * 0.5f;
    const float cy = (y0 + y1) * 0.5f;
    const float hx = (x1 - x0) * 0.5f - r;
    const float hy = (y1 - y0) * 0.5f - r;
    const float dx = std::abs(px - cx) - hx;
    const float dy = std::abs(py - cy) - hy;
    const float ox = std::max(dx, 0.0f);
    const float oy = std::max(dy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(dx, dy), 0.0f) - r;
}

void DrawDmdBezelAndGlass(Canvas& c, int opacity_pct) {
    const float opacity = std::clamp(opacity_pct, 0, 100) / 100.0f;
    if (opacity <= 0.001f) {
        // 0% opacity = bare floating LED dots over transparent playfield
        return;
    }

    const float glass_alpha = opacity * 0.94f;
    const float bezel_alpha = std::min(1.0f, opacity * 1.18f + 0.10f);

    for (uint32_t y = 0; y < c.h; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        uint8_t* row = c.px.data() + static_cast<size_t>(y) * c.w * 4;
        for (uint32_t x = 0; x < c.w; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            const float d_out = RoundedRectSDF(px, py, kBezelX0, kBezelY0, kBezelX1, kBezelY1, kBezelRadius);

            // Subtle outer drop shadow just outside bezel
            if (d_out > 0.5f) {
                if (d_out < 14.0f) {
                    const float sh = (1.0f - d_out / 14.0f);
                    const uint8_t a = static_cast<uint8_t>(std::lround(sh * sh * 110.0f * opacity));
                    if (a > 0) {
                        uint8_t* p = row + static_cast<size_t>(x) * 4;
                        p[0] = 0; p[1] = 0; p[2] = 0; p[3] = a;
                    }
                }
                continue;
            }

            const float cov_out = std::clamp(0.5f - d_out, 0.0f, 1.0f);
            const float d_in = d_out + kBezelThickness;

            if (d_in > -0.5f) {
                // Sleek gunmetal bezel rim with metallic top highlight & dark inner groove
                const float ny = (py - kBezelY0) / (kBezelY1 - kBezelY0);
                float base_v = 34.0f + (1.0f - ny) * 18.0f;
                if (d_out > -2.2f) {
                    // Outer specular bevel highlight (strongest along top edge)
                    base_v += (1.0f - ny * 0.8f) * 38.0f;
                } else if (d_in > -2.2f) {
                    // Recessed dark inner bezel lip
                    base_v *= 0.45f;
                }
                const uint8_t rv = static_cast<uint8_t>(std::clamp(static_cast<int>(base_v), 0, 255));
                const uint8_t gv = static_cast<uint8_t>(std::clamp(static_cast<int>(base_v * 1.03f), 0, 255));
                const uint8_t bv = static_cast<uint8_t>(std::clamp(static_cast<int>(base_v * 1.08f), 0, 255));
                const uint8_t av = static_cast<uint8_t>(std::clamp(static_cast<int>(cov_out * bezel_alpha * 255.0f + 0.5f), 0, 255));
                uint8_t* p = row + static_cast<size_t>(x) * 4;
                p[0] = rv; p[1] = gv; p[2] = bv; p[3] = av;
            } else {
                // Smoked-glass DMD interior + subtle diagonal glass reflection sheen
                const float diag = (px / static_cast<float>(c.w)) * 0.85f + (py / static_cast<float>(c.h)) * 0.55f;
                const float sheen = (diag < 0.62f) ? (0.62f - diag) * 16.0f * opacity : 0.0f;
                uint8_t* p = row + static_cast<size_t>(x) * 4;
                p[0] = static_cast<uint8_t>(std::clamp(static_cast<int>(13.0f + sheen), 0, 255));
                p[1] = static_cast<uint8_t>(std::clamp(static_cast<int>(11.0f + sheen * 0.95f), 0, 255));
                p[2] = static_cast<uint8_t>(std::clamp(static_cast<int>(10.0f + sheen * 0.9f), 0, 255));
                p[3] = static_cast<uint8_t>(std::clamp(static_cast<int>(glass_alpha * 255.0f + 0.5f), 0, 255));
            }
        }
    }

    // Subtle unlit circular LED dot grid across the entire smoked-glass matrix
    const Color unlit_dot = {
        44, 29, 17,
        static_cast<uint8_t>(std::clamp(static_cast<int>(opacity * 150.0f + 0.5f), 0, 255))
    };
    for (int r = 0; r < kDotRows; ++r) {
        const float cy = static_cast<float>(kDotOriginY + r * kDotPitch + kDotPitch / 2);
        for (int col = 0; col < kDotCols; ++col) {
            const float cx = static_cast<float>(kDotOriginX + col * kDotPitch + kDotPitch / 2);
            c.FillCircleAA(cx, cy, 1.85f, unlit_dot);
        }
    }
}

void DrawLitLedMatrix(
    Canvas& c,
    const LedMatrix& mat,
    int row_min = 0,
    int row_max = kDotRows - 1,
    float shimmer_col = -1000.0f)
{
    const int r0 = std::max(0, row_min);
    const int r1 = std::min(kDotRows - 1, row_max);

    // 1. Phosphor bloom pass (soft radial halo bleeding across neighboring unlit dots)
    for (int r = r0; r <= r1; ++r) {
        const float cy = static_cast<float>(kDotOriginY + r * kDotPitch + kDotPitch / 2);
        for (int col = 0; col < kDotCols; ++col) {
            const LedStyle st = mat.Get(col, r);
            if (st == LedStyle::Off) continue;

            const auto pal = PaletteFor(st);
            float boost = 1.0f;
            if (shimmer_col > -100.0f) {
                const float ds = (static_cast<float>(col) - shimmer_col) / 14.0f;
                boost += std::exp(-ds * ds * 2.2f) * 0.55f;
            }

            const float cx = static_cast<float>(kDotOriginX + col * kDotPitch + kDotPitch / 2);
            const int rad = 10;
            const int py0 = std::max(0, static_cast<int>(cy) - rad);
            const int py1 = std::min(static_cast<int>(c.h) - 1, static_cast<int>(cy) + rad);
            const int px0 = std::max(0, static_cast<int>(cx) - rad);
            const int px1 = std::min(static_cast<int>(c.w) - 1, static_cast<int>(cx) + rad);

            for (int py = py0; py <= py1; ++py) {
                const float dy = (py + 0.5f) - cy;
                const float dy2 = dy * dy;
                for (int px = px0; px <= px1; ++px) {
                    const float dx = (px + 0.5f) - cx;
                    const float d2 = (dx * dx + dy2) / 100.0f;
                    if (d2 >= 1.0f) continue;
                    const float falloff = (1.0f - d2) * (1.0f - d2);
                    c.AddGlowPixel(px, py, pal.glow_r, pal.glow_g, pal.glow_b, falloff * pal.glow_strength * boost * 0.45f);
                }
            }
        }
    }

    // 2. Crisp glowing circular LED dots + bright hot-core center
    for (int r = r0; r <= r1; ++r) {
        const float cy = static_cast<float>(kDotOriginY + r * kDotPitch + kDotPitch / 2);
        for (int col = 0; col < kDotCols; ++col) {
            const LedStyle st = mat.Get(col, r);
            if (st == LedStyle::Off) continue;

            auto pal = PaletteFor(st);
            if (shimmer_col > -100.0f) {
                const float ds = (static_cast<float>(col) - shimmer_col) / 12.0f;
                const float b = std::exp(-ds * ds * 2.5f);
                if (b > 0.02f) {
                    pal.core.r = static_cast<uint8_t>(std::min(255.0f, pal.core.r + b * 40.0f));
                    pal.core.g = static_cast<uint8_t>(std::min(255.0f, pal.core.g + b * 75.0f));
                    pal.core.b = static_cast<uint8_t>(std::min(255.0f, pal.core.b + b * 120.0f));
                }
            }

            const float cx = static_cast<float>(kDotOriginX + col * kDotPitch + kDotPitch / 2);
            c.FillCircleAA(cx, cy, 2.20f, pal.core);
            if (st != LedStyle::DotInactive) {
                c.FillCircleAA(cx, cy, 1.05f, pal.hot);
            }
        }
    }
}

void DrawDmdPaginationDots(Canvas& c, int page_index, int total_pages, int text_left_col, int footer_row) {
    if (total_pages <= 1) return;
    const float dot_y = static_cast<float>(kDotOriginY + (footer_row + 3) * kDotPitch);
    const float dot1_x = static_cast<float>(kDotOriginX + (text_left_col - 8) * kDotPitch);
    const float dot2_x = static_cast<float>(kDotOriginX + (text_left_col - 4) * kDotPitch);

    const float active_x = (page_index == 0) ? dot1_x : dot2_x;
    for (int y = static_cast<int>(dot_y - 14); y <= static_cast<int>(dot_y + 14); ++y) {
        for (int x = static_cast<int>(active_x - 14); x <= static_cast<int>(active_x + 14); ++x) {
            const float dx = (x + 0.5f) - active_x;
            const float dy = (y + 0.5f) - dot_y;
            const float d2 = (dx * dx + dy * dy) / 144.0f;
            if (d2 < 1.0f) {
                c.AddGlowPixel(x, y, 255, 165, 30, (1.0f - d2) * (1.0f - d2) * 0.55f);
            }
        }
    }

    const Color active = { 255, 212, 86, 255 };
    const Color inactive = { 135, 92, 52, 165 };
    c.FillCircleAA(dot1_x, dot_y, 5.4f, page_index == 0 ? active : inactive);
    c.FillCircleAA(dot2_x, dot_y, 5.4f, page_index == 1 ? active : inactive);
}

// Rasterizes Silkscreen mono at pixel_size=8 (native 1-dot inter-char spacing when tracking=0).
MonoBitmap RasterizeDmdText(const FontFace& font, const std::string& text, int max_cols, bool tabular, int pixel_size = 8, int default_tracking = 0) {
    MonoBitmap bm = font.RasterizeMono(text, pixel_size, default_tracking, tabular);
    if (bm.width <= max_cols) return bm;
    if (default_tracking > 0) {
        bm = font.RasterizeMono(text, pixel_size, 0, tabular);
        if (bm.width <= max_cols) return bm;
    }
    // Truncate cleanly if still wider than column budget
    std::string trimmed = text;
    while (trimmed.size() > 3) {
        trimmed.pop_back();
        bm = font.RasterizeMono(trimmed, pixel_size, 0, tabular);
        if (bm.width <= max_cols) return bm;
    }
    return bm;
}

struct DmdPageData {
    LedMatrix matrix;
    int footer_text_left_col = 52;
    int footer_row = 69;
};

DmdPageData BuildDmdPageMatrix(
    const HighScoreData& data,
    const FontFace& font,
    const std::vector<std::string>& highlights,
    int page_index,
    int total_pages)
{
    DmdPageData page;
    LedMatrix& mat = page.matrix;

    // Header: ★ HIGH SCORES ★ or ★ MODE CHAMPIONS ★
    const std::string title = (page_index == 0) ? "HIGH SCORES" : "MODE CHAMPIONS";
    const MonoBitmap title_bm = font.RasterizeMono(title, 8, 1, false);
    const int star_gap = 4;
    const int star_w = 7;
    const int total_hdr_w = star_w + star_gap + title_bm.width + star_gap + star_w;
    const int hdr_x = std::max(2, (kDotCols - total_hdr_w) / 2);
    const int hdr_row = 4;

    mat.DrawStar(hdr_x, hdr_row, LedStyle::HeaderAmber);
    mat.BlitMono(title_bm, hdr_x + star_w + star_gap, hdr_row + std::max(0, (7 - title_bm.height) / 2), LedStyle::HeaderAmber);
    mat.DrawStar(hdr_x + star_w + star_gap + title_bm.width + star_gap, hdr_row, LedStyle::HeaderAmber);

    if (page_index == 0) {
        if (data.is_hstd_only && !data.high_scores.empty()) {
            const MonoBitmap sub_bm = font.RasterizeMono("HIGH SCORE TO DATE", 8, 1, false);
            mat.BlitMono(sub_bm, (kDotCols - sub_bm.width) / 2, 24, LedStyle::RowAmber);

            const std::string score = ToUpperClean(data.high_scores[0].score_formatted);
            const MonoBitmap sc_bm = font.RasterizeMono(score, 8, 1, true);
            const int sc_scale = (sc_bm.width * 2 <= kDotCols - 12) ? 2 : 1;
            const int sc_w = sc_bm.width * sc_scale;
            mat.BlitMono(sc_bm, (kDotCols - sc_w) / 2, sc_scale == 2 ? 40 : 44, LedStyle::GcGold, sc_scale);
        } else {
            const size_t max_rows = std::min<size_t>(data.high_scores.size(), 5);
            const bool has_gc = (max_rows > 0 && data.high_scores[0].is_grand_champion);

            constexpr int kRankCol = 10;
            constexpr int kInitCol = 28;
            constexpr int kRightCol = 136;

            const int first_row = (total_pages > 1) ? 18 : 20;
            const int row_step = (max_rows <= 4) ? 12 : 10;

            for (size_t i = 0; i < max_rows; ++i) {
                const auto& row = data.high_scores[i];
                const bool is_gc = (i == 0 && has_gc);
                const bool is_hl = MatchesHighlight(row.initials, highlights);

                LedStyle st = LedStyle::RowAmber;
                if (is_hl) st = LedStyle::HighlightCyan;
                else if (is_gc || (!has_gc && i == 0)) st = LedStyle::GcGold;

                int r_y = first_row + static_cast<int>(i) * row_step;
                if (has_gc && i > 0) r_y += 2; // Slight breathing room below GC row

                const std::string rank = is_gc
                    ? "GC"
                    : (std::to_string(has_gc ? i : (i + 1)) + ")");
                const std::string init = row.initials.empty() ? "---" : ToUpperClean(row.initials);
                const std::string score = ToUpperClean(row.score_formatted);

                const MonoBitmap rank_bm = RasterizeDmdText(font, rank, 16, true, 8, 0);
                const MonoBitmap init_bm = RasterizeDmdText(font, init, 28, false, 8, 0);
                const MonoBitmap score_bm = RasterizeDmdText(font, score, 84, true, 8, 0);

                mat.BlitMono(rank_bm, kRankCol, r_y, st);
                mat.BlitMono(init_bm, kInitCol, r_y, st);
                mat.BlitMono(score_bm, kRightCol - score_bm.width, r_y, st);
            }
        }

        if (total_pages > 1) {
            const MonoBitmap ft_bm = font.RasterizeMono("1/2 MODE CHAMPS", 8, 0, false);
            page.footer_row = 69;
            page.footer_text_left_col = (kDotCols - ft_bm.width) / 2 + 5;
            mat.BlitMono(ft_bm, page.footer_text_left_col, page.footer_row, LedStyle::FooterAmber);
        }
    } else {
        // Page 2: Mode Champions (capped at top 5)
        // Strip redundant trailing "CHAMPION"/"CHAMP" FIRST since the page header already says MODE CHAMPIONS.
        const size_t max_rows = std::min<size_t>(data.mode_champions.size(), 5);
        constexpr int kLabelCol = 4;
        constexpr int kRightCol = 142;

        const int row_step = (max_rows <= 3) ? 13 : (max_rows == 4 ? 11 : 10);
        const int total_h = static_cast<int>(max_rows > 0 ? (max_rows - 1) * row_step + 6 : 0);
        const int first_row = 41 - total_h / 2;

        // First pass: measure values so initials align cleanly in a shared column when possible.
        // Use non-tabular commas on Mode Champions values so 10-digit billion scores ("2,600,000,000")
        // fit cleanly in full without ever truncating trailing digits.
        struct RowPre {
            std::string raw_label;
            std::string raw_short;
            std::string init;
            std::string val;
            MonoBitmap val_bm;
            MonoBitmap init_bm;
            bool is_hl = false;
        };
        std::vector<RowPre> rows;
        rows.reserve(max_rows);
        int max_val_w = 0;
        int max_init_w = 0;
        for (size_t i = 0; i < max_rows; ++i) {
            const auto& m = data.mode_champions[i];
            RowPre rp;
            rp.is_hl = MatchesHighlight(m.initials, highlights);
            rp.raw_label = m.label;
            rp.raw_short = m.short_label;
            rp.init = m.initials.empty() ? "---" : ToUpperClean(m.initials);
            rp.val = CompactModeValue(m.value_formatted, 12);
            if (rp.val == "CHAMPION") rp.val = "CHAMP";
            rp.val_bm = RasterizeDmdText(font, rp.val, 72, false, 8, 0);
            rp.init_bm = RasterizeDmdText(font, rp.init, 20, false, 8, 0);
            max_val_w = std::max(max_val_w, rp.val_bm.width);
            max_init_w = std::max(max_init_w, rp.init_bm.width);
            rows.push_back(std::move(rp));
        }

        const int init_col = std::clamp(kRightCol - max_val_w - 3 - max_init_w, 48, 86);
        const int lbl_max_w = std::max(38, init_col - kLabelCol - 3);

        for (size_t i = 0; i < rows.size(); ++i) {
            const auto& rp = rows[i];
            const int r_y = first_row + static_cast<int>(i) * row_step;

            // Measure exact rendered width and only shorten as much as needed to fit lbl_max_w
            std::string lbl = AbbreviateModeLabel(rp.raw_label, rp.raw_short, 24, true);
            MonoBitmap lbl_bm = font.RasterizeMono(lbl, 8, 0, false);
            if (lbl_bm.width > lbl_max_w) {
                // Try compacting "BUY-IN" -> "BUYIN" before dropping characters
                std::string compact_buyin = lbl;
                if (const size_t bp = compact_buyin.find("BUY-IN"); bp != std::string::npos) {
                    compact_buyin.replace(bp, 6, "BUYIN");
                    MonoBitmap try_bm = font.RasterizeMono(compact_buyin, 8, 0, false);
                    if (try_bm.width <= lbl_max_w) {
                        lbl = compact_buyin;
                        lbl_bm = std::move(try_bm);
                    }
                }
            }
            for (size_t cap = std::min<size_t>(lbl.size(), 20); lbl_bm.width > lbl_max_w && cap >= 6; --cap) {
                std::string cand = AbbreviateModeLabel(rp.raw_label, rp.raw_short, cap, true);
                if (const size_t bp = cand.find("BUY-IN"); bp != std::string::npos && cap <= 9) {
                    cand.replace(bp, 6, "BUYIN");
                }
                MonoBitmap try_bm = font.RasterizeMono(cand, 8, 0, false);
                if (try_bm.width <= lbl_max_w) {
                    lbl = std::move(cand);
                    lbl_bm = std::move(try_bm);
                    break;
                }
            }
            if (lbl_bm.width > lbl_max_w) {
                lbl_bm = RasterizeDmdText(font, lbl, lbl_max_w, false, 8, 0);
            }

            mat.BlitMono(lbl_bm, kLabelCol, r_y, rp.is_hl ? LedStyle::HighlightCyan : LedStyle::RowAmber);
            mat.BlitMono(rp.init_bm, init_col, r_y, rp.is_hl ? LedStyle::HighlightCyan : LedStyle::GcGold);
            mat.BlitMono(rp.val_bm, kRightCol - rp.val_bm.width, r_y, rp.is_hl ? LedStyle::HighlightCyan : LedStyle::RowAmber);
        }

        if (total_pages > 1) {
            const MonoBitmap ft_bm = font.RasterizeMono("2/2 HIGH SCORES", 8, 0, false);
            page.footer_row = 69;
            page.footer_text_left_col = (kDotCols - ft_bm.width) / 2 + 5;
            mat.BlitMono(ft_bm, page.footer_text_left_col, page.footer_row, LedStyle::FooterAmber);
        }
    }

    return page;
}

// Header band sub-rect covering rows 0..14 of the LED matrix (compact shimmer region)
constexpr uint32_t kDmdShimmerX = 36;
constexpr uint32_t kDmdShimmerY = 30;
constexpr uint32_t kDmdShimmerW = 888;
constexpr uint32_t kDmdShimmerH = 92;

void AppendDmdShimmerSubFrames(
    const Canvas& backdrop_only,
    const DmdPageData& page,
    std::vector<ApngFrame>& frames,
    std::vector<DebugFrameSnapshot>* debug_frames,
    const std::string& debug_prefix)
{
    constexpr int kSteps = 8;
    for (int i = 1; i <= kSteps; ++i) {
        Canvas frame = backdrop_only;
        const float phase = static_cast<float>(i - 1) / static_cast<float>(kSteps - 1);
        const float shimmer_col = 18.0f + phase * (static_cast<float>(kDotCols) - 36.0f);
        // Only re-render header rows (0..14) inside the shimmer band for speed & compactness
        DrawLitLedMatrix(frame, page.matrix, 0, 14, shimmer_col);
        frames.push_back(MakeSubRectFrame(frame, kDmdShimmerX, kDmdShimmerY, kDmdShimmerW, kDmdShimmerH, 90, kApngDisposeOpPrevious));
        if (debug_frames != nullptr && i == 4) {
            // For debug snapshot, draw full frame so user sees complete card at shimmer midpoint
            Canvas dbg = backdrop_only;
            DrawLitLedMatrix(dbg, page.matrix, 0, 14, shimmer_col);
            DrawLitLedMatrix(dbg, page.matrix, 15, kDotRows - 1, -1000.0f);
            debug_frames->push_back({ debug_prefix + "_shimmer_mid", dbg.w, dbg.h, dbg.px });
        }
    }
    // Frame-delay dedupe hold (1x1 pixel = ~40 bytes)
    Canvas hold_px = backdrop_only;
    frames.push_back(MakeSubRectFrame(hold_px, 0, 0, 1, 1, 1400, kApngDisposeOpNone));
}

} // namespace

bool RenderDmdCardApng(
    const HighScoreData& data,
    const RenderSettings& settings,
    const std::filesystem::path& assets_dir,
    std::vector<uint8_t>& out_apng_bytes,
    std::string& error_out,
    std::vector<DebugFrameSnapshot>* debug_frames)
{
    FontFace dmd_font;
    if (!dmd_font.Load(assets_dir / "fonts" / "Silkscreen-Regular.ttf", error_out)) {
        return false;
    }

    const auto highlights = ParseHighlightInitials(settings.highlight_initials);
    const bool two_pages = !data.mode_champions.empty() || settings.force_two_page_smoke;
    const int total_pages = two_pages ? 2 : 1;

    // Pre-render smoked-glass bezel + unlit dot grid once (reused for Page 1, Page 2, and shimmer sub-rects!)
    Canvas backdrop;
    DrawDmdBezelAndGlass(backdrop, settings.background_opacity);

    // Page 1
    const DmdPageData p1_data = BuildDmdPageMatrix(data, dmd_font, highlights, 0, total_pages);
    Canvas p1_rest = backdrop;
    DrawLitLedMatrix(p1_rest, p1_data.matrix);
    DrawDmdPaginationDots(p1_rest, 0, total_pages, p1_data.footer_text_left_col, p1_data.footer_row);

    if (debug_frames != nullptr) {
        debug_frames->push_back({ "dmd_page1", p1_rest.w, p1_rest.h, p1_rest.px });
    }

    std::vector<ApngFrame> frames;
    frames.push_back(MakeFullFrame(p1_rest, 2200, kApngDisposeOpNone));
    AppendDmdShimmerSubFrames(backdrop, p1_data, frames, debug_frames, "dmd_p1");

    if (two_pages) {
        const DmdPageData p2_data = BuildDmdPageMatrix(data, dmd_font, highlights, 1, total_pages);
        Canvas p2_rest = backdrop;
        DrawLitLedMatrix(p2_rest, p2_data.matrix);
        DrawDmdPaginationDots(p2_rest, 1, total_pages, p2_data.footer_text_left_col, p2_data.footer_row);

        if (debug_frames != nullptr) {
            debug_frames->push_back({ "dmd_page2", p2_rest.w, p2_rest.h, p2_rest.px });
        }

        // Crossfade Page 1 -> Page 2 over dirty content bounding box (3 intermediate frames x 100ms)
        uint32_t dx = 0, dy = 0, dw = kCardWidth, dh = kCardHeight;
        ComputeDiffBounds(p1_rest.px, p2_rest.px, kCardWidth, kCardHeight, dx, dy, dw, dh);

        for (int i = 1; i <= 3; ++i) {
            const float t = static_cast<float>(i) / 4.0f;
            ApngFrame cf;
            cf.width = dw;
            cf.height = dh;
            cf.x_offset = dx;
            cf.y_offset = dy;
            cf.delay_num = 100;
            cf.delay_den = 1000;
            cf.dispose_op = kApngDisposeOpNone;
            cf.blend_op = kApngBlendOpSource;
            cf.rgba = CrossfadeSubRectRgba(p1_rest, p2_rest, dx, dy, dw, dh, t);
            if (debug_frames != nullptr && i == 2) {
                debug_frames->push_back({ "dmd_crossfade_mid", kCardWidth, kCardHeight, CrossfadeRgba(p1_rest.px, p2_rest.px, t) });
            }
            frames.push_back(std::move(cf));
        }

        frames.push_back(MakeSubRectFrame(p2_rest, dx, dy, dw, dh, 2200, kApngDisposeOpNone));
        AppendDmdShimmerSubFrames(backdrop, p2_data, frames, debug_frames, "dmd_p2");

        // Crossfade Page 2 -> Page 1 (3 intermediate frames x 100ms)
        for (int i = 1; i <= 3; ++i) {
            const float t = static_cast<float>(i) / 4.0f;
            ApngFrame cf;
            cf.width = dw;
            cf.height = dh;
            cf.x_offset = dx;
            cf.y_offset = dy;
            cf.delay_num = 100;
            cf.delay_den = 1000;
            cf.dispose_op = kApngDisposeOpNone;
            cf.blend_op = kApngBlendOpSource;
            cf.rgba = CrossfadeSubRectRgba(p2_rest, p1_rest, dx, dy, dw, dh, t);
            frames.push_back(std::move(cf));
        }
    }

    return EncodeApng(kCardWidth, kCardHeight, frames, 0, out_apng_bytes, error_out);
}

} // namespace hsc::render
