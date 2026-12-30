#include "hsc/nvram_extractor.h"
#include "hsc/path_utf8.h"
#include "hsc/spike_nvram_extractor.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace hsc {

std::string FormatScoreWithCommas(uint64_t value) {
    std::string raw = std::to_string(value);
    std::string out;
    out.reserve(raw.size() + raw.size() / 3);
    const size_t len = raw.size();
    for (size_t i = 0; i < len; ++i) {
        if (i > 0 && ((len - i) % 3 == 0)) {
            out.push_back(',');
        }
        out.push_back(raw[i]);
    }
    return out;
}

std::string ExtractionStatusToString(ExtractionStatus status) {
    switch (status) {
        case ExtractionStatus::Ok:                  return "OK";
        case ExtractionStatus::SkippedSpike:        return "SKIP_SPIKE";
        case ExtractionStatus::SkippedUnmapped:     return "SKIP_UNMAPPED";
        case ExtractionStatus::SkippedNoSource:     return "SKIP_NO_SOURCE";
        case ExtractionStatus::SkippedCentralNvram: return "SKIP_CENTRAL_NVRAM";
        case ExtractionStatus::Error:               return "ERROR";
    }
    return "UNKNOWN";
}

bool IsSternSpikeNvram(const std::vector<uint8_t>& bytes) {
    if (bytes.size() < 4) return false;
    return std::memcmp(bytes.data(), "S1ST", 4) == 0 ||
           std::memcmp(bytes.data(), "S1NV", 4) == 0;
}

namespace {

using json = nlohmann::json;

std::string TrimAscii(std::string_view sv) {
    size_t s = 0;
    while (s < sv.size() && (std::isspace(static_cast<unsigned char>(sv[s])) || sv[s] == '\0')) ++s;
    size_t e = sv.size();
    while (e > s && (std::isspace(static_cast<unsigned char>(sv[e - 1])) || sv[e - 1] == '\0')) --e;
    return std::string(sv.substr(s, e - s));
}

std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

std::string ToUpperAscii(std::string_view sv) {
    std::string out(sv);
    for (char& ch : out) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return out;
}

bool ParseHexOrInt(const json& j, uint64_t& out) {
    if (j.is_number_unsigned()) {
        out = j.get<uint64_t>();
        return true;
    }
    if (j.is_number_integer()) {
        const auto v = j.get<int64_t>();
        if (v < 0) return false;
        out = static_cast<uint64_t>(v);
        return true;
    }
    if (j.is_string()) {
        const std::string s = TrimAscii(j.get<std::string>());
        if (s.empty()) return false;
        try {
            out = std::stoull(s, nullptr, 0);
            return true;
        } catch (...) {
            return false;
        }
    }
    return false;
}

bool ParseDouble(const json& j, double& out) {
    if (j.is_number()) {
        out = j.get<double>();
        return true;
    }
    if (j.is_string()) {
        const std::string s = TrimAscii(j.get<std::string>());
        if (s.empty()) return false;
        try {
            out = std::stod(s);
            return true;
        } catch (...) {
            return false;
        }
    }
    return false;
}

bool MapAddressToFileOffset(uint64_t addr, const NvramRegion& region, size_t nv_size, size_t& file_off) {
    if (addr >= region.cpu_base && (addr - region.cpu_base) < nv_size) {
        file_off = static_cast<size_t>(addr - region.cpu_base);
        return true;
    }
    if (addr < nv_size) {
        file_off = static_cast<size_t>(addr);
        return true;
    }
    return false;
}

bool ExtractRawBytes(
    const std::vector<uint8_t>& nv,
    const NvramRegion& region,
    const json& field,
    uint64_t step_offset,
    std::vector<uint8_t>& out_bytes)
{
    out_bytes.clear();
    if (!field.is_object()) return false;

    if (field.contains("offsets") && field["offsets"].is_array()) {
        for (const auto& off_j : field["offsets"]) {
            uint64_t addr = 0;
            size_t fo = 0;
            if (!ParseHexOrInt(off_j, addr) || !MapAddressToFileOffset(addr + step_offset, region, nv.size(), fo)) {
                return false;
            }
            out_bytes.push_back(nv[fo]);
        }
        return !out_bytes.empty();
    }

    uint64_t start_addr = 0;
    if (!field.contains("start") || !ParseHexOrInt(field["start"], start_addr)) {
        return false;
    }
    start_addr += step_offset;

    uint64_t len = 1;
    if (field.contains("length")) {
        ParseHexOrInt(field["length"], len);
    } else if (field.contains("end")) {
        uint64_t end_addr = 0;
        if (ParseHexOrInt(field["end"], end_addr) && end_addr >= start_addr) {
            len = (end_addr - start_addr) + 1;
        }
    }
    if (len == 0) return false;

    size_t fo = 0;
    if (!MapAddressToFileOffset(start_addr, region, nv.size(), fo) || fo + len > nv.size()) {
        return false;
    }
    out_bytes.assign(nv.begin() + fo, nv.begin() + fo + static_cast<size_t>(len));
    return true;
}

std::unordered_map<uint8_t, std::string> BuildCharMap(const json& map_json, const json& field) {
    std::unordered_map<uint8_t, std::string> cmap;
    auto ingest = [&](const json& src) {
        if (src.is_object()) {
            for (auto it = src.begin(); it != src.end(); ++it) {
                if (!it.value().is_string()) continue;
                try {
                    const uint64_t code = std::stoull(it.key(), nullptr, 0);
                    if (code <= 0xFF) {
                        cmap[static_cast<uint8_t>(code)] = it.value().get<std::string>();
                    }
                } catch (...) {}
            }
        } else if (src.is_array()) {
            for (size_t i = 0; i < src.size() && i <= 0xFF; ++i) {
                if (src[i].is_string()) {
                    cmap[static_cast<uint8_t>(i)] = src[i].get<std::string>();
                }
            }
        }
    };
    if (map_json.contains("char_map")) ingest(map_json["char_map"]);
    if (field.contains("char_map")) ingest(field["char_map"]);
    return cmap;
}

std::string ExtractDefaultString(const json& field) {
    const json* def = nullptr;
    if (field.contains("default_value")) def = &field["default_value"];
    else if (field.contains("default")) def = &field["default"];
    if (!def || !def->is_string()) return "";

    std::string clean;
    for (char ch : def->get<std::string>()) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (u >= 0x20 && u <= 0x7E) clean.push_back(ch);
    }
    return TrimAscii(clean);
}

