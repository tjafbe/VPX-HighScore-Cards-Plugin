#pragma once

#include "hsc/central_paths.h"
#include "hsc/memmap_loader.h"
#include "hsc/state_cache.h"
#include "hsc/types.h"

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace hsc {

enum class TableGenOutcome {
    Generated,
    SkippedUnchanged,
    SkippedExists,
    SkippedDisabled,
    RemovedDisabled,
    SkippedSpike,
    SkippedUnmapped,
    SkippedNoSource,
    SkippedCentralNvram,
    SkippedFlatFolder,
    Error
};

std::string TableGenOutcomeToString(TableGenOutcome outcome);

struct TableGenOptions {
    std::string preferred_rom;
    std::string preferred_vpreg_section;
    std::vector<std::filesystem::path> central_nvram_dirs;
    std::filesystem::path central_vpreg_path;
    bool enable_for_table = true;
    bool remove_if_disabled = true;
    bool force = false;
    bool missing_only = false;
    bool save_cache = true;
};

struct TableGenResult {
    TableGenOutcome outcome = TableGenOutcome::Error;
    ExtractionStatus extraction_status = ExtractionStatus::Error;
    std::filesystem::path source_file;
    std::filesystem::path output_path;
    std::string rom_name;
    std::string vpreg_section;
    bool is_central_source = false;
    std::string state_hash;
    size_t bytes_written = 0;
    size_t score_count = 0;
    size_t mode_count = 0;
    long long extract_ms = 0;
    long long render_ms = 0;
    long long write_ms = 0;
    long long total_ms = 0;
    std::string detail;
};

// Hash-gated single-table generation pipeline shared between the VPX plugin and CLI.
// When `!opts.force` and `cache->IsUpToDate(table_dir, state_hash)` is true, skips
// rendering and disk writes in <1 ms.
TableGenResult GenerateTableCard(
    const std::filesystem::path& table_dir,
    const MemmapLoader& loader,
    const std::filesystem::path& assets_dir,
    const RenderSettings& render_cfg,
    StateCache* cache,
    const TableGenOptions& opts = {});

enum class BatchMode {
    MissingOnly,
    RegenerateAll
};

struct BatchProgress {
    size_t completed = 0;
    size_t total = 0;
    std::string current_table;
    size_t generated = 0;
    size_t skipped = 0;
    size_t errors = 0;
};

struct BatchSummary {
    size_t total = 0;
    size_t generated = 0;
    size_t skipped_unchanged = 0;
    size_t skipped_exists = 0;
    size_t skipped_disabled = 0;
    size_t skipped_unsupported = 0;
    size_t skipped_central_nvram = 0;
    size_t skipped_flat_folders = 0;
    size_t errors = 0;
    bool cancelled = false;
    long long elapsed_ms = 0;
};

// Returns true when `dir` directly contains more than one .vpx/.vpz file (flat multi-table folder).
bool IsFlatMultiTableFolder(const std::filesystem::path& dir);

// Recursively discovers unique, sorted self-contained table directories across one or more
// Frontend.TableFolders roots, skipping VPX asset subdirectories and flat multi-table folders.
std::vector<std::filesystem::path> EnumerateTableFolders(
    const std::vector<std::filesystem::path>& table_roots,
    size_t* out_skipped_flat_folders = nullptr);

// Runs a cancellable library batch job (`MissingOnly` or `RegenerateAll`), honoring
// per-table `EnableForTable = 0` INI overrides, reusing cached ROM/VPReg mappings for
// previously played central-NVRAM tables (Option 1A), and persisting `state_cache.json`.
BatchSummary RunLibraryBatch(
    const std::vector<std::filesystem::path>& table_roots,
    const MemmapLoader& loader,
    const std::filesystem::path& assets_dir,
    const RenderSettings& render_cfg,
    StateCache* cache,
    BatchMode mode,
    const std::atomic<bool>& cancel_flag,
    const std::function<void(const BatchProgress&)>& progress_cb = {},
    const CentralScorePaths* central_paths = nullptr);

} // namespace hsc
