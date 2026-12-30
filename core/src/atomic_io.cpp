#include "hsc/atomic_io.h"
#include "hsc/path_utf8.h"

#include <atomic>
#include <filesystem>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#else
#include <cstdio>
#include <fstream>
#endif

namespace hsc {

namespace {
std::atomic<uint64_t> g_tmp_counter{0};
}

bool WriteFileAtomic(
    const std::filesystem::path& target,
    const void* data,
    size_t size,
    std::string& error_out)
{
    error_out.clear();
    if (target.empty()) {
        error_out = "Target path is empty";
        return false;
    }

    std::error_code ec;
    const auto parent = target.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            error_out = "Failed to create parent directory: " + ec.message();
            return false;
        }
    }

    const uint64_t seq = ++g_tmp_counter;
#ifdef _WIN32
    const DWORD pid = GetCurrentProcessId();
    std::wostringstream tmp_name;
    tmp_name << L".hsc_tmp_" << pid << L"_" << seq << L"_" << target.filename().wstring();
    const std::filesystem::path tmp_path = parent.empty() ? std::filesystem::path(tmp_name.str()) : (parent / tmp_name.str());

    HANDLE hFile = CreateFileW(
        tmp_path.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        error_out = "CreateFileW failed for temp file (Win32 error " + std::to_string(GetLastError()) + ")";
        return false;
    }

    const uint8_t* ptr = static_cast<const uint8_t*>(data);
    size_t remaining = size;
    while (remaining > 0) {
        const DWORD chunk = static_cast<DWORD>(remaining > 0x10000000u ? 0x10000000u : remaining);
        DWORD written = 0;
        if (!WriteFile(hFile, ptr, chunk, &written, nullptr) || written == 0) {
            const DWORD err = GetLastError();
            CloseHandle(hFile);
            DeleteFileW(tmp_path.c_str());
            error_out = "WriteFile failed (Win32 error " + std::to_string(err) + ")";
            return false;
        }
        ptr += written;
        remaining -= written;
    }

    if (!FlushFileBuffers(hFile)) {
        const DWORD err = GetLastError();
        CloseHandle(hFile);
        DeleteFileW(tmp_path.c_str());
        error_out = "FlushFileBuffers failed (Win32 error " + std::to_string(err) + ")";
        return false;
    }

    CloseHandle(hFile);

    if (!MoveFileExW(tmp_path.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD err = GetLastError();
        DeleteFileW(tmp_path.c_str());
        error_out = "MoveFileExW failed (Win32 error " + std::to_string(err) + ")";
        return false;
    }

    return true;
#else
    const std::filesystem::path tmp_path = parent / PathFromUtf8(".hsc_tmp_" + std::to_string(seq) + "_" + PathToUtf8(target.filename()));
    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            error_out = "Failed to open temp file for writing";
            return false;
        }
        ofs.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        ofs.flush();
        if (!ofs) {
            error_out = "Failed to write temp file";
            return false;
        }
    }
    std::filesystem::rename(tmp_path, target, ec);
    if (ec) {
        std::filesystem::remove(tmp_path, ec);
        error_out = "Failed to rename temp file: " + ec.message();
        return false;
    }
    return true;
#endif
}

bool WriteStringAtomic(
    const std::filesystem::path& target,
    std::string_view content,
    std::string& error_out)
{
    return WriteFileAtomic(target, content.data(), content.size(), error_out);
}

std::string ComputeHash8Hex(const void* data, size_t size) {
    uint64_t hash = 14695981039346656037ULL;
    const uint8_t* ptr = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash ^= ptr[i];
        hash *= 1099511628211ULL;
    }
    const uint32_t folded = static_cast<uint32_t>((hash >> 32) ^ (hash & 0xFFFFFFFFu));
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%08x", folded);
    return std::string(buf);
}

std::filesystem::path GetHighScoreApngPath(const std::filesystem::path& table_dir) {
    const std::wstring folder_name = table_dir.filename().wstring();
    return table_dir / L"medias" / (L"(HighScores) " + folder_name + L".apng");
}

bool RemoveHighScoreApng(
    const std::filesystem::path& table_dir,
    bool& out_was_removed,
    std::string& error_out)
{
    error_out.clear();
    out_was_removed = false;

    const auto target = GetHighScoreApngPath(table_dir);
    std::error_code ec;
    if (!std::filesystem::exists(target, ec)) {
        return true;
    }

#ifdef _WIN32
    if (!DeleteFileW(target.c_str())) {
        const DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return true;
        }
        error_out = "DeleteFileW failed (Win32 error " + std::to_string(err) + ")";
        return false;
    }
    out_was_removed = true;
    return true;
#else
    out_was_removed = std::filesystem::remove(target, ec);
    if (ec) {
        error_out = "Failed to remove file: " + ec.message();
        return false;
    }
    return true;
#endif
}

bool WriteHashedHighScoreApng(
    const std::filesystem::path& table_dir,
    const void* data,
    size_t size,
    std::filesystem::path& out_path,
    bool& out_was_unchanged,
    std::string& error_out)
{
    // Stable filename `(HighScores) <TableFolderName>.apng`:
    // Phase 1 proved VPX 10.9's table-catalog.cache throws a ShowMessage error if a previously cached
    // filename disappears between sessions, and Windows FFmpeg locks open files while playing.
    // A single stable atomic path avoids both issues cleanly.
    error_out.clear();
    out_was_unchanged = false;
    out_path = GetHighScoreApngPath(table_dir);

    return WriteFileAtomic(out_path, data, size, error_out);
}

} // namespace hsc
