#pragma once

#include "hsc/apng_encoder.h"
#include "hsc/card_renderer.h"
#include "hsc/content_hash.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace hsc::render {

struct Color {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;
};

struct Canvas {
    uint32_t w = kCardWidth;
    uint32_t h = kCardHeight;
    std::vector<uint8_t> px;

    Canvas(uint32_t width = kCardWidth, uint32_t height = kCardHeight)
        : w(width), h(height), px(static_cast<size_t>(width) * height * 4, 0) {}

    inline void BlendPixel(int x, int y, Color c) {
        if (x < 0 || y < 0 || x >= static_cast<int>(w) || y >= static_cast<int>(h) || c.a == 0) {
            return;
        }
        const size_t idx = (static_cast<size_t>(y) * w + static_cast<size_t>(x)) * 4;
        const float sa = c.a / 255.0f;
        const float da = px[idx + 3] / 255.0f;
        const float out_a = sa + da * (1.0f - sa);
        if (out_a <= 0.0001f) {
            px[idx] = px[idx + 1] = px[idx + 2] = px[idx + 3] = 0;
            return;
        }
        const float inv_out = 1.0f / out_a;
        const float oma = 1.0f - sa;
        const float out_r = (c.r * sa + px[idx + 0] * da * oma) * inv_out;
        const float out_g = (c.g * sa + px[idx + 1] * da * oma) * inv_out;
        const float out_b = (c.b * sa + px[idx + 2] * da * oma) * inv_out;
        px[idx + 0] = static_cast<uint8_t>(std::clamp(static_cast<int>(out_r + 0.5f), 0, 255));
        px[idx + 1] = static_cast<uint8_t>(std::clamp(static_cast<int>(out_g + 0.5f), 0, 255));
        px[idx + 2] = static_cast<uint8_t>(std::clamp(static_cast<int>(out_b + 0.5f), 0, 255));
        px[idx + 3] = static_cast<uint8_t>(std::clamp(static_cast<int>(out_a * 255.0f + 0.5f), 0, 255));
    }

    // Additive-tinted glow blend that preserves transparency cleanly
    inline void AddGlowPixel(int x, int y, uint8_t r, uint8_t g, uint8_t b, float strength) {
        if (x < 0 || y < 0 || x >= static_cast<int>(w) || y >= static_cast<int>(h) || strength <= 0.001f) {
            return;
        }
        const float s = std::clamp(strength, 0.0f, 1.0f);
        const size_t idx = (static_cast<size_t>(y) * w + static_cast<size_t>(x)) * 4;
        const float da = px[idx + 3] / 255.0f;
        const float out_a = std::min(1.0f, da + s * (1.0f - da));
        if (out_a <= 0.0001f) return;
        const float dr = px[idx + 0] * da + r * s;
        const float dg = px[idx + 1] * da + g * s;
        const float db = px[idx + 2] * da + b * s;
        px[idx + 0] = static_cast<uint8_t>(std::clamp(static_cast<int>(dr / out_a + 0.5f), 0, 255));
        px[idx + 1] = static_cast<uint8_t>(std::clamp(static_cast<int>(dg / out_a + 0.5f), 0, 255));
        px[idx + 2] = static_cast<uint8_t>(std::clamp(static_cast<int>(db / out_a + 0.5f), 0, 255));
        px[idx + 3] = static_cast<uint8_t>(std::clamp(static_cast<int>(out_a * 255.0f + 0.5f), 0, 255));
    }

    void FillRect(int x0, int y0, int rw, int rh, Color c) {
        const int x1 = std::min(static_cast<int>(w), x0 + rw);
        const int y1 = std::min(static_cast<int>(h), y0 + rh);
        const int sx = std::max(0, x0);
        const int sy = std::max(0, y0);
        for (int y = sy; y < y1; ++y) {
            for (int x = sx; x < x1; ++x) {
                BlendPixel(x, y, c);
            }
        }
    }