std::string DecodeChars(
    const std::vector<uint8_t>& raw,
    const NvramRegion& region,
    const json& map_json,
    const json& field)
{
    const auto cmap = BuildCharMap(map_json, field);
    uint8_t mask = 0xFF;
    if (field.contains("mask")) {
        uint64_t m = 0xFF;
        if (ParseHexOrInt(field["mask"], m)) mask = static_cast<uint8_t>(m & 0xFF);
    }

    const std::string nibble = field.contains("nibble") && field["nibble"].is_string()
        ? ToLowerAscii(field["nibble"].get<std::string>()) : region.nibble;
    const std::string null_mode = field.contains("null") && field["null"].is_string()
        ? ToLowerAscii(field["null"].get<std::string>()) : "";

    std::vector<uint8_t> bytes = raw;

    // 4-bit NVRAM platforms (e.g. Gottlieb System 80B) store each ASCII character across 2 consecutive nibbles.
    if (cmap.empty() && (nibble == "low" || nibble == "high") && bytes.size() >= 2 && (bytes.size() % 2 == 0)) {
        std::vector<uint8_t> reassembled;
        reassembled.reserve(bytes.size() / 2);
        for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
            const uint8_t n0 = (nibble == "high") ? ((bytes[i] >> 4) & 0x0F) : (bytes[i] & 0x0F);
            const uint8_t n1 = (nibble == "high") ? ((bytes[i + 1] >> 4) & 0x0F) : (bytes[i + 1] & 0x0F);
            reassembled.push_back(static_cast<uint8_t>((n0 << 4) | n1));
        }
        bytes = std::move(reassembled);
    }

    std::string out;
    for (uint8_t b : bytes) {
        if (null_mode == "terminate" && b == 0x00) {
            break;
        }
        const uint8_t ch = static_cast<uint8_t>(b & mask);
        if (null_mode == "terminate" && ch == 0x00) {
            break;
        }
        if (!cmap.empty()) {
            const auto it = cmap.find(ch);
            if (it != cmap.end()) {
                out += it->second;
            }
            continue;
        }
        if (ch == 0x00 && null_mode == "space") {
            out.push_back(' ');
        } else if (ch >= 0x20 && ch <= 0x7E) {
            out.push_back(static_cast<char>(ch));
        }
    }

    out = TrimAscii(out);
    // Sega Whitestar 10-char name buffers pad unused trailing slots with 0x5B ('[' = 'Z' + 1)
    if (out.size() >= 2 && out[out.size() - 1] == '[' && out[out.size() - 2] == '[') {
        while (!out.empty() && out.back() == '[') out.pop_back();
        out = TrimAscii(out);
    }
    if (out.empty()) {
        out = ExtractDefaultString(field);
    }
    return out;
}

