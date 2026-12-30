#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace hsc {

// Writes bytes to a temporary file in target.parent_path(), flushes, and atomically replaces target
// via MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH).
bool WriteFileAtomic(
    const std::filesystem::path& target,
    const void* data,
    size_t size,
    std::string& error_out);

bool WriteStringAtomic(
    const std::filesystem::path& target,
    std::string_view content,
    std::string& error_out);

// Computes an 8-character lowercase hex FNV-1a hash of the buffer.
std::string ComputeHash8Hex(const void* data, size_t size);

// Returns the canonical table-local output path:
//   <table_dir>\medias\(HighScores) <TableFolderName>.apng
std::filesystem::path GetHighScoreApngPath(const std::filesystem::path& table_dir);

// Removes <table_dir>\medias\(HighScores) <TableFolderName>.apng if present.
// Sets out_was_removed=true when an existing file was deleted.
bool RemoveHighScoreApng(
    const std::filesystem::path& table_dir,
    bool& out_was_removed,
    std::string& error_out);

// Writes <table_dir>\medias\(HighScores) <TableFolderName>.apng atomically.
bool WriteHashedHighScoreApng(
    const std::filesystem::path& table_dir,
    const void* data,
    size_t size,
    std::filesystem::path& out_path,
    bool& out_was_unchanged,
    std::string& error_out);

} // namespace hsc
