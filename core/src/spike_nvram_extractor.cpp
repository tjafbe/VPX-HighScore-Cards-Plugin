#include "hsc/spike_nvram_extractor.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <string_view>
#include <vector>

namespace hsc {

namespace {

constexpr uint32_t kSpikeNsecLkramId = 0x990324DEu;
constexpr uint32_t kSpikeNmemScoresId = 0xEE0420DDu;
constexpr uint32_t kSpike1RecordStride = 40u;
constexpr uint32_t kSpike2RecordStride = 96u;
constexpr uint32_t kMaxMainHighScores = 5u; // Grand Champion + High Scores #1-#4

uint16_t ReadU16LE(const uint8_t* p, size_t off) {
    return static_cast<uint16_t>(p[off]) |
           (static_cast<uint16_t>(p[off + 1]) << 8);
}

uint32_t ReadU32LE(const uint8_t* p, size_t off) {
    return static_cast<uint32_t>(p[off]) |
           (static_cast<uint32_t>(p[off + 1]) << 8) |
           (static_cast<uint32_t>(p[off + 2]) << 16) |
           (static_cast<uint32_t>(p[off + 3]) << 24);
}

uint64_t ReadU64LE(const uint8_t* p, size_t off) {
    uint64_t v = 0;
    for (size_t i = 0; i < 8; ++i) {
        v |= static_cast<uint64_t>(p[off + i]) << (i * 8);
    }
    return v;
}

bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool ParseLkramSequencePath(std::string_view vpath, uint64_t& seq_out) {
    // Expects paths like "/data/nv/<game>/LKRAM/00000046" (ignoring ".crc32" sidecars).
    const size_t last_slash = vpath.rfind('/');
    if (last_slash == std::string_view::npos || last_slash == 0 || last_slash + 1 >= vpath.size()) {
        return false;
    }
    const std::string_view fname = vpath.substr(last_slash + 1);
    const size_t prev_slash = vpath.rfind('/', last_slash - 1);
    const std::string_view dir_name = (prev_slash == std::string_view::npos)
        ? vpath.substr(0, last_slash)
        : vpath.substr(prev_slash + 1, last_slash - prev_slash - 1);
    if (!EqualsIgnoreCaseAscii(dir_name, "lkram")) {
        return false;
    }

    uint64_t seq = 0;
    for (char ch : fname) {
        if (ch < '0' || ch > '9') return false;
        const uint64_t digit = static_cast<uint64_t>(ch - '0');
        if (seq > (UINT64_MAX - digit) / 10ULL) return false;
        seq = seq * 10ULL + digit;
    }
    seq_out = seq;
    return true;
}

bool DecodeNullTerminatedAsciiInitials(const uint8_t* rec, size_t off, size_t max_len, std::string& out) {
    out.clear();
    std::string raw;
    raw.reserve(max_len);
    for (size_t i = 0; i < max_len; ++i) {
        const uint8_t b = rec[off + i];
        if (b == 0x00) break;
        if (b < 0x20 || b > 0x7E) return false;
        raw.push_back(static_cast<char>(b));
    }

    size_t s = 0;
    while (s < raw.size() && raw[s] == ' ') ++s;
    size_t e = raw.size();
    while (e > s && raw[e - 1] == ' ') --e;
    if (e <= s) return false;

    out = raw.substr(s, e - s);
    return true;
}

bool TryParseLkramSnapshot(
    const uint8_t* data,
    size_t len,
    bool& is_spike2_out,
    std::vector<HighScoreEntry>& scores_out,
    std::string& reason_out)
{
    scores_out.clear();
    reason_out.clear();

    if (len < 64) {
        reason_out = "LKRAM snapshot too small";
        return false;
    }
    if (std::memcmp(data, "NFI2", 4) != 0) {
        reason_out = "Missing NFI2 header";
        return false;
    }

    const uint64_t nfi2_size = ReadU32LE(data, 4);
    if (8ULL + nfi2_size > static_cast<uint64_t>(len) || 8ULL + nfi2_size < 64ULL) {
        reason_out = "Invalid NFI2 payload size";
        return false;
    }
    const size_t nfi2_end = static_cast<size_t>(8ULL + nfi2_size);

    if (std::memcmp(data + 44, "NSEC", 4) != 0) {
        reason_out = "Missing NSEC chunk";
        return false;
    }
    const uint64_t nsec_size = ReadU32LE(data, 48);
    if (nsec_size < 12ULL || 52ULL + nsec_size > static_cast<uint64_t>(nfi2_end)) {
        reason_out = "Invalid NSEC payload size";
        return false;
    }
    const uint32_t nsec_id = ReadU32LE(data, 52);
    if (nsec_id != kSpikeNsecLkramId) {
        reason_out = "Unexpected NSEC section ID";
        return false;
    }
    const size_t nsec_end = static_cast<size_t>(52ULL + nsec_size);

    size_t cur = 64;
    while (cur + 8 <= nsec_end) {
        const uint64_t clen = ReadU32LE(data, cur + 4);
        if (static_cast<uint64_t>(cur) + 8ULL + clen > static_cast<uint64_t>(nsec_end)) {
            reason_out = "Truncated NSEC child chunk";
            return false;
        }

        if (std::memcmp(data + cur, "NMEM", 4) == 0 && clen >= 12ULL) {
            const uint32_t cid = ReadU32LE(data, cur + 8);
            if (cid == kSpikeNmemScoresId) {
                const uint32_t stride = ReadU32LE(data, cur + 12);
                const uint32_t count = ReadU32LE(data, cur + 16);

                if (stride != kSpike1RecordStride && stride != kSpike2RecordStride) {
                    reason_out = "Unsupported Spike high-score record stride (" + std::to_string(stride) + ")";
                    return false;
                }
                if (count < 2u) {
                    reason_out = "Spike high-score table has fewer than 2 slots";
                    return false;
                }
                const uint64_t expected_len = 12ULL + static_cast<uint64_t>(stride) * static_cast<uint64_t>(count);
                if (expected_len != clen) {
                    reason_out = "Spike NMEM 0xEE0420DD size mismatch";
                    return false;
                }

                is_spike2_out = (stride == kSpike2RecordStride);
                const size_t init_off = is_spike2_out ? 32u : 0u;
                const size_t init_len = is_spike2_out ? 40u : 24u;
                const size_t score_off = is_spike2_out ? 72u : 24u;
                const size_t chk_off = is_spike2_out ? 88u : 32u;
                const size_t chk_len = chk_off;

                const size_t records_base = cur + 20;
                const uint32_t max_slot = std::min<uint32_t>(count - 1u, kMaxMainHighScores);

                for (uint32_t r = 1u; r <= max_slot; ++r) {
                    const uint8_t* rec = data + records_base + static_cast<size_t>(r) * stride;

                    uint32_t sum = 0;
                    for (size_t i = 0; i < chk_len; ++i) {
                        sum += rec[i];
                    }
                    const uint16_t expected_chk = static_cast<uint16_t>((~sum) & 0xFFFFu);
                    const uint16_t stored_chk = ReadU16LE(rec, chk_off);
                    if (stored_chk != expected_chk) {
                        if (r == 1u) {
                            reason_out = "Grand Champion record checksum mismatch";
                            return false;
                        }
                        break;
                    }

                    const uint64_t score = ReadU64LE(rec, score_off);
                    if (score == 0ULL) {
                        if (r == 1u) {
                            reason_out = "Grand Champion score is zero";
                            return false;
                        }
                        break;
                    }

                    std::string initials;
                    if (!DecodeNullTerminatedAsciiInitials(rec, init_off, init_len, initials)) {
                        if (r == 1u) {
                            reason_out = "Grand Champion initials invalid or blank";
                            return false;
                        }
                        break;
                    }

                    // Enforce monotonic descending order so tables configured with fewer than 4
                    // main High Scores never leak an unrelated mode-champion slot onto the card.
                    if (r >= 2u && score > scores_out.back().score_numeric) {
                        break;
                    }

                    HighScoreEntry entry;
                    if (r == 1u) {
                        entry.label = "Grand Champion";
                        entry.short_label = "GC";
                        entry.is_grand_champion = true;
                    } else {
                        const uint32_t rank = r - 1u;
                        entry.label = "High Score #" + std::to_string(rank);
                        entry.short_label = "#" + std::to_string(rank);
                        entry.is_grand_champion = false;
                    }
                    entry.initials = std::move(initials);
                    entry.score_numeric = score;
                    entry.score_formatted = FormatScoreWithCommas(score);
                    scores_out.push_back(std::move(entry));
                }

                if (scores_out.empty()) {
                    reason_out = "No valid high-score entries in NMEM 0xEE0420DD";
                    return false;
                }
                return true;
            }
        }

        cur += static_cast<size_t>(8ULL + clen);
    }

    reason_out = "NMEM 0xEE0420DD high-score chunk not found";
    return false;
}

} // namespace

bool IsSternSpikeNvramFile(const std::filesystem::path& nv_path) {
    std::ifstream ifs(nv_path, std::ios::binary);
    if (!ifs) return false;
    char hdr[4] = {};
    ifs.read(hdr, 4);
    if (ifs.gcount() != 4) return false;
    return std::memcmp(hdr, "S1ST", 4) == 0 || std::memcmp(hdr, "S1NV", 4) == 0;
}

ExtractionStatus ExtractSternSpikeNvBytes(
    const std::vector<uint8_t>& bytes,
    const std::string& rom_name,
    const std::string& table_name,
    HighScoreData& out_data,
    std::string& detail_out)
{
    detail_out.clear();
    // Copy rom_name / table_name before clearing out_data in case callers alias out_data fields.
    const std::string rom_copy = rom_name;
    const std::string table_copy = table_name;
    out_data = {};
    out_data.table_name = table_copy;
    out_data.source_type = ScoreSourceType::PinMAME;
    out_data.rom_name = rom_copy;

    const uint8_t* vfs_ptr = nullptr;
    size_t vfs_len = 0;

    if (bytes.size() >= 9 && std::memcmp(bytes.data(), "S1ST", 4) == 0) {
        if (bytes[4] != 1u) {
            detail_out = "Unsupported Stern Spike S1ST version (" + rom_name + ")";
            return ExtractionStatus::SkippedSpike;
        }
        const uint64_t s1nv_len = ReadU32LE(bytes.data(), 5);
        if (s1nv_len < 5ULL || 9ULL + s1nv_len > static_cast<uint64_t>(bytes.size())) {
            detail_out = "Truncated Stern Spike S1ST container (" + rom_name + ")";
            return ExtractionStatus::SkippedSpike;
        }
        vfs_ptr = bytes.data() + 9;
        vfs_len = static_cast<size_t>(s1nv_len);
        if (std::memcmp(vfs_ptr, "S1NV", 4) != 0 || vfs_ptr[4] != 1u) {
            detail_out = "Invalid embedded S1NV header (" + rom_name + ")";
            return ExtractionStatus::SkippedSpike;
        }
    } else if (bytes.size() >= 5 && std::memcmp(bytes.data(), "S1NV", 4) == 0) {
        if (bytes[4] != 1u) {
            detail_out = "Unsupported Stern Spike S1NV version (" + rom_name + ")";
            return ExtractionStatus::SkippedSpike;
        }
        vfs_ptr = bytes.data();
        vfs_len = bytes.size();
    } else {
        detail_out = "Unrecognized Stern Spike container (" + rom_name + ")";
        return ExtractionStatus::SkippedSpike;
    }

    struct LkramSnapshot {
        uint64_t seq = 0;
        size_t offset = 0;
        size_t length = 0;
    };

    std::vector<LkramSnapshot> snapshots;
    size_t pos = 5;
    while (pos < vfs_len) {
        if (pos + 7 > vfs_len) {
            detail_out = "Truncated S1NV entry header (" + rom_name + ")";
            return ExtractionStatus::SkippedSpike;
        }
        const uint8_t entry_type = vfs_ptr[pos];
        pos += 1;
        const uint16_t path_len = ReadU16LE(vfs_ptr, pos);
        pos += 2;
        if (static_cast<uint64_t>(pos) + static_cast<uint64_t>(path_len) + 4ULL > static_cast<uint64_t>(vfs_len)) {
            detail_out = "Truncated S1NV entry path (" + rom_name + ")";
            return ExtractionStatus::SkippedSpike;
        }
        const std::string_view vpath(reinterpret_cast<const char*>(vfs_ptr + pos), path_len);
        pos += path_len;
        const uint32_t data_len = ReadU32LE(vfs_ptr, pos);
        pos += 4;
        if (static_cast<uint64_t>(pos) + static_cast<uint64_t>(data_len) > static_cast<uint64_t>(vfs_len)) {
            detail_out = "Truncated S1NV entry payload (" + rom_name + ")";
            return ExtractionStatus::SkippedSpike;
        }

        if (entry_type == 1u && data_len >= 64u) {
            uint64_t seq = 0;
            if (ParseLkramSequencePath(vpath, seq)) {
                snapshots.push_back(LkramSnapshot{ seq, pos, static_cast<size_t>(data_len) });
            }
        }
        pos += static_cast<size_t>(data_len);
    }

    if (snapshots.empty()) {
        detail_out = "No LKRAM snapshots found in Stern Spike NVRAM (" + rom_name + ")";
        return ExtractionStatus::SkippedSpike;
    }

    // Try newest snapshot first, falling back to older snapshots if the newest is partially written/corrupt.
    std::sort(snapshots.begin(), snapshots.end(), [](const LkramSnapshot& a, const LkramSnapshot& b) {
        return a.seq > b.seq;
    });

    std::string last_reason;
    for (const auto& snap : snapshots) {
        bool is_spike2 = false;
        std::vector<HighScoreEntry> scores;
        std::string reason;
        if (TryParseLkramSnapshot(vfs_ptr + snap.offset, snap.length, is_spike2, scores, reason)) {
            out_data.high_scores = std::move(scores);
            out_data.is_hstd_only = false;
            detail_out = is_spike2 ? "spike2:lkram" : "spike1:lkram";
            return ExtractionStatus::Ok;
        }
        if (last_reason.empty()) {
            last_reason = std::move(reason);
        }
    }

    detail_out = "Stern Spike container (" + rom_name + "): " +
                 (last_reason.empty() ? "no valid high-score table" : last_reason);
    return ExtractionStatus::SkippedSpike;
}

} // namespace hsc
