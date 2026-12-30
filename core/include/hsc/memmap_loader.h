#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>

namespace hsc {

struct NvramRegion {
    uint64_t cpu_base = 0;
    uint64_t size = 0;
    std::string endian = "big";
    std::string nibble = "both"; // "both", "low", "high"
    bool has_packed_override = false;
    bool packed = true;
};

struct ResolvedRomMap {
    std::string requested_rom;
    std::string resolved_rom;
    std::filesystem::path map_path;
    bool is_custom = false;
    NvramRegion region;
    nlohmann::json map_json;
};

// Loads and caches VPX bundled PinMAME memmaps (index.json, platforms/, maps/),
// plus plugin-local rom_aliases.json and custom_maps/*.json supplements.
class MemmapLoader {
public:
    bool Initialize(
        const std::filesystem::path& memmaps_dir,
        const std::filesystem::path& assets_dir,
        std::string& error_out);

    bool IsInitialized() const { return initialized_; }

    // Checks whether a ROM resolves via custom_maps, bundled index.json, or rom_aliases.json.
    bool HasMapForRom(const std::string& rom_name) const;

    // Resolves and parses the memory map + platform region for the requested ROM name.
    bool LoadRomMap(const std::string& rom_name, ResolvedRomMap& out_map, std::string& error_out) const;

    const std::filesystem::path& MemmapsDir() const { return memmaps_dir_; }
    const std::filesystem::path& AssetsDir() const { return assets_dir_; }

private:
    bool LoadPlatformRegion(const std::string& platform_name, NvramRegion& out_region) const;
    void LoadAliasesFromFile(const std::filesystem::path& aliases_path);
    void IndexCustomMapsFromDir(const std::filesystem::path& custom_dir);

    bool initialized_ = false;
    std::filesystem::path memmaps_dir_;
    std::filesystem::path assets_dir_;

    // Lowercase ROM name -> relative map path inside memmaps_dir_
    std::unordered_map<std::string, std::string> bundled_index_;
    // Lowercase clone ROM name -> lowercase target ROM name
    std::unordered_map<std::string, std::string> rom_aliases_;
    // Lowercase ROM name -> absolute path to custom map JSON
    std::unordered_map<std::string, std::filesystem::path> custom_maps_;
    // Lowercase platform name -> parsed NvramRegion
    mutable std::unordered_map<std::string, NvramRegion> platform_cache_;
};

} // namespace hsc