struct DecodedNumeric {
    uint64_t int_value = 0;
    double float_value = 0.0;
    bool is_fractional = false;
    std::string formatted;
};

std::string FormatUnitsSuffix(const json& field) {
    if (field.contains("suffix") && field["suffix"].is_string()) {
        return field["suffix"].get<std::string>();
    }
    if (field.contains("units") && field["units"].is_string()) {
        const std::string u = ToLowerAscii(TrimAscii(field["units"].get<std::string>()));
        if (u == "seconds" || u == "second" || u == "sec" || u == "s") {
            return " SEC";
        }
        if (!u.empty()) {
            return " " + ToUpperAscii(u);
        }
    }
    return "";
}

bool TryApplyDefaultNumeric(const json& field, DecodedNumeric& out) {
    const json* def = nullptr;
    if (field.contains("default_value")) def = &field["default_value"];
    else if (field.contains("default")) def = &field["default"];
    if (!def) return false;

    uint64_t iv = 0;
    if (ParseHexOrInt(*def, iv)) {
        out.int_value = iv;
        out.float_value = static_cast<double>(iv);
        out.is_fractional = false;
        out.formatted = FormatScoreWithCommas(iv) + FormatUnitsSuffix(field);
        return true;
    }
    double dv = 0.0;
    if (ParseDouble(*def, dv) && dv >= 0.0) {
        out.float_value = dv;
        out.int_value = static_cast<uint64_t>(std::llround(dv));
        out.is_fractional = (std::abs(dv - std::round(dv)) > 1e-6);
        std::ostringstream oss;
        if (out.is_fractional) oss << std::fixed << std::setprecision(2) << dv;
        else oss << FormatScoreWithCommas(out.int_value);
        out.formatted = oss.str() + FormatUnitsSuffix(field);
        return true;
    }
    return false;
}

