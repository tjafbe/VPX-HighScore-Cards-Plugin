#include "hsc/state_cache.h"
#include "hsc/atomic_io.h"
#include "hsc/path_utf8.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>

namespace hsc {

namespace {
constexpr int kStateCacheVersion = 1;
}

std::string StateCache::NormalizeTableKey(const std::filesystem::path& table_dir) {
    std::error_code ec;
    std::filesystem::path p = std::filesystem::weakly_canonical(table_dir, ec);
    if (ec || p.empty()) {
        p = table_dir.lexically_normal();
    }
    const auto u8 = p.u8string();
    std::string key(reinterpret_cast<const char*>(u8.data()), u8.size());
    for (char& ch : key) {
        if (ch == '\\') ch = '/';
        else if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    while (key.size() > 1 && key.back() == '/') {
        // Keep drive root like "c:/" intact
        if (key.size() == 3 && key[1] == ':') break;
        key.pop_back();
    }
    return key;
}

std::string StateCache::FormatCurrentUtcIso8601() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm utc_tm{};
#ifdef _WIN32
    gmtime_s(&utc_tm, &tt);
#else
    gmtime_r(&tt, &utc_tm);
#endif
    char buf[32];
    std::snprintf(
        buf, sizeof(buf),
        "%04d-%02d-%02dT%02d:%02d:%02dZ",
        utc_tm.tm_year + 1900,
        utc_tm.tm_mon + 1,
        utc_tm.tm_mday,
        utc_tm.tm_hour,
        utc_tm.tm_min,
        utc_tm.tm_sec);
    return std::string(buf);
}

void StateCache::SetPath(const std::filesystem::path& cache_path) {
    std::lock_guard<std::mutex> lock(mutex_);
    cache_path_ = cache_path;
}

bool StateCache::Load(const std::filesystem::path& cache_path, std::string& error_out) {
    error_out.clear();
    std::lock_guard<std::mutex> lock(mutex_);
    cache_path_ = cache_path;
    entries_.clear();
    dirty_ = false;

    std::error_code ec;
    if (cache_path_.empty() || !std::filesystem::exists(cache_path_, ec)) {
        return true;
    }

    std::ifstream ifs(cache_path_, std::ios::binary);
    if (!ifs) {
        error_out = "Unable to open state cache: " + PathToUtf8(cache_path_);
        return false;
    }

    try {
        nlohmann::json j = nlohmann::json::parse(ifs);
        if (!j.is_object()) {
            error_out = "State cache root is not a JSON object; starting clean";
            return false;
        }
        const int ver = j.value("version", 0);
        if (ver != kStateCacheVersion) {
            error_out = "State cache version mismatch (" + std::to_string(ver) + "); starting clean";
            return false;
        }
        if (j.contains("tables") && j["tables"].is_object()) {
            for (const auto& [key, val] : j["tables"].items()) {
                if (!val.is_object()) continue;
                StateCacheEntry e;
                e.hash = val.value("hash", "");
                e.output_file = val.value("output_file", "");
                e.source_file = val.value("source_file", "");
                e.rom_name = val.value("rom_name", "");
                e.vpreg_section = val.value("vpreg_section", "");
                e.is_central_source = val.value("is_central_source", false);
                e.style = val.value("style", 0);
                e.opacity = val.value("opacity", 65);
                e.updated_utc = val.value("updated_utc", "");
                if (!e.hash.empty()) {
                    entries_[key] = std::move(e);
                }
            }
        }
        return true;
    } catch (const std::exception& ex) {
        entries_.clear();
        error_out = std::string("Corrupt state cache JSON (starting clean): ") + ex.what();
        return false;
    }
}

bool StateCache::Save(std::string& error_out) {
    error_out.clear();
    std::filesystem::path target;
    std::string serialized;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (cache_path_.empty()) {
            error_out = "State cache path is empty";
            return false;
        }
        target = cache_path_;

        nlohmann::json tables_obj = nlohmann::json::object();
        for (const auto& [key, e] : entries_) {
            tables_obj[key] = {
                {"hash", e.hash},
                {"output_file", e.output_file},
                {"source_file", e.source_file},
                {"rom_name", e.rom_name},
                {"vpreg_section", e.vpreg_section},
                {"is_central_source", e.is_central_source},
                {"style", e.style},
                {"opacity", e.opacity},
                {"updated_utc", e.updated_utc}
            };
        }

        nlohmann::json root = {
            {"version", kStateCacheVersion},
            {"tables", std::move(tables_obj)}
        };
        serialized = root.dump(2) + "\n";
    }

    if (!WriteStringAtomic(target, serialized, error_out)) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        dirty_ = false;
    }
    return true;
}

bool StateCache::SaveIfDirty(std::string& error_out) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!dirty_ || cache_path_.empty()) return true;
    }
    return Save(error_out);
}

bool StateCache::IsUpToDate(const std::filesystem::path& table_dir, const std::string& state_hash) const {
    if (state_hash.empty() || table_dir.empty()) return false;
    const std::string key = NormalizeTableKey(table_dir);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = entries_.find(key);
        if (it == entries_.end() || it->second.hash != state_hash) {
            return false;
        }
    }

    const auto apng_path = GetHighScoreApngPath(table_dir);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(apng_path, ec)) return false;
    const auto sz = std::filesystem::file_size(apng_path, ec);
    return !ec && sz > 0;
}

bool StateCache::Lookup(const std::filesystem::path& table_dir, StateCacheEntry& out_entry) const {
    const std::string key = NormalizeTableKey(table_dir);
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = entries_.find(key);
    if (it == entries_.end()) return false;
    out_entry = it->second;
    return true;
}

void StateCache::Upsert(const std::filesystem::path& table_dir, const StateCacheEntry& entry) {
    const std::string key = NormalizeTableKey(table_dir);
    StateCacheEntry stored = entry;
    if (stored.updated_utc.empty()) {
        stored.updated_utc = FormatCurrentUtcIso8601();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    entries_[key] = std::move(stored);
    dirty_ = true;
}

bool StateCache::Remove(const std::filesystem::path& table_dir) {
    const std::string key = NormalizeTableKey(table_dir);
    std::lock_guard<std::mutex> lock(mutex_);
    const auto erased = entries_.erase(key);
    if (erased > 0) {
        dirty_ = true;
        return true;
    }
    return false;
}

void StateCache::Clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!entries_.empty()) {
        entries_.clear();
        dirty_ = true;
    }
}

size_t StateCache::Size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.size();
}

bool StateCache::IsDirty() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return dirty_;
}

std::filesystem::path StateCache::Path() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return cache_path_;
}

} // namespace hsc
