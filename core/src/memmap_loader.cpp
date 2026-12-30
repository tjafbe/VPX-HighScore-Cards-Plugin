#include "hsc/memmap_loader.h"
#include "hsc/path_utf8.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace hsc {

namespace {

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

bool ParseHexOrInt(const nlohmann::json& j, uint64_t& out) {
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

void ApplyNvramSegment(const nlohmann::json& seg, NvramRegion& out) {
    if (!seg.is_object()) return;
    if (seg.contains("address")) ParseHexOrInt(seg["address"], out.cpu_base);
    if (seg.contains("size")) ParseHexOrInt(seg["size"], out.size);
    if (seg.contains("nibble") && seg["nibble"].is_string()) {
        out.nibble = ToLowerAscii(seg["nibble"].get<std::string>());
    }
    if (seg.contains("packed") && seg["packed"].is_boolean()) {
        out.has_packed_override = true;
        out.packed = seg["packed"].get<bool>();
    }
}

} // namespace

bool MemmapLoader::Initialize(
    const std::filesystem::path& memmaps_dir,
    const std::filesystem::path& assets_dir,
    std::string& error_out)
{
    error_out.clear();
    initialized_ = false;
    memmaps_dir_ = memmaps_dir;
    assets_dir_ = assets_dir;
    bundled_index_.clear();
    rom_aliases_.clear();
    custom_maps_.clear();
    platform_cache_.clear();

    // 1. Load optional plugin-local rom_aliases.json & custom_maps/
    if (!assets_dir_.empty()) {
        LoadAliasesFromFile(assets_dir_ / "rom_aliases.json");
        IndexCustomMapsFromDir(assets_dir_ / "custom_maps");
    }

    // 2. Load VPX bundled memmaps/index.json (if present)
    std::error_code ec;
    const std::filesystem::path index_path = memmaps_dir_ / "index.json";
    if (!memmaps_dir_.empty() && std::filesystem::is_regular_file(index_path, ec)) {
        std::ifstream ifs(index_path);
        if (!ifs) {
            error_out = "Unable to open memmaps index.json at " + PathToUtf8(index_path);
            return false;
        }
        nlohmann::json idx_json;
        try {
            ifs >> idx_json;
        } catch (const std::exception& e) {
            error_out = std::string("Failed to parse memmaps index.json: ") + e.what();
            return false;
        }
        if (idx_json.is_object()) {
            for (auto it = idx_json.begin(); it != idx_json.end(); ++it) {
                if (it.value().is_string()) {
                    bundled_index_[ToLowerAscii(it.key())] = it.value().get<std::string>();
                }
            }
        }
    } else if (custom_maps_.empty()) {
        error_out = "No memmaps index.json found at " + PathToUtf8(index_path) + " and no custom maps loaded";
        return false;
    }

    initialized_ = true;
    return true;
}

void MemmapLoader::LoadAliasesFromFile(const std::filesystem::path& aliases_path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(aliases_path, ec)) return;
    std::ifstream ifs(aliases_path);
    if (!ifs) return;

    nlohmann::json j;
    try {
        ifs >> j;
    } catch (...) {
        return;
    }
    if (!j.is_object()) return;

    const nlohmann::json* obj = &j;
    if (j.contains("aliases") && j["aliases"].is_object()) {
        obj = &j["aliases"];
    }
    for (auto it = obj->begin(); it != obj->end(); ++it) {
        if (!it.key().empty() && it.key()[0] == '_') continue;
        if (it.value().is_string()) {
            rom_aliases_[ToLowerAscii(it.key())] = ToLowerAscii(it.value().get<std::string>());
        }
    }
}

void MemmapLoader::IndexCustomMapsFromDir(const std::filesystem::path& custom_dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(custom_dir, ec)) return;

    for (const auto& entry : std::filesystem::directory_iterator(custom_dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (ToLowerAscii(PathToUtf8(entry.path().extension())) != ".json") continue;

        const std::string stem = ToLowerAscii(PathToUtf8(entry.path().stem()));
        if (!stem.empty()) {
            custom_maps_[stem] = entry.path();
        }

        // Also register any ROMs declared inside _metadata.roms
        std::ifstream ifs(entry.path());
        if (!ifs) continue;
        nlohmann::json j;
        try {
            ifs >> j;
        } catch (...) {
            continue;
        }
        if (j.contains("_metadata") && j["_metadata"].is_object() &&
            j["_metadata"].contains("roms") && j["_metadata"]["roms"].is_array()) {
            for (const auto& r : j["_metadata"]["roms"]) {
                if (r.is_string()) {
                    const std::string rn = ToLowerAscii(r.get<std::string>());
                    if (!rn.empty()) {
                        custom_maps_[rn] = entry.path();
                    }
                }
            }
        }
    }
}

bool MemmapLoader::HasMapForRom(const std::string& rom_name) const {
    if (!initialized_) return false;
    const std::string key = ToLowerAscii(rom_name);
    if (custom_maps_.find(key) != custom_maps_.end()) return true;
    if (bundled_index_.find(key) != bundled_index_.end()) return true;

    const auto alias_it = rom_aliases_.find(key);
    if (alias_it != rom_aliases_.end()) {
        if (custom_maps_.find(alias_it->second) != custom_maps_.end()) return true;
        if (bundled_index_.find(alias_it->second) != bundled_index_.end()) return true;
    }
    return false;
}