bool DecodeNumeric(
    const std::vector<uint8_t>& raw,
    const NvramRegion& region,
    const json& field,
    DecodedNumeric& out)
{
    out = {};
    if (raw.empty()) return TryApplyDefaultNumeric(field, out);

    const std::string enc = field.contains("encoding") && field["encoding"].is_string()
        ? ToLowerAscii(field["encoding"].get<std::string>()) : "int";
    const std::string endian = field.contains("endian") && field["endian"].is_string()
        ? ToLowerAscii(field["endian"].get<std::string>()) : region.endian;
    const std::string nibble = field.contains("nibble") && field["nibble"].is_string()
        ? ToLowerAscii(field["nibble"].get<std::string>()) : region.nibble;

    bool packed = (nibble == "both");
    if (region.has_packed_override) packed = region.packed;
    if (field.contains("packed") && field["packed"].is_boolean()) {
        packed = field["packed"].get<bool>();
    }

    uint8_t mask = 0xFF;
    if (field.contains("mask")) {
        uint64_t m = 0xFF;
        if (ParseHexOrInt(field["mask"], m)) mask = static_cast<uint8_t>(m & 0xFF);
    }

    std::vector<uint8_t> ordered = raw;
    if (endian == "little") {
        std::reverse(ordered.begin(), ordered.end());
    }

    uint64_t raw_val = 0;
    if (enc == "bcd") {
        bool saw_digit = false;
        for (uint8_t b : ordered) {
            b &= mask;
            if (!packed || nibble == "low" || nibble == "high") {
                const uint8_t d = (nibble == "high") ? ((b >> 4) & 0x0F) : (b & 0x0F);
                // Bally AS-2518-17/35 stores 0xF as a blank (leading-zero suppressed) display digit
                if (d == 0x0F && !saw_digit) {
                    continue;
                }
                if (d > 9) return TryApplyDefaultNumeric(field, out);
                saw_digit = true;
                raw_val = raw_val * 10 + d;
            } else {
                const uint8_t hi = (b >> 4) & 0x0F;
                const uint8_t lo = b & 0x0F;
                if (hi > 9 || lo > 9) return TryApplyDefaultNumeric(field, out);
                saw_digit = true;
                raw_val = raw_val * 100 + hi * 10 + lo;
            }
        }
        if (!saw_digit) return TryApplyDefaultNumeric(field, out);
    } else if (enc == "int") {
        for (uint8_t b : ordered) {
            b &= mask;
            if (nibble == "low") {
                raw_val = (raw_val << 4) | (b & 0x0F);
            } else if (nibble == "high") {
                raw_val = (raw_val << 4) | ((b >> 4) & 0x0F);
            } else {
                raw_val = (raw_val << 8) | b;
            }
        }
    } else {
        return false;
    }

    // Apply scale (exact uint64_t when integer; double when fractional like LOTR 0.01s)
    bool is_fractional = false;
    double scaled_float = static_cast<double>(raw_val);
    uint64_t scaled_int = raw_val;

    if (field.contains("scale")) {
        double scale_d = 1.0;
        if (field["scale"].is_number_unsigned() || field["scale"].is_number_integer()) {
            const int64_t si = field["scale"].get<int64_t>();
            if (si > 0) {
                scaled_int = raw_val * static_cast<uint64_t>(si);
                scaled_float = static_cast<double>(scaled_int);
            }
        } else if (ParseDouble(field["scale"], scale_d) && scale_d > 0.0) {
            const double rounded = std::round(scale_d);
            if (std::abs(scale_d - rounded) < 1e-9 && rounded >= 1.0) {
                scaled_int = raw_val * static_cast<uint64_t>(rounded);
                scaled_float = static_cast<double>(scaled_int);
            } else {
                is_fractional = true;
                scaled_float = static_cast<double>(raw_val) * scale_d;
                scaled_int = static_cast<uint64_t>(std::llround(scaled_float));
            }
        }
    }

    if (field.contains("offset")) {
        uint64_t off_u = 0;
        if (ParseHexOrInt(field["offset"], off_u)) {
            scaled_int += off_u;
            scaled_float += static_cast<double>(off_u);
        }
    }

    out.int_value = scaled_int;
    out.float_value = scaled_float;
    out.is_fractional = is_fractional;

    if (is_fractional) {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2) << scaled_float;
        out.formatted = oss.str() + FormatUnitsSuffix(field);
    } else {
        out.formatted = FormatScoreWithCommas(scaled_int) + FormatUnitsSuffix(field);
    }
    return true;
}

std::string ExpandRepeatLabel(std::string s, uint64_t one_based_index, bool is_repeated) {
    if (s.empty()) return s;
    const std::string idx_str = std::to_string(one_based_index);
    bool replaced = false;
    size_t pos = 0;
    while ((pos = s.find("{#}", pos)) != std::string::npos) {
        s.replace(pos, 3, idx_str);
        pos += idx_str.size();
        replaced = true;
    }
    if (is_repeated && !replaced) {
        s += " #" + idx_str;
    }
    return s;
}

} // namespace

