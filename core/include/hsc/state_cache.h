#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>

namespace hsc {

struct StateCacheEntry {
    std::string hash;
    std::string output_file;
    std::string source_file;
    std::string rom_name;
    std::string vpreg_section;
    bool is_central_source = false;
    int style = 0;
    int opacity = 65;
    std::string updated_utc;
};

// Persistent hash-gated per-table render state cache stored in
// AppData\Roaming\VPinballX\10.9\plugins\HighScoreCards\state_cache.json
// (never stored inside Tables\).
class StateCache {
public:
    StateCache() = default;

    // Sets the backing file path without loading from disk.
    void SetPath(const std::filesystem::path& cache_path);

    // Loads entries from cache_path. Missing file succeeds cleanly with an empty cache.
    // Corrupt/unreadable JSON resets to an empty cache and returns false with error_out set.
    bool Load(const std::filesystem::path& cache_path, std::string& error_out);

    // Atomically persists the full cache JSON to disk via WriteStringAtomic.
    bool Save(std::string& error_out);

    // Saves only if modified since the last Load/Save.
    bool SaveIfDirty(std::string& error_out);

    // Returns true iff the cached hash matches state_hash AND the table's canonical
    // `(HighScores) <TableName>.apng` exists on disk and is non-empty.
    bool IsUpToDate(const std::filesystem::path& table_dir, const std::string& state_hash) const;

    bool Lookup(const std::filesystem::path& table_dir, StateCacheEntry& out_entry) const;
    void Upsert(const std::filesystem::path& table_dir, const StateCacheEntry& entry);
    bool Remove(const std::filesystem::path& table_dir);
    void Clear();

    size_t Size() const;
    bool IsDirty() const;
    std::filesystem::path Path() const;

    static std::string NormalizeTableKey(const std::filesystem::path& table_dir);
    static std::string FormatCurrentUtcIso8601();

private:
    mutable std::mutex mutex_;
    std::filesystem::path cache_path_;
    std::map<std::string, StateCacheEntry> entries_;
    bool dirty_ = false;
};

} // namespace hsc