    void FillCircleAA(float cx, float cy, float radius, Color c) {
        const int x0 = std::max(0, static_cast<int>(std::floor(cx - radius - 1.5f)));
        const int y0 = std::max(0, static_cast<int>(std::floor(cy - radius - 1.5f)));
        const int x1 = std::min(static_cast<int>(w) - 1, static_cast<int>(std::ceil(cx + radius + 1.5f)));
        const int y1 = std::min(static_cast<int>(h) - 1, static_cast<int>(std::ceil(cy + radius + 1.5f)));
        for (int y = y0; y <= y1; ++y) {
            const float dy = (static_cast<float>(y) + 0.5f) - cy;
            for (int x = x0; x <= x1; ++x) {
                const float dx = (static_cast<float>(x) + 0.5f) - cx;
                const float dist = std::sqrt(dx * dx + dy * dy);
                const float cov = std::clamp(radius + 0.5f - dist, 0.0f, 1.0f);
                if (cov > 0.0f) {
                    Color pc = c;
                    pc.a = static_cast<uint8_t>(std::lround(c.a * cov));
                    BlendPixel(x, y, pc);
                }
            }
        }
    }

    std::vector<uint8_t> CropSubRect(uint32_t x, uint32_t y, uint32_t sw, uint32_t sh) const {
        std::vector<uint8_t> out(static_cast<size_t>(sw) * sh * 4, 0);
        for (uint32_t row = 0; row < sh; ++row) {
            const size_t src_off = (static_cast<size_t>(y + row) * w + x) * 4;
            const size_t dst_off = static_cast<size_t>(row) * sw * 4;
            std::copy_n(px.data() + src_off, static_cast<size_t>(sw) * 4, out.data() + dst_off);
        }
        return out;
    }
};

inline std::string ToUpperClean(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (u >= 0x20 && u <= 0x7E) {
            out.push_back(static_cast<char>(std::toupper(u)));
        }
    }
    size_t a = 0;
    while (a < out.size() && out[a] == ' ') ++a;
    size_t b = out.size();
    while (b > a && out[b - 1] == ' ') --b;
    return out.substr(a, b - a);
}

inline bool MatchesHighlight(const std::string& initials, const std::vector<std::string>& highlights) {
    if (highlights.empty() || initials.empty()) return false;
    const std::string up = ToUpperClean(initials);
    return std::find(highlights.begin(), highlights.end(), up) != highlights.end();
}