ExtractionStatus ExtractPinMameNv(
    const std::filesystem::path& nv_path,
    const MemmapLoader& loader,
    const std::string& table_name,
    HighScoreData& out_data,
    std::string& detail_out)
{
    detail_out.clear();
    out_data = {};
    out_data.table_name = table_name;
    out_data.source_type = ScoreSourceType::PinMAME;
    out_data.rom_name = ToLowerAscii(PathToUtf8(nv_path.stem()));

    std::ifstream ifs(nv_path, std::ios::binary);
    if (!ifs) {
        detail_out = "Unable to open NVRAM file: " + PathToUtf8(nv_path);
        return ExtractionStatus::Error;
    }
    std::vector<uint8_t> nv((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    if (nv.size() < 4) {
        detail_out = "NVRAM file too small (" + std::to_string(nv.size()) + " bytes): " + PathToUtf8(nv_path.filename());
        return ExtractionStatus::Error;
    }

    if (IsSternSpikeNvram(nv)) {
        return ExtractSternSpikeNvBytes(nv, out_data.rom_name, table_name, out_data, detail_out);
    }

    ResolvedRomMap resolved;
    if (!loader.LoadRomMap(out_data.rom_name, resolved, detail_out)) {
        return ExtractionStatus::SkippedUnmapped;
    }

    const json& map_json = resolved.map_json;
    const NvramRegion& region = resolved.region;

    bool any_initials = false;
    if (map_json.contains("high_scores") && map_json["high_scores"].is_array()) {
        for (const auto& entry : map_json["high_scores"]) {
            if (!entry.is_object()) continue;
            const std::string label = entry.value("label", "");
            const std::string short_label = entry.value("short_label", "");
            const std::string ll = ToLowerAscii(label);
            const std::string sl = ToLowerAscii(short_label);

            // Skip Buy-In rows so primary leaderboard stays focused on standard play
            if (ll.find("buy-in") != std::string::npos || ll.find("buy in") != std::string::npos ||
                sl.find("bi#") != std::string::npos || sl == "bi") {
                continue;
            }
            if (!entry.contains("score")) continue;

            std::vector<uint8_t> score_bytes;
            DecodedNumeric decoded;
            if (!ExtractRawBytes(nv, region, entry["score"], 0, score_bytes) ||
                !DecodeNumeric(score_bytes, region, entry["score"], decoded)) {
                continue;
            }

            HighScoreEntry hs;
            hs.label = label;
            hs.short_label = short_label;
            hs.score_numeric = decoded.int_value;
            hs.score_formatted = decoded.formatted;

            if (entry.contains("initials")) {
                std::vector<uint8_t> init_bytes;
                if (ExtractRawBytes(nv, region, entry["initials"], 0, init_bytes)) {
                    hs.initials = DecodeChars(init_bytes, region, map_json, entry["initials"]);
                    if (!hs.initials.empty()) any_initials = true;
                }
            }

            hs.is_grand_champion = (ll.find("grand") != std::string::npos || sl == "gc");
            out_data.high_scores.push_back(std::move(hs));
            if (out_data.high_scores.size() >= 5) break;
        }
    }

    out_data.is_hstd_only = (!out_data.high_scores.empty() && !any_initials);

    if (map_json.contains("mode_champions") && map_json["mode_champions"].is_array()) {
        for (const auto& entry : map_json["mode_champions"]) {
            if (!entry.is_object()) continue;

            // Optional repeat expansion ({ "count": N, "step": S })
            uint64_t repeat_count = 1;
            uint64_t repeat_step = 0;
            if (entry.contains("repeat") && entry["repeat"].is_object()) {
                if (entry["repeat"].contains("count")) ParseHexOrInt(entry["repeat"]["count"], repeat_count);
                if (entry["repeat"].contains("step")) ParseHexOrInt(entry["repeat"]["step"], repeat_step);
                if (repeat_count == 0) repeat_count = 1;
                if (repeat_count > 5) repeat_count = 5;
            }

            for (uint64_t r = 0; r < repeat_count; ++r) {
                if (out_data.mode_champions.size() >= 5) break;
                const uint64_t step_off = r * repeat_step;

                ModeChampionEntry mc;
                mc.label = ExpandRepeatLabel(entry.value("label", ""), r + 1, repeat_count > 1);
                mc.short_label = ExpandRepeatLabel(entry.value("short_label", ""), r + 1, repeat_count > 1);

                if (entry.contains("initials")) {
                    std::vector<uint8_t> init_bytes;
                    if (ExtractRawBytes(nv, region, entry["initials"], step_off, init_bytes)) {
                        mc.initials = DecodeChars(init_bytes, region, map_json, entry["initials"]);
                    }
                }

                const json* val_field = nullptr;
                if (entry.contains("score") && entry["score"].is_object()) {
                    val_field = &entry["score"];
                } else if (entry.contains("counter") && entry["counter"].is_object()) {
                    val_field = &entry["counter"];
                }

                bool has_nonzero_val = false;
                if (val_field != nullptr) {
                    std::vector<uint8_t> val_bytes;
                    DecodedNumeric decoded;
                    if (ExtractRawBytes(nv, region, *val_field, step_off, val_bytes) &&
                        DecodeNumeric(val_bytes, region, *val_field, decoded)) {
                        mc.value_formatted = decoded.formatted;
                        has_nonzero_val = (decoded.int_value > 0 || decoded.float_value > 0.0);
                    }
                } else if (!mc.initials.empty()) {
                    mc.value_formatted = "CHAMPION";
                }

                // Skip empty unclaimed mode champions (blank initials AND zero/missing value)
                if (!mc.initials.empty() || has_nonzero_val) {
                    out_data.mode_champions.push_back(std::move(mc));
                }
            }
            if (out_data.mode_champions.size() >= 5) break;
        }
    }

    if (out_data.Empty()) {
        detail_out = "No decodable high scores found for ROM '" + out_data.rom_name + "'";
        return ExtractionStatus::Error;
    }

    if (resolved.is_custom) {
        detail_out = "custom_map:" + resolved.resolved_rom;
    } else if (resolved.resolved_rom != resolved.requested_rom) {
        detail_out = "alias:" + resolved.requested_rom + "->" + resolved.resolved_rom;
    } else {
        detail_out = "memmap:" + resolved.resolved_rom;
    }
    return ExtractionStatus::Ok;
}

ExtractionResult ExtractPinMameFromTableDir(
    const std::filesystem::path& table_dir,
    const MemmapLoader& loader,
    const std::string& preferred_rom)
{
    ExtractionResult result;
    const std::string table_name = PathToUtf8(table_dir.filename());
    const std::filesystem::path nv_dir = table_dir / "pinmame" / "nvram";

    std::error_code ec;
    if (!std::filesystem::is_directory(nv_dir, ec)) {
        result.status = ExtractionStatus::SkippedNoSource;
        result.detail = "No pinmame\\nvram directory";
        return result;
    }

    struct Candidate {
        std::filesystem::path path;
        std::string rom;
        std::filesystem::file_time_type mtime{};
        bool has_map = false;
    };

    std::vector<Candidate> candidates;
    for (const auto& entry : std::filesystem::directory_iterator(nv_dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (ToLowerAscii(PathToUtf8(entry.path().extension())) != ".nv") continue;
        Candidate c;
        c.path = entry.path();
        c.rom = ToLowerAscii(PathToUtf8(entry.path().stem()));
        c.mtime = entry.last_write_time(ec);
        c.has_map = loader.HasMapForRom(c.rom) || IsSternSpikeNvramFile(c.path);
        candidates.push_back(std::move(c));
    }

    if (candidates.empty()) {
        result.status = ExtractionStatus::SkippedNoSource;
        result.detail = "No .nv files in pinmame\\nvram";
        return result;
    }

    const std::string pref_lower = ToLowerAscii(preferred_rom);
    std::sort(candidates.begin(), candidates.end(), [&](const Candidate& a, const Candidate& b) {
        const bool a_pref = !pref_lower.empty() && a.rom == pref_lower;
        const bool b_pref = !pref_lower.empty() && b.rom == pref_lower;
        if (a_pref != b_pref) return a_pref;
        if (a.has_map != b.has_map) return a.has_map;
        if (a.mtime != b.mtime) return a.mtime > b.mtime;
        return a.rom < b.rom;
    });

    ExtractionStatus best_skip = ExtractionStatus::SkippedUnmapped;
    std::string best_detail;
    std::filesystem::path best_src;

    for (const auto& cand : candidates) {
        HighScoreData data;
        std::string detail;
        const ExtractionStatus st = ExtractPinMameNv(cand.path, loader, table_name, data, detail);
        if (st == ExtractionStatus::Ok) {
            result.status = ExtractionStatus::Ok;
            result.data = std::move(data);
            result.source_file = cand.path;
            result.detail = detail;
            return result;
        }
        if (best_src.empty() || st == ExtractionStatus::SkippedSpike) {
            best_skip = st;
            best_detail = detail;
            best_src = cand.path;
        }
    }

    result.status = best_skip;
    result.source_file = best_src;
    result.detail = best_detail;
    return result;
}

std::filesystem::path FindCentralNvramFile(
    const std::vector<std::filesystem::path>& central_nvram_dirs,
    const std::string& rom_name)
{
    const std::string rom_lower = ToLowerAscii(TrimAscii(rom_name));
    if (rom_lower.empty()) return {};

    const std::string target_file = rom_lower + ".nv";
    std::error_code ec;
    for (const auto& dir : central_nvram_dirs) {
        if (dir.empty() || !std::filesystem::is_directory(dir, ec)) continue;

        // Direct case-insensitive check (fast path on Windows NTFS)
        const std::filesystem::path direct = dir / PathFromUtf8(target_file);
        if (std::filesystem::is_regular_file(direct, ec)) {
            return direct;
        }

        // Case-insensitive directory scan fallback
        const auto dir_opts = std::filesystem::directory_options::skip_permission_denied;
        for (std::filesystem::directory_iterator it(dir, dir_opts, ec), end; it != end; it.increment(ec)) {
            if (ec) {
                ec.clear();
                continue;
            }
            std::error_code f_ec;
            if (!it->is_regular_file(f_ec) || f_ec) continue;
            if (ToLowerAscii(PathToUtf8(it->path().filename())) == target_file) {
                return it->path();
            }
        }
    }
    return {};
}

ExtractionResult ExtractPinMameFromCentralDirs(
    const std::vector<std::filesystem::path>& central_nvram_dirs,
    const std::string& table_name,
    const std::string& preferred_rom,
    const MemmapLoader& loader)
{
    ExtractionResult result;
    std::error_code ec;
    bool any_existing_dir = false;
    for (const auto& dir : central_nvram_dirs) {
        if (!dir.empty() && std::filesystem::is_directory(dir, ec)) {
            any_existing_dir = true;
            break;
        }
    }
    if (!any_existing_dir) {
        result.status = ExtractionStatus::SkippedNoSource;
        result.detail = "No central PinMAME nvram directory exists";
        return result;
    }

    const std::string rom_clean = ToLowerAscii(TrimAscii(preferred_rom));
    if (rom_clean.empty()) {
        // Strict rule: never guess an unrelated .nv from a shared central directory.
        result.status = ExtractionStatus::SkippedCentralNvram;
        result.detail = "Central NVRAM configured; play table once so its ROM can be identified";
        return result;
    }

    const auto nv_path = FindCentralNvramFile(central_nvram_dirs, rom_clean);
    if (nv_path.empty()) {
        result.status = ExtractionStatus::SkippedNoSource;
        result.detail = "Central NVRAM file '" + rom_clean + ".nv' not found";
        return result;
    }

    HighScoreData data;
    std::string detail;
    const ExtractionStatus st = ExtractPinMameNv(nv_path, loader, table_name, data, detail);
    result.status = st;
    result.source_file = nv_path;
    result.detail = detail;
    if (st == ExtractionStatus::Ok) {
        data.is_central_source = true;
        result.data = std::move(data);
        result.detail = "central_" + detail;
    }
    return result;
}

} // namespace hsc
