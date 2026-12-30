#include "font_engine.h"
#include "render_common.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

namespace hsc::render {

namespace {

// Style 1: Minimalist Floating HUD (matching docs\concepts\style1_floating_hud.jpg)
// Canvas: 960 x 540, 4% safe inset (38px horizontal, 22px vertical).
constexpr uint32_t kHudShimmerX = 64;
constexpr uint32_t kHudShimmerY = 78;
constexpr uint32_t kHudShimmerW = 832;
constexpr uint32_t kHudShimmerH = 36;
constexpr int kHudRuleY = 95;

struct HudFonts {
    FontFace semibold;
    FontFace bold;

    bool Load(const std::filesystem::path& assets_dir, std::string& error_out) {
        const auto fonts_dir = assets_dir / "fonts";
        if (!semibold.Load(fonts_dir / "Inter-SemiBold.ttf", error_out)) {
            return false;
        }
        if (!bold.Load(fonts_dir / "Inter-Bold.ttf", error_out)) {
            return false;
        }
        return true;
    }
};

void DrawHudFeatheredScrim(Canvas& c, int opacity_pct) {
    const float opacity = std::clamp(opacity_pct, 0, 100) / 100.0f;
    if (opacity <= 0.001f) return;

    const float cx = c.w * 0.5f;
    const float cy = c.h * 0.5f;
    const float rx = c.w * 0.482f; // Leaves ~17px soft fade before frame border
    const float ry = c.h * 0.478f;
    const float peak_alpha = opacity * 0.87f;

    // Subtle warm golden overhead halo behind the header (very soft, matches concept glow)
    const float glow_cx = cx;
    const float glow_cy = 95.0f;

    for (uint32_t y = 0; y < c.h; ++y) {
        const float ny = std::abs((static_cast<float>(y) + 0.5f - cy) / ry);
        if (ny >= 1.0f) continue;
        const float ny4 = ny * ny * ny * ny;
        const float dy_g = (static_cast<float>(y) + 0.5f - glow_cy) / 88.0f;

        uint8_t* row = c.px.data() + static_cast<size_t>(y) * c.w * 4;
        for (uint32_t x = 0; x < c.w; ++x) {
            const float nx = std::abs((static_cast<float>(x) + 0.5f - cx) / rx);
            if (nx >= 1.0f) continue;
            const float nx4 = nx * nx * nx * nx;
            const float d = std::pow(nx4 * nx + ny4 * ny, 0.2f); // p=5 superellipse
            if (d >= 1.0f) continue;

            // Smooth S-curve feather across outer 22% of the scrim so edges vanish into playfield art
            float edge = 1.0f;
            if (d > 0.76f) {
                const float t = (1.0f - d) / 0.24f;
                edge = t * t * (3.0f - 2.0f * t);
            }

            // Subtle vertical vignette: slightly richer in the middle-upper area
            const float v_mod = 0.92f + 0.08f * (1.0f - ny);
            const float a = std::clamp(edge * peak_alpha * v_mod, 0.0f, 1.0f);
            if (a <= 0.002f) continue;

            const float dx_g = (static_cast<float>(x) + 0.5f - glow_cx) / 260.0f;
            const float g_dist2 = dx_g * dx_g + dy_g * dy_g;
            const float warm = (g_dist2 < 1.0f) ? (1.0f - g_dist2) * (1.0f - g_dist2) * 0.22f * opacity : 0.0f;

            uint8_t* p = row + static_cast<size_t>(x) * 4;
            p[0] = static_cast<uint8_t>(std::clamp(static_cast<int>(11.0f + warm * 120.0f + 0.5f), 0, 255));
            p[1] = static_cast<uint8_t>(std::clamp(static_cast<int>(15.0f + warm * 92.0f + 0.5f), 0, 255));
            p[2] = static_cast<uint8_t>(std::clamp(static_cast<int>(24.0f + warm * 24.0f + 0.5f), 0, 255));
            p[3] = static_cast<uint8_t>(std::clamp(static_cast<int>(a * 255.0f + 0.5f), 0, 255));
        }
    }
}

void DrawTaperedDivider(Canvas& c, int x0, int x1, int y, Color base_color, int thickness = 1) {
    const float half_w = static_cast<float>(x1 - x0) * 0.5f;
    const float mid = static_cast<float>(x0 + x1) * 0.5f;
    for (int x = x0; x <= x1; ++x) {
        const float u = std::abs(static_cast<float>(x) - mid) / half_w;
        float taper = 1.0f;
        if (u > 0.72f) {
            const float t = std::clamp((1.0f - u) / 0.28f, 0.0f, 1.0f);
            taper = t * t * (3.0f - 2.0f * t);
        }
        Color pc = base_color;
        pc.a = static_cast<uint8_t>(std::lround(base_color.a * taper));
        for (int dy = 0; dy < thickness; ++dy) {
            c.BlendPixel(x, y + dy, pc);
        }
    }
}

// Draws the luminous gold header hairline + optional animated light-sweep shimmer.
// sweep_phase < 0.0f renders the serene resting glow; [0.0..1.0] sweeps a bright highlight across the bar.
void DrawGoldHeaderRule(Canvas& c, float sweep_phase) {
    const int x0 = 84;
    const int x1 = 876;
    const float mid = 480.0f;
    const float half_w = static_cast<float>(x1 - x0) * 0.5f;
    const bool sweeping = (sweep_phase >= 0.0f && sweep_phase <= 1.0f);
    const float sweep_x = static_cast<float>(x0) + sweep_phase * static_cast<float>(x1 - x0);

    // 1. Soft golden bloom halo around the rule
    for (int y = kHudRuleY - 12; y <= kHudRuleY + 12; ++y) {
        const float dy = static_cast<float>(y - kHudRuleY) / 12.0f;
        const float vy = std::exp(-dy * dy * 4.2f);
        for (int x = x0; x <= x1; ++x) {
            const float u = std::abs(static_cast<float>(x) - mid) / half_w;
            const float edge = std::clamp(1.0f - u * u, 0.0f, 1.0f);
            const float center_glow = std::exp(-u * u * 5.0f) * 0.26f;
            float sweep_glow = 0.0f;
            if (sweeping) {
                const float ds = (static_cast<float>(x) - sweep_x) / 86.0f;
                sweep_glow = std::exp(-ds * ds * 3.0f) * 0.42f * edge;
            }
            const float strength = (center_glow * edge + sweep_glow) * vy;
            if (strength > 0.004f) {
                c.AddGlowPixel(x, y, 255, 224, 130, strength);
            }
        }
    }

    // 2. Crisp 2px tapered gold hairline core
    for (int x = x0; x <= x1; ++x) {
        const float u = std::abs(static_cast<float>(x) - mid) / half_w;
        const float taper = std::clamp(1.0f - u * u * u, 0.0f, 1.0f);
        const float center_boost = std::exp(-u * u * 6.0f) * 0.45f;
        float sweep_boost = 0.0f;
        if (sweeping) {
            const float ds = (static_cast<float>(x) - sweep_x) / 68.0f;
            sweep_boost = std::exp(-ds * ds * 3.5f);
        }
        const float hot = std::min(1.0f, center_boost + sweep_boost);
        const uint8_t r = static_cast<uint8_t>(std::min(255.0f, 224.0f + hot * 31.0f));
        const uint8_t g = static_cast<uint8_t>(std::min(255.0f, 186.0f + hot * 64.0f));
        const uint8_t b = static_cast<uint8_t>(std::min(255.0f, 82.0f + hot * 150.0f));
        const uint8_t a = static_cast<uint8_t>(std::clamp(taper * (185.0f + hot * 70.0f), 0.0f, 255.0f));
        c.BlendPixel(x, kHudRuleY, {r, g, b, a});
        c.BlendPixel(x, kHudRuleY + 1, {r, g, b, static_cast<uint8_t>(a * 0.72f)});
    }
}

void DrawHighlightRowBacking(Canvas& c, int x0, int x1, int y_top, int y_bot, Color tint, Color bar_col) {
    const float w = static_cast<float>(x1 - x0);
    for (int y = y_top; y <= y_bot; ++y) {
        const float yn = static_cast<float>(y - y_top) / std::max(1, y_bot - y_top);
        const float v_fade = 1.0f - std::abs(yn * 2.0f - 1.0f) * 0.25f;
        for (int x = x0; x <= x1; ++x) {
            const float xn = static_cast<float>(x - x0) / w;
            float h_fade = 1.0f;
            if (xn > 0.78f) {
                h_fade = std::clamp((1.0f - xn) / 0.22f, 0.0f, 1.0f);
            }
            Color pc = tint;
            pc.a = static_cast<uint8_t>(std::lround(tint.a * v_fade * h_fade));
            c.BlendPixel(x, y, pc);
        }
    }
    // Crisp glowing left accent tick
    c.FillRect(x0, y_top + 4, 4, std::max(4, (y_bot - y_top) - 8), bar_col);
}

void DrawHudPaginationFooter(Canvas& c, const HudFonts& fonts, int page_index, int total_pages, const std::string& label_text) {
    if (total_pages <= 1) return;
    const float cx = c.w * 0.5f;
    const float dot_y = 472.0f;
    const float dot_r = 5.8f;

    const Color active_dot = { 246, 206, 94, 255 };
    const Color inactive_dot = { 175, 184, 202, 130 };

    // Subtle glow behind active dot
    const float active_x = (page_index == 0) ? (cx - 13.0f) : (cx + 13.0f);
    for (int y = static_cast<int>(dot_y - 14); y <= static_cast<int>(dot_y + 14); ++y) {
        for (int x = static_cast<int>(active_x - 14); x <= static_cast<int>(active_x + 14); ++x) {
            const float dx = (x + 0.5f) - active_x;
            const float dy = (y + 0.5f) - dot_y;
            const float d2 = (dx * dx + dy * dy) / 144.0f;
            if (d2 < 1.0f) {
                c.AddGlowPixel(x, y, 250, 212, 102, (1.0f - d2) * (1.0f - d2) * 0.42f);
            }
        }
    }

    c.FillCircleAA(cx - 13.0f, dot_y, dot_r, page_index == 0 ? active_dot : inactive_dot);
    c.FillCircleAA(cx + 13.0f, dot_y, dot_r, page_index == 1 ? active_dot : inactive_dot);

    const std::string lbl = ToUpperClean(label_text);
    const int lw = fonts.semibold.MeasureWidth(lbl, 14, 2.6f, false);
    TextShadow sh;
    sh.offset_y = 1;
    sh.blur_radius = 3;
    sh.color = { 0, 0, 0, 195 };
    fonts.semibold.DrawTextAA(c, lbl, (static_cast<int>(c.w) - lw) / 2, 502, 14, { 215, 222, 236, 200 }, 2.6f, false, sh);
}

int FitFontSize(const FontFace& font, const std::string& text, int max_px, int max_size, int min_size, float tracking, bool tabular) {
    for (int sz = max_size; sz >= min_size; sz -= 2) {
        if (font.MeasureWidth(text, sz, tracking, tabular) <= max_px) {
            return sz;
        }
    }
    return min_size;
}

Canvas RenderHudPageBase(
    const HighScoreData& data,
    const RenderSettings& settings,
    const HudFonts& fonts,
    const std::vector<std::string>& highlights,
    int page_index,
    int total_pages)
{
    Canvas c;
    DrawHudFeatheredScrim(c, settings.background_opacity);

    const Color gold_header = { 242, 212, 126, 255 };
    const Color gold_gc     = { 246, 214, 118, 255 };
    const Color gold_micro  = { 232, 198, 102, 240 };
    const Color white_row   = { 246, 248, 253, 255 };
    const Color cyan_hl     = { 130, 236, 255, 255 };
    const Color muted_lbl   = { 216, 224, 238, 240 };

    const bool low_bg = (settings.background_opacity < 30);
    TextShadow shadow_lg;
    shadow_lg.offset_x = 0;
    shadow_lg.offset_y = 3;
    shadow_lg.blur_radius = low_bg ? 7 : 5;
    shadow_lg.color = { 0, 0, 0, low_bg ? static_cast<uint8_t>(245) : static_cast<uint8_t>(215) };

    TextShadow shadow_sm;
    shadow_sm.offset_x = 0;
    shadow_sm.offset_y = 2;
    shadow_sm.blur_radius = low_bg ? 5 : 4;
    shadow_sm.color = { 0, 0, 0, low_bg ? static_cast<uint8_t>(235) : static_cast<uint8_t>(200) };

    // Header title
    const std::string header = (page_index == 0) ? "HIGH SCORES" : "MODE CHAMPIONS";
    const int hw = fonts.semibold.MeasureWidth(header, 34, 7.0f, false);
    fonts.semibold.DrawTextAA(c, header, (static_cast<int>(c.w) - hw) / 2, 74, 34, gold_header, 7.0f, false, shadow_sm);

    if (!settings.smoke_banner.empty()) {
        const std::string b = ToUpperClean(settings.smoke_banner);
        const int bw = fonts.semibold.MeasureWidth(b, 14, 1.5f, false);
        fonts.semibold.DrawTextAA(c, b, 884 - bw, 46, 14, { 195, 205, 220, 185 }, 1.5f, false, shadow_sm);
    }

    if (page_index == 0) {
        if (data.is_hstd_only && !data.high_scores.empty()) {
            // Compact centered Early-SS HSTD-only layout
            const std::string sub = "HIGH SCORE TO DATE";
            const int sw = fonts.semibold.MeasureWidth(sub, 24, 4.5f, false);
            fonts.semibold.DrawTextAA(c, sub, (static_cast<int>(c.w) - sw) / 2, 224, 24, gold_micro, 4.5f, false, shadow_sm);

            const std::string score = ToUpperClean(data.high_scores[0].score_formatted);
            const int score_sz = FitFontSize(fonts.bold, score, 780, 76, 44, 0.0f, true);
            const int scw = fonts.bold.MeasureWidth(score, score_sz, 0.0f, true);
            fonts.bold.DrawTextAA(c, score, (static_cast<int>(c.w) - scw) / 2, 326, score_sz, gold_gc, 0.0f, true, shadow_lg);

            DrawTaperedDivider(c, 220, 740, 366, { 228, 198, 110, 115 }, 1);
        } else {
            const size_t max_rows = std::min<size_t>(data.high_scores.size(), 5);
            const bool has_gc = (max_rows > 0 && data.high_scores[0].is_grand_champion);

            constexpr int kLeftX = 82;
            constexpr int kInitX = 186;
            constexpr int kRightX = 878;

            if (has_gc) {
                // Grand Champion section
                const auto& gc = data.high_scores[0];
                const bool gc_hl = MatchesHighlight(gc.initials, highlights);
                if (gc_hl) {
                    DrawHighlightRowBacking(c, kLeftX - 16, kRightX + 12, 126, 214, { 246, 210, 95, 34 }, gold_gc);
                }

                fonts.semibold.DrawTextAA(c, "GRAND CHAMPION", kLeftX, 146, 17, gold_micro, 2.2f, false, shadow_sm);

                const std::string gc_init = gc.initials.empty() ? "---" : ToUpperClean(gc.initials);
                const std::string gc_score = ToUpperClean(gc.score_formatted);
                const int gc_init_sz = FitFontSize(fonts.bold, gc_init, 260, 52, 34, 0.5f, false);
                const int gc_score_sz = FitFontSize(fonts.bold, gc_score, 520, 52, 36, 0.0f, true);

                fonts.bold.DrawTextAA(c, gc_init, kLeftX, 204, gc_init_sz, gold_gc, 0.5f, false, shadow_lg);
                const int scw = fonts.bold.MeasureWidth(gc_score, gc_score_sz, 0.0f, true);
                fonts.bold.DrawTextAA(c, gc_score, kRightX - scw, 204, gc_score_sz, gold_gc, 0.0f, true, shadow_lg);

                // Divider separating GC from #1-#4
                DrawTaperedDivider(c, kLeftX, kRightX, 228, { 222, 204, 152, 105 }, 1);

                // Ranked rows #1..#4
                const int start_y = (total_pages > 1) ? 280 : 288;
                const int row_step = (total_pages > 1) ? 56 : 60;
                for (size_t i = 1; i < max_rows; ++i) {
                    const auto& row = data.high_scores[i];
                    const int baseline_y = start_y + static_cast<int>(i - 1) * row_step;
                    const bool is_hl = MatchesHighlight(row.initials, highlights);
                    const Color text_col = is_hl ? cyan_hl : white_row;

                    if (is_hl) {
                        DrawHighlightRowBacking(c, kLeftX - 16, kRightX + 12, baseline_y - 38, baseline_y + 12, { 90, 215, 255, 36 }, cyan_hl);
                    }

                    const std::string rank = "#" + std::to_string(i);
                    const std::string init = row.initials.empty() ? "---" : ToUpperClean(row.initials);
                    const std::string score = ToUpperClean(row.score_formatted);

                    const int init_sz = FitFontSize(fonts.bold, init, 210, 42, 28, 0.5f, false);
                    const int score_sz = FitFontSize(fonts.bold, score, 470, 42, 30, 0.0f, true);

                    fonts.bold.DrawTextAA(c, rank, kLeftX, baseline_y, 42, text_col, 0.0f, true, shadow_lg);
                    fonts.bold.DrawTextAA(c, init, kInitX, baseline_y, init_sz, text_col, 0.5f, false, shadow_lg);
                    const int rw = fonts.bold.MeasureWidth(score, score_sz, 0.0f, true);
                    fonts.bold.DrawTextAA(c, score, kRightX - rw, baseline_y, score_sz, text_col, 0.0f, true, shadow_lg);
                }
            } else {
                // Non-GC leaderboard (e.g. VPReg or 4-row Bally 6803): #1 highlighted subtly in warm gold or crisp uniform rows
                const int start_y = (total_pages > 1) ? 168 : 178;
                const int row_step = (max_rows <= 4) ? 74 : ((total_pages > 1) ? 66 : 70);
                for (size_t i = 0; i < max_rows; ++i) {
                    const auto& row = data.high_scores[i];
                    const int baseline_y = start_y + static_cast<int>(i) * row_step;
                    const bool is_hl = MatchesHighlight(row.initials, highlights);
                    const Color text_col = is_hl ? cyan_hl : ((i == 0) ? gold_gc : white_row);

                    if (is_hl) {
                        DrawHighlightRowBacking(c, kLeftX - 16, kRightX + 12, baseline_y - 40, baseline_y + 14, { 90, 215, 255, 36 }, cyan_hl);
                    }

                    const std::string rank = "#" + std::to_string(i + 1);
                    const std::string init = row.initials.empty() ? "---" : ToUpperClean(row.initials);
                    const std::string score = ToUpperClean(row.score_formatted);

                    const int base_sz = (i == 0) ? 46 : 42;
                    const int init_sz = FitFontSize(fonts.bold, init, 210, base_sz, 28, 0.5f, false);
                    const int score_sz = FitFontSize(fonts.bold, score, 470, base_sz, 30, 0.0f, true);

                    fonts.bold.DrawTextAA(c, rank, kLeftX, baseline_y, base_sz, text_col, 0.0f, true, shadow_lg);
                    fonts.bold.DrawTextAA(c, init, kInitX, baseline_y, init_sz, text_col, 0.5f, false, shadow_lg);
                    const int rw = fonts.bold.MeasureWidth(score, score_sz, 0.0f, true);
                    fonts.bold.DrawTextAA(c, score, kRightX - rw, baseline_y, score_sz, text_col, 0.0f, true, shadow_lg);

                    if (i == 0 && max_rows > 1) {
                        DrawTaperedDivider(c, kLeftX, kRightX, baseline_y + 22, { 222, 204, 152, 95 }, 1);
                    }
                }
            }
        }
        DrawHudPaginationFooter(c, fonts, 0, total_pages, "MODE CHAMPIONS");
    } else {
        // Page 2: Mode Champions (capped at top 5)
        const size_t max_rows = std::min<size_t>(data.mode_champions.size(), 5);
        constexpr int kLeftX = 76;
        constexpr int kInitX = 486;
        constexpr int kRightX = 884;

        const int row_step = (max_rows <= 3) ? 84 : (max_rows == 4 ? 72 : 62);
        const int total_h = static_cast<int>(max_rows > 0 ? (max_rows - 1) * row_step : 0);
        const int start_y = 290 - total_h / 2;

        for (size_t i = 0; i < max_rows; ++i) {
            const auto& m = data.mode_champions[i];
            const int baseline_y = start_y + static_cast<int>(i) * row_step;
            const bool is_hl = MatchesHighlight(m.initials, highlights);

            if (is_hl) {
                DrawHighlightRowBacking(c, kLeftX - 14, kRightX + 12, baseline_y - 30, baseline_y + 12, { 90, 215, 255, 34 }, cyan_hl);
            }

            const std::string lbl = AbbreviateModeLabel(m.label, m.short_label, 22);
            const std::string init = m.initials.empty() ? "---" : ToUpperClean(m.initials);
            const std::string val = ToUpperClean(m.value_formatted);

            const int lbl_sz = FitFontSize(fonts.semibold, lbl, 390, 26, 18, 0.8f, false);
            const int init_sz = FitFontSize(fonts.bold, init, 125, 28, 20, 0.5f, false);
            const int val_sz = FitFontSize(fonts.bold, val, 265, 28, 19, 0.0f, true);

            fonts.semibold.DrawTextAA(c, lbl, kLeftX, baseline_y, lbl_sz, is_hl ? cyan_hl : muted_lbl, 0.8f, false, shadow_sm);
            fonts.bold.DrawTextAA(c, init, kInitX, baseline_y, init_sz, is_hl ? cyan_hl : gold_gc, 0.5f, false, shadow_sm);
            const int vw = fonts.bold.MeasureWidth(val, val_sz, 0.0f, true);
            fonts.bold.DrawTextAA(c, val, kRightX - vw, baseline_y, val_sz, is_hl ? cyan_hl : white_row, 0.0f, true, shadow_sm);

            if (i + 1 < max_rows) {
                DrawTaperedDivider(c, kLeftX, kRightX, baseline_y + (row_step / 2) - 4, { 180, 190, 210, 48 }, 1);
            }
        }

        DrawHudPaginationFooter(c, fonts, 1, total_pages, "HIGH SCORES");
    }

    return c;
}

void AppendHudShimmerSubFrames(
    const Canvas& base_without_rule,
    std::vector<ApngFrame>& frames,
    std::vector<DebugFrameSnapshot>* debug_frames,
    const std::string& debug_prefix)
{
    constexpr int kSteps = 8;
    for (int i = 1; i <= kSteps; ++i) {
        Canvas frame = base_without_rule;
        const float phase = static_cast<float>(i - 1) / static_cast<float>(kSteps - 1);
        DrawGoldHeaderRule(frame, phase);
        frames.push_back(MakeSubRectFrame(frame, kHudShimmerX, kHudShimmerY, kHudShimmerW, kHudShimmerH, 90, kApngDisposeOpPrevious));
        if (debug_frames != nullptr && i == 4) {
            debug_frames->push_back({ debug_prefix + "_shimmer_mid", frame.w, frame.h, frame.px });
        }
    }
    // Frame-delay dedupe: tiny 1x1 unchanged pixel holds the restored base canvas for 1400ms (~40 bytes!)
    Canvas rest = base_without_rule;
    DrawGoldHeaderRule(rest, -1.0f);
    frames.push_back(MakeSubRectFrame(rest, 0, 0, 1, 1, 1400, kApngDisposeOpNone));
}

} // namespace

bool RenderHudCardApng(
    const HighScoreData& data,
    const RenderSettings& settings,
    const std::filesystem::path& assets_dir,
    std::vector<uint8_t>& out_apng_bytes,
    std::string& error_out,
    std::vector<DebugFrameSnapshot>* debug_frames)
{
    HudFonts fonts;
    if (!fonts.Load(assets_dir, error_out)) {
        return false;
    }

    const auto highlights = ParseHighlightInitials(settings.highlight_initials);
    const bool two_pages = !data.mode_champions.empty() || settings.force_two_page_smoke;
    const int total_pages = two_pages ? 2 : 1;

    // Render Page 1 base (without rule, so we can draw resting + shimmer cleanly without compounding glow)
    Canvas p1_no_rule = RenderHudPageBase(data, settings, fonts, highlights, 0, total_pages);
    Canvas p1_rest = p1_no_rule;
    DrawGoldHeaderRule(p1_rest, -1.0f);

    if (debug_frames != nullptr) {
        debug_frames->push_back({ "hud_page1", p1_rest.w, p1_rest.h, p1_rest.px });
    }

    std::vector<ApngFrame> frames;
    frames.push_back(MakeFullFrame(p1_rest, 2200, kApngDisposeOpNone));
    AppendHudShimmerSubFrames(p1_no_rule, frames, debug_frames, "hud_p1");

    if (two_pages) {
        Canvas p2_no_rule = RenderHudPageBase(data, settings, fonts, highlights, 1, total_pages);
        Canvas p2_rest = p2_no_rule;
        DrawGoldHeaderRule(p2_rest, -1.0f);

        if (debug_frames != nullptr) {
            debug_frames->push_back({ "hud_page2", p2_rest.w, p2_rest.h, p2_rest.px });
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
                debug_frames->push_back({ "hud_crossfade_mid", kCardWidth, kCardHeight, CrossfadeRgba(p1_rest.px, p2_rest.px, t) });
            }
            frames.push_back(std::move(cf));
        }

        // Page 2 hold (sub-rect onto identical scrim backdrop!) + shimmer sweep
        frames.push_back(MakeSubRectFrame(p2_rest, dx, dy, dw, dh, 2200, kApngDisposeOpNone));
        AppendHudShimmerSubFrames(p2_no_rule, frames, debug_frames, "hud_p2");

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