bool MemmapLoader::LoadPlatformRegion(const std::string& platform_name, NvramRegion& out_region) const {
    out_region = {};
    if (platform_name.empty()) return true;

    const std::string key = ToLowerAscii(platform_name);
    const auto cached = platform_cache_.find(key);
    if (cached != platform_cache_.end()) {
        out_region = cached->second;
        return true;
    }

    if (memmaps_dir_.empty()) return false;
    const std::filesystem::path p = memmaps_dir_ / "platforms" / (platform_name + ".json");
    std::ifstream ifs(p);
    if (!ifs) return false;

    nlohmann::json j;
    try {
        ifs >> j;
    } catch (...) {
        return false;
    }

    if (j.contains("endian") && j["endian"].is_string()) {
        out_region.endian = ToLowerAscii(j["endian"].get<std::string>());
    }
    if (j.contains("nibble") && j["nibble"].is_string()) {
        out_region.nibble = ToLowerAscii(j["nibble"].get<std::string>());
    }
    if (j.contains("packed") && j["packed"].is_boolean()) {
        out_region.has_packed_override = true;
        out_region.packed = j["packed"].get<bool>();
    }

    if (j.contains("memory_layout")) {
        const auto& ml = j["memory_layout"];
        if (ml.is_array()) {
            for (const auto& seg : ml) {
                if (seg.is_object() && seg.contains("type") && seg["type"].is_string() &&
                    ToLowerAscii(seg["type"].get<std::string>()) == "nvram") {
                    ApplyNvramSegment(seg, out_region);
                    break;
                }
            }
        } else if (ml.is_object()) {
            // Capcom and Alvin G. store memory_layout as a single JSON object
            if (!ml.contains("type") ||
                (ml["type"].is_string() && ToLowerAscii(ml["type"].get<std::string>()) == "nvram")) {
                ApplyNvramSegment(ml, out_region);
            }
        }
    }

    platform_cache_[key] = out_region;
    return true;
}

bool MemmapLoader::LoadRomMap(const std::string& rom_name, ResolvedRomMap& out_map, std::string& error_out) const {
    error_out.clear();
    out_map = {};
    if (!initialized_) {
        error_out = "MemmapLoader is not initialized";
        return false;
    }

    const std::string req = ToLowerAscii(rom_name);
    out_map.requested_rom = req;
    out_map.resolved_rom = req;

    // Resolution order:
    // 1. custom_maps/<rom>.json (allows verified user/community supplements & fixes)
    // 2. bundled memmaps/index.json direct lookup
    // 3. rom_aliases.json fallback -> bundled index.json (or custom_maps/)
    if (const auto cit = custom_maps_.find(req); cit != custom_maps_.end()) {
        out_map.map_path = cit->second;
        out_map.is_custom = true;
    } else if (const auto bit = bundled_index_.find(req); bit != bundled_index_.end()) {
        out_map.map_path = memmaps_dir_ / bit->second;
    } else if (const auto ait = rom_aliases_.find(req); ait != rom_aliases_.end()) {
        out_map.resolved_rom = ait->second;
        if (const auto b2 = bundled_index_.find(ait->second); b2 != bundled_index_.end()) {
            out_map.map_path = memmaps_dir_ / b2->second;
        } else if (const auto c2 = custom_maps_.find(ait->second); c2 != custom_maps_.end()) {
            out_map.map_path = c2->second;
            out_map.is_custom = true;
        }
    }

    if (out_map.map_path.empty()) {
        error_out = "No memmap found for ROM '" + req + "'";
        return false;
    }

    std::ifstream ifs(out_map.map_path);
    if (!ifs) {
        error_out = "Unable to open ROM map file: " + PathToUtf8(out_map.map_path);
        return false;
    }
    try {
        ifs >> out_map.map_json;
    } catch (const std::exception& e) {
        error_out = std::string("Failed to parse ROM map ") + PathToUtf8(out_map.map_path) + ": " + e.what();
        return false;
    }

    if (out_map.map_json.contains("_metadata") && out_map.map_json["_metadata"].is_object() &&
        out_map.map_json["_metadata"].contains("platform") && out_map.map_json["_metadata"]["platform"].is_string()) {
        LoadPlatformRegion(out_map.map_json["_metadata"]["platform"].get<std::string>(), out_map.region);
    }

    // Allow map-level overrides (useful for custom maps without a platform file)
    if (out_map.map_json.contains("endian") && out_map.map_json["endian"].is_string()) {
        out_map.region.endian = ToLowerAscii(out_map.map_json["endian"].get<std::string>());
    }
    if (out_map.map_json.contains("nibble") && out_map.map_json["nibble"].is_string()) {
        out_map.region.nibble = ToLowerAscii(out_map.map_json["nibble"].get<std::string>());
    }
    if (out_map.map_json.contains("packed") && out_map.map_json["packed"].is_boolean()) {
        out_map.region.has_packed_override = true;
        out_map.region.packed = out_map.map_json["packed"].get<bool>();
    }
    if (out_map.map_json.contains("cpu_base")) {
        ParseHexOrInt(out_map.map_json["cpu_base"], out_map.region.cpu_base);
    }

    return true;
}

} // namespace hsc
