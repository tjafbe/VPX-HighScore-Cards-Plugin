#include "hsc/content_hash.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <sstream>

namespace hsc {

namespace {

inline uint32_t RotR(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32 - n));
}

constexpr std::array<uint32_t, 64> kSha256K = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

void ProcessBlock(const uint8_t block[64], uint32_t state[8]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4 + 0]) << 24) |
               (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
               (static_cast<uint32_t>(block[i * 4 + 2]) << 8)  |
               (static_cast<uint32_t>(block[i * 4 + 3]));
    }
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = RotR(w[i - 15], 7) ^ RotR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = RotR(w[i - 2], 17) ^ RotR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = state[0];
    uint32_t b = state[1];
    uint32_t c = state[2];
    uint32_t d = state[3];
    uint32_t e = state[4];
    uint32_t f = state[5];
    uint32_t g = state[6];
    uint32_t h = state[7];

    for (int i = 0; i < 64; ++i) {
        const uint32_t S1 = RotR(e, 6) ^ RotR(e, 11) ^ RotR(e, 25);
        const uint32_t ch = (e & f) ^ ((~e) & g);
        const uint32_t temp1 = h + S1 + ch + kSha256K[i] + w[i];
        const uint32_t S0 = RotR(a, 2) ^ RotR(a, 13) ^ RotR(a, 22);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t temp2 = S0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

void AppendField(std::string& buf, std::string_view v) {
    buf += std::to_string(v.size());
    buf.push_back(':');
    buf.append(v.data(), v.size());
    buf.push_back('|');
}

} // namespace

std::string Sha256Hex(const uint8_t* data, size_t len) {
    uint32_t state[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };

    size_t offset = 0;
    while (len - offset >= 64) {
        ProcessBlock(data + offset, state);
        offset += 64;
    }

    uint8_t tail[128] = {};
    const size_t rem = len - offset;
    if (rem > 0 && data != nullptr) {
        std::memcpy(tail, data + offset, rem);
    }
    tail[rem] = 0x80;

    const size_t padded_len = (rem < 56) ? 64 : 128;
    const uint64_t bit_len = static_cast<uint64_t>(len) * 8ULL;
    for (int i = 0; i < 8; ++i) {
        tail[padded_len - 1 - i] = static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFF);
    }

    ProcessBlock(tail, state);
    if (padded_len == 128) {
        ProcessBlock(tail + 64, state);
    }

    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(64);
    for (int i = 0; i < 8; ++i) {
        for (int shift = 28; shift >= 0; shift -= 4) {
            hex.push_back(kHex[(state[i] >> shift) & 0x0F]);
        }
    }
    return hex;
}

std::string Sha256Hex(const std::string& text) {
    return Sha256Hex(reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

std::vector<std::string> ParseHighlightInitials(const std::string& raw) {
    std::vector<std::string> tokens;
    size_t pos = 0;
    while (pos <= raw.size()) {
        const size_t comma = raw.find(',', pos);
        const std::string part = raw.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        size_t s = 0;
        while (s < part.size() && std::isspace(static_cast<unsigned char>(part[s]))) ++s;
        size_t e = part.size();
        while (e > s && std::isspace(static_cast<unsigned char>(part[e - 1]))) --e;
        if (e > s) {
            std::string up = part.substr(s, e - s);
            for (char& ch : up) {
                ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            }
            tokens.push_back(std::move(up));
        }
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    std::sort(tokens.begin(), tokens.end());
    tokens.erase(std::unique(tokens.begin(), tokens.end()), tokens.end());
    return tokens;
}

std::string ComputeRenderStateHash(
    const HighScoreData& data,
    const RenderSettings& settings,
    const char* renderer_version)
{
    std::string canonical;
    canonical.reserve(512);

    AppendField(canonical, "ver");
    AppendField(canonical, renderer_version != nullptr ? renderer_version : "");

    AppendField(canonical, "style");
    AppendField(canonical, std::to_string(static_cast<int>(settings.style)));

    AppendField(canonical, "opacity");
    AppendField(canonical, std::to_string(std::clamp(settings.background_opacity, 0, 100)));

    AppendField(canonical, "highlight");
    const auto hl = ParseHighlightInitials(settings.highlight_initials);
    AppendField(canonical, std::to_string(hl.size()));
    for (const auto& tok : hl) {
        AppendField(canonical, tok);
    }

    AppendField(canonical, "smoke2p");
    AppendField(canonical, settings.force_two_page_smoke ? "1" : "0");
    AppendField(canonical, "banner");
    AppendField(canonical, settings.smoke_banner);

    AppendField(canonical, "src");
    AppendField(canonical, std::to_string(static_cast<int>(data.source_type)));
    AppendField(canonical, "rom");
    AppendField(canonical, data.rom_name);
    AppendField(canonical, "hstd");
    AppendField(canonical, data.is_hstd_only ? "1" : "0");

    const size_t hs_count = std::min<size_t>(data.high_scores.size(), 5);
    AppendField(canonical, "hs");
    AppendField(canonical, std::to_string(hs_count));
    for (size_t i = 0; i < hs_count; ++i) {
        const auto& e = data.high_scores[i];
        AppendField(canonical, e.label);
        AppendField(canonical, e.short_label);
        AppendField(canonical, e.initials);
        AppendField(canonical, e.score_formatted);
        AppendField(canonical, std::to_string(e.score_numeric));
        AppendField(canonical, e.is_grand_champion ? "1" : "0");
    }

    const size_t mc_count = std::min<size_t>(data.mode_champions.size(), 5);
    AppendField(canonical, "mc");
    AppendField(canonical, std::to_string(mc_count));
    for (size_t i = 0; i < mc_count; ++i) {
        const auto& m = data.mode_champions[i];
        AppendField(canonical, m.label);
        AppendField(canonical, m.short_label);
        AppendField(canonical, m.initials);
        AppendField(canonical, m.value_formatted);
    }

    return Sha256Hex(canonical);
}

} // namespace hsc
