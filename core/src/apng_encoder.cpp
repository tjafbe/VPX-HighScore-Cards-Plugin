#include "hsc/apng_encoder.h"

#include <zlib.h>

#include <cstring>

namespace hsc {

namespace {

constexpr uint8_t kPngSignature[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };

void AppendBE32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

void AppendBE16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

void AppendChunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* payload, size_t len) {
    AppendBE32(out, static_cast<uint32_t>(len));
    const size_t type_pos = out.size();
    out.insert(out.end(), type, type + 4);
    if (len > 0 && payload != nullptr) {
        out.insert(out.end(), payload, payload + len);
    }
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, out.data() + type_pos, static_cast<uInt>(4 + len));
    AppendBE32(out, static_cast<uint32_t>(crc));
}

inline uint8_t PaethPredictor(uint8_t a, uint8_t b, uint8_t c) {
    const int p = static_cast<int>(a) + static_cast<int>(b) - static_cast<int>(c);
    const int pa = (p >= a) ? (p - a) : (a - p);
    const int pb = (p >= b) ? (p - b) : (b - p);
    const int pc = (p >= c) ? (p - c) : (c - p);
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

bool CompressRgbaScanlines(
    uint32_t width,
    uint32_t height,
    const std::vector<uint8_t>& rgba,
    std::vector<uint8_t>& compressed_out,
    std::string& error_out)
{
    const size_t row_bytes = static_cast<size_t>(width) * 4;
    if (rgba.size() != row_bytes * height) {
        error_out = "Frame RGBA buffer size mismatch";
        return false;
    }

    // Adaptive PNG row filtering (None/Sub/Up/Paeth) minimizes entropy on gradients, dot grids, and overlays.
    std::vector<uint8_t> raw((row_bytes + 1) * height);
    std::vector<uint8_t> cand_sub(row_bytes);
    std::vector<uint8_t> cand_up(row_bytes);
    std::vector<uint8_t> cand_paeth(row_bytes);

    auto score_row = [](const uint8_t* p, size_t n) -> uint64_t {
        uint64_t sum = 0;
        for (size_t i = 0; i < n; ++i) {
            const int8_t sv = static_cast<int8_t>(p[i]);
            sum += static_cast<uint64_t>(sv < 0 ? -sv : sv);
        }
        return sum;
    };

    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* src = rgba.data() + static_cast<size_t>(y) * row_bytes;
        const uint8_t* prev = (y > 0) ? (rgba.data() + static_cast<size_t>(y - 1) * row_bytes) : nullptr;
        uint8_t* dst = raw.data() + static_cast<size_t>(y) * (row_bytes + 1);

        for (size_t x = 0; x < row_bytes; ++x) {
            const uint8_t a = (x >= 4) ? src[x - 4] : 0;
            const uint8_t b = prev ? prev[x] : 0;
            const uint8_t c = (prev && x >= 4) ? prev[x - 4] : 0;
            cand_sub[x] = static_cast<uint8_t>(src[x] - a);
            cand_up[x] = static_cast<uint8_t>(src[x] - b);
            cand_paeth[x] = static_cast<uint8_t>(src[x] - PaethPredictor(a, b, c));
        }

        const uint64_t s_none = score_row(src, row_bytes);
        const uint64_t s_sub = score_row(cand_sub.data(), row_bytes);
        const uint64_t s_up = score_row(cand_up.data(), row_bytes);
        const uint64_t s_paeth = score_row(cand_paeth.data(), row_bytes);

        uint8_t best_type = 0;
        const uint8_t* best_buf = src;
        uint64_t best_score = s_none;
        if (s_sub < best_score) { best_score = s_sub; best_type = 1; best_buf = cand_sub.data(); }
        if (s_up < best_score) { best_score = s_up; best_type = 2; best_buf = cand_up.data(); }
        if (s_paeth < best_score) { best_type = 4; best_buf = cand_paeth.data(); }

        dst[0] = best_type;
        std::memcpy(dst + 1, best_buf, row_bytes);
    }

    uLongf dest_len = compressBound(static_cast<uLong>(raw.size()));
    compressed_out.resize(dest_len);
    const int zres = compress2(
        compressed_out.data(),
        &dest_len,
        raw.data(),
        static_cast<uLong>(raw.size()),
        Z_DEFAULT_COMPRESSION);
    if (zres != Z_OK) {
        error_out = "zlib compress2 failed with code " + std::to_string(zres);
        return false;
    }
    compressed_out.resize(dest_len);
    return true;
}