inline std::string StripTrailingChampion(std::string s) {
    auto strip_suffix = [&](const std::string& suf) {
        if (s.size() > suf.size() + 2 && s.compare(s.size() - suf.size(), suf.size(), suf) == 0) {
            s.erase(s.size() - suf.size());
        }
    };
    strip_suffix(" CHAMPION");
    strip_suffix(" CHAMP");
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

inline std::string AbbreviateModeLabel(const std::string& label, const std::string& short_label, size_t max_chars, bool strip_champion_first = false) {
    std::string s = ToUpperClean(label);
    const std::string sh = ToUpperClean(short_label);

    if (strip_champion_first) {
        s = StripTrailingChampion(s);
    }

    if (s.empty() || (s.size() > max_chars && !sh.empty() && sh.size() < s.size())) {
        s = strip_champion_first ? StripTrailingChampion(sh) : sh;
    }
    if (s.size() <= max_chars) return s;

    // Extract trailing rank suffix like " #1", " #2" so it is never chopped off during abbreviation
    std::string rank_suffix;
    const size_t hash_pos = s.rfind(" #");
    if (hash_pos != std::string::npos && hash_pos + 2 < s.size()) {
        bool all_digits = true;
        for (size_t k = hash_pos + 2; k < s.size(); ++k) {
            if (!std::isdigit(static_cast<unsigned char>(s[k]))) { all_digits = false; break; }
        }
        if (all_digits) {
            rank_suffix = s.substr(hash_pos);
            s.erase(hash_pos);
        }
    }

    // Common pinball word shortenings before falling back to truncation
    auto replace_word = [](std::string& str, const std::string& from, const std::string& to) {
        size_t pos = 0;
        while ((pos = str.find(from, pos)) != std::string::npos) {
            str.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    replace_word(s, "BUY-IN HIGH SCORE", "BUY-IN");
    replace_word(s, "HIGH SCORE", "HS");
    replace_word(s, "LOST IN THE ZONE", "LOST IN ZONE");
    replace_word(s, "CHAMPION", "CHAMP");
    replace_word(s, "MULTIBALL", "MB");
    replace_word(s, "DESTROYED", "DEST");
    replace_word(s, "VICTORIES", "WINS");
    replace_word(s, "CHALLENGE", "CHAL");
    while (!s.empty() && s.back() == ' ') s.pop_back();

    if (s.size() + rank_suffix.size() <= max_chars) {
        return s + rank_suffix;
    }

    if (!strip_champion_first) {
        s = StripTrailingChampion(s);
        if (s.size() + rank_suffix.size() <= max_chars) {
            return s + rank_suffix;
        }
    }

    const size_t budget = (max_chars > rank_suffix.size()) ? (max_chars - rank_suffix.size()) : max_chars;
    if (budget >= 4 && s.size() > budget) {
        // Prefer cutting cleanly on a word boundary if reasonably filled
        const size_t sp = s.rfind(' ', budget);
        if (sp != std::string::npos && sp >= budget / 2) {
            return s.substr(0, sp) + rank_suffix;
        }
        return s.substr(0, budget - 2) + ".." + rank_suffix;
    }
    return s.substr(0, budget) + rank_suffix;
}

inline bool IsNumericScoreString(const std::string& s) {
    if (s.empty()) return false;
    bool has_digit = false;
    for (char ch : s) {
        if (std::isdigit(static_cast<unsigned char>(ch))) {
            has_digit = true;
        } else if (ch != ',' && ch != '.') {
            return false;
        }
    }
    return has_digit;
}

inline std::string CompactModeValue(const std::string& raw, size_t max_chars) {
    std::string s = ToUpperClean(raw);
    // Never slice trailing digits off a pure numeric score (e.g. "2,600,000,000")
    if (IsNumericScoreString(s) || s.size() <= max_chars) return s;

    auto replace_word = [](std::string& str, const std::string& from, const std::string& to) {
        size_t pos = 0;
        while ((pos = str.find(from, pos)) != std::string::npos) {
            str.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    replace_word(s, " DESTROYED", "");
    replace_word(s, " VICTORIES", " WINS");
    replace_word(s, " SECONDS", " SEC");
    replace_word(s, " CHAMPION", " CHAMP");
    replace_word(s, " CATAPULT SLAMS", " SLAMS");
    replace_word(s, " PEASANT REVOLTS", " REVOLTS");
    replace_word(s, " DAMSELS SAVED", " SAVED");
    replace_word(s, " JOUST WINS", " WINS");
    replace_word(s, " WATER FALLS", " FALLS");
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.size() <= max_chars) return s;

    // Trim at word boundary rather than leaving dangling single letters like "5 PEASANT R"
    const size_t sp = s.rfind(' ', max_chars);
    if (sp != std::string::npos && sp >= 3) {
        return s.substr(0, sp);
    }
    return s.substr(0, max_chars);
}

inline bool ComputeDiffBounds(
    const std::vector<uint8_t>& a,
    const std::vector<uint8_t>& b,
    uint32_t w,
    uint32_t h,
    uint32_t& out_x,
    uint32_t& out_y,
    uint32_t& out_w,
    uint32_t& out_h)
{
    uint32_t min_x = w, min_y = h, max_x = 0, max_y = 0;
    bool any = false;
    for (uint32_t y = 0; y < h; ++y) {
        const size_t row = static_cast<size_t>(y) * w * 4;
        for (uint32_t x = 0; x < w; ++x) {
            const size_t i = row + static_cast<size_t>(x) * 4;
            if (a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2] || a[i + 3] != b[i + 3]) {
                if (!any) {
                    min_x = max_x = x;
                    min_y = max_y = y;
                    any = true;
                } else {
                    if (x < min_x) min_x = x;
                    if (x > max_x) max_x = x;
                    if (y < min_y) min_y = y;
                    if (y > max_y) max_y = y;
                }
            }
        }
    }
    if (!any) {
        out_x = 0; out_y = 0; out_w = 1; out_h = 1;
        return false;
    }
    out_x = min_x;
    out_y = min_y;
    out_w = (max_x - min_x) + 1;
    out_h = (max_y - min_y) + 1;
    return true;
}

inline std::vector<uint8_t> CrossfadeSubRectRgba(
    const Canvas& a,
    const Canvas& b,
    uint32_t rx,
    uint32_t ry,
    uint32_t rw,
    uint32_t rh,
    float t)
{
    std::vector<uint8_t> out(static_cast<size_t>(rw) * rh * 4);
    const float inv = 1.0f - t;
    for (uint32_t y = 0; y < rh; ++y) {
        const size_t src_row = (static_cast<size_t>(ry + y) * a.w + rx) * 4;
        const size_t dst_row = static_cast<size_t>(y) * rw * 4;
        for (uint32_t x = 0; x < rw; ++x) {
            const size_t si = src_row + static_cast<size_t>(x) * 4;
            const size_t di = dst_row + static_cast<size_t>(x) * 4;
            const float aa = (a.px[si + 3] / 255.0f) * inv;
            const float ba = (b.px[si + 3] / 255.0f) * t;
            const float oa = aa + ba;
            if (oa <= 0.0001f) {
                out[di] = out[di + 1] = out[di + 2] = out[di + 3] = 0;
            } else {
                const float inv_oa = 1.0f / oa;
                out[di + 0] = static_cast<uint8_t>(std::clamp(static_cast<int>((a.px[si + 0] * aa + b.px[si + 0] * ba) * inv_oa + 0.5f), 0, 255));
                out[di + 1] = static_cast<uint8_t>(std::clamp(static_cast<int>((a.px[si + 1] * aa + b.px[si + 1] * ba) * inv_oa + 0.5f), 0, 255));
                out[di + 2] = static_cast<uint8_t>(std::clamp(static_cast<int>((a.px[si + 2] * aa + b.px[si + 2] * ba) * inv_oa + 0.5f), 0, 255));
                out[di + 3] = static_cast<uint8_t>(std::clamp(static_cast<int>(oa * 255.0f + 0.5f), 0, 255));
            }
        }
    }
    return out;
}

inline std::vector<uint8_t> CrossfadeRgba(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, float t) {
    std::vector<uint8_t> out(a.size());
    const float inv = 1.0f - t;
    for (size_t i = 0; i < a.size(); i += 4) {
        const float aa = (a[i + 3] / 255.0f) * inv;
        const float ba = (b[i + 3] / 255.0f) * t;
        const float oa = aa + ba;
        if (oa <= 0.0001f) {
            out[i] = out[i + 1] = out[i + 2] = out[i + 3] = 0;
        } else {
            const float inv_oa = 1.0f / oa;
            out[i + 0] = static_cast<uint8_t>(std::clamp(static_cast<int>((a[i + 0] * aa + b[i + 0] * ba) * inv_oa + 0.5f), 0, 255));
            out[i + 1] = static_cast<uint8_t>(std::clamp(static_cast<int>((a[i + 1] * aa + b[i + 1] * ba) * inv_oa + 0.5f), 0, 255));
            out[i + 2] = static_cast<uint8_t>(std::clamp(static_cast<int>((a[i + 2] * aa + b[i + 2] * ba) * inv_oa + 0.5f), 0, 255));
            out[i + 3] = static_cast<uint8_t>(std::clamp(static_cast<int>(oa * 255.0f + 0.5f), 0, 255));
        }
    }
    return out;
}

inline ApngFrame MakeFullFrame(const Canvas& c, uint16_t delay_ms, uint8_t dispose_op = kApngDisposeOpNone) {
    ApngFrame f;
    f.width = c.w;
    f.height = c.h;
    f.x_offset = 0;
    f.y_offset = 0;
    f.delay_num = delay_ms;
    f.delay_den = 1000;
    f.dispose_op = dispose_op;
    f.blend_op = kApngBlendOpSource;
    f.rgba = c.px;
    return f;
}

inline ApngFrame MakeSubRectFrame(
    const Canvas& c,
    uint32_t x,
    uint32_t y,
    uint32_t sw,
    uint32_t sh,
    uint16_t delay_ms,
    uint8_t dispose_op = kApngDisposeOpPrevious)
{
    ApngFrame f;
    f.width = sw;
    f.height = sh;
    f.x_offset = x;
    f.y_offset = y;
    f.delay_num = delay_ms;
    f.delay_den = 1000;
    f.dispose_op = dispose_op;
    f.blend_op = kApngBlendOpSource;
    f.rgba = c.CropSubRect(x, y, sw, sh);
    return f;
}

// Style-specific entry points implemented in renderer_hud.cpp and renderer_dmd.cpp
bool RenderHudCardApng(
    const HighScoreData& data,
    const RenderSettings& settings,
    const std::filesystem::path& assets_dir,
    std::vector<uint8_t>& out_apng_bytes,
    std::string& error_out,
    std::vector<DebugFrameSnapshot>* debug_frames);

bool RenderDmdCardApng(
    const HighScoreData& data,
    const RenderSettings& settings,
    const std::filesystem::path& assets_dir,
    std::vector<uint8_t>& out_apng_bytes,
    std::string& error_out,
    std::vector<DebugFrameSnapshot>* debug_frames);

} // namespace hsc::render