void AppendFctlChunk(
    std::vector<uint8_t>& out,
    uint32_t seq_num,
    const ApngFrame& frame)
{
    std::vector<uint8_t> payload;
    payload.reserve(26);
    AppendBE32(payload, seq_num);
    AppendBE32(payload, frame.width);
    AppendBE32(payload, frame.height);
    AppendBE32(payload, frame.x_offset);
    AppendBE32(payload, frame.y_offset);
    AppendBE16(payload, frame.delay_num);
    AppendBE16(payload, frame.delay_den == 0 ? 1000 : frame.delay_den);
    payload.push_back(frame.dispose_op);
    payload.push_back(frame.blend_op);
    AppendChunk(out, "fcTL", payload.data(), payload.size());
}

} // namespace

bool EncodeApng(
    uint32_t width,
    uint32_t height,
    const std::vector<ApngFrame>& frames,
    uint32_t num_plays,
    std::vector<uint8_t>& out_bytes,
    std::string& error_out)
{
    error_out.clear();
    out_bytes.clear();

    if (width == 0 || height == 0) {
        error_out = "Invalid APNG dimensions";
        return false;
    }
    if (frames.empty()) {
        error_out = "No frames provided for APNG encoding";
        return false;
    }

    // PNG signature
    out_bytes.insert(out_bytes.end(), std::begin(kPngSignature), std::end(kPngSignature));

    // IHDR
    std::vector<uint8_t> ihdr;
    ihdr.reserve(13);
    AppendBE32(ihdr, width);
    AppendBE32(ihdr, height);
    ihdr.push_back(8); // bit depth
    ihdr.push_back(6); // color type: Truecolor with alpha (RGBA)
    ihdr.push_back(0); // compression
    ihdr.push_back(0); // filter
    ihdr.push_back(0); // interlace
    AppendChunk(out_bytes, "IHDR", ihdr.data(), ihdr.size());

    const bool animated = frames.size() > 1;
    uint32_t seq_num = 0;

    if (animated) {
        // acTL
        std::vector<uint8_t> actl;
        actl.reserve(8);
        AppendBE32(actl, static_cast<uint32_t>(frames.size()));
        AppendBE32(actl, num_plays);
        AppendChunk(out_bytes, "acTL", actl.data(), actl.size());
    }

    for (size_t i = 0; i < frames.size(); ++i) {
        const auto& frame = frames[i];
        if (frame.width == 0 || frame.height == 0) {
            error_out = "Frame has zero width or height at index " + std::to_string(i);
            return false;
        }
        if (i == 0) {
            if (frame.x_offset != 0 || frame.y_offset != 0 || frame.width != width || frame.height != height) {
                error_out = "Frame 0 must match full canvas dimensions with zero offset";
                return false;
            }
        } else {
            if (static_cast<uint64_t>(frame.x_offset) + frame.width > width ||
                static_cast<uint64_t>(frame.y_offset) + frame.height > height) {
                error_out = "Sub-rect frame out of canvas bounds at index " + std::to_string(i);
                return false;
            }
        }

        std::vector<uint8_t> compressed;
        if (!CompressRgbaScanlines(frame.width, frame.height, frame.rgba, compressed, error_out)) {
            return false;
        }

        if (animated) {
            AppendFctlChunk(out_bytes, seq_num++, frame);
        }

        if (i == 0) {
            AppendChunk(out_bytes, "IDAT", compressed.data(), compressed.size());
        } else {
            std::vector<uint8_t> fdat;
            fdat.reserve(4 + compressed.size());
            AppendBE32(fdat, seq_num++);
            fdat.insert(fdat.end(), compressed.begin(), compressed.end());
            AppendChunk(out_bytes, "fdAT", fdat.data(), fdat.size());
        }
    }

    // IEND
    AppendChunk(out_bytes, "IEND", nullptr, 0);
    return true;
}

bool EncodeStaticPng(
    uint32_t width,
    uint32_t height,
    const std::vector<uint8_t>& rgba,
    std::vector<uint8_t>& out_bytes,
    std::string& error_out)
{
    ApngFrame f;
    f.width = width;
    f.height = height;
    f.rgba = rgba;
    return EncodeApng(width, height, {f}, 0, out_bytes, error_out);
}

} // namespace hsc
