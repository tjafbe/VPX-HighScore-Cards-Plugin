#include "hsc/batch_generator.h"
#include "hsc/atomic_io.h"
#include "hsc/card_renderer.h"
#include "hsc/content_hash.h"
#include "hsc/score_extractor.h"
#include "hsc/theme_yaml_sync.h"

#include <algorithm>
#include <chrono>
#include <set>

namespace hsc {

namespace {

using Clock = std::chrono::steady_clock;

std::string PathToUtf8(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

} // namespace

std::string TableGenOutcomeToString(TableGenOutcome outcome) {
    switch (outcome) {
        case TableGenOutcome::Generated:        return "GENERATED";
        case TableGenOutcome::SkippedUnchanged: return "SKIP_UNCHANGED";
        case TableGenOutcome::SkippedExists:    return "SKIP_EXISTS";
        case TableGenOutcome::SkippedDisabled:  return "SKIP_DISABLED";
        case TableGenOutcome::RemovedDisabled:  return "REMOVED_DISABLED";
        case TableGenOutcome::SkippedSpike:     return "SKIP_SPIKE";
        case TableGenOutcome::SkippedUnmapped:  return "SKIP_UNMAPPED";
        case TableGenOutcome::SkippedNoSource:  return "SKIP_NO_SOURCE";
        case TableGenOutcome::Error:            return "ERROR";
    }
    return "ERROR";
}

TableGenResult GenerateTableCard(
    const std::filesystem::path& table_dir,
    const MemmapLoader& loader,
    const std::filesystem::path& assets_dir,
    const RenderSettings& render_cfg,
    StateCache* cache,
    const TableGenOptions& opts)
{
    const auto t0 = Clock::now();
    TableGenResult out;
    out.output_path = GetHighScoreApngPath(table_dir);

    auto finish = [&](TableGenOutcome outcome, std::string detail) -> TableGenResult {
        out.outcome = outcome;
        out.detail = std::move(detail);
        out.total_ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
        return out;
    };

    // 1. Per-table disable check (and optional auto-removal of existing card)
    if (!opts.enable_for_table) {
        if (opts.remove_if_disabled) {
            bool removed = false;
            std::string rm_err;
            if (!RemoveHighScoreApng(table_dir, removed, rm_err)) {
                return finish(TableGenOutcome::Error, "Failed to remove disabled table card: " + rm_err);
            }
            if (cache) {
                cache->Remove(table_dir);
                if (opts.save_cache) {
                    std::string save_err;
                    cache->SaveIfDirty(save_err);
                }
            }
            if (removed) {
                return finish(TableGenOutcome::RemovedDisabled, "EnableForTable=0; removed existing HighScore card");
            }
        }
        return finish(TableGenOutcome::SkippedDisabled, "EnableForTable=0; skipped generation");
    }

    // 2. Missing-only fast skip (avoid even touching NVRAM when card already exists)
    if (opts.missing_only) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(out.output_path, ec) &&
            std::filesystem::file_size(out.output_path, ec) > 0 && !ec) {
            return finish(TableGenOutcome::SkippedExists, "Existing (HighScores) card present");
        }
    }

    // 3. Extract scores (read-only)
    const auto t_ext0 = Clock::now();
    const ExtractionResult res = ExtractTableHighScores(table_dir, loader, opts.preferred_rom);
    out.extract_ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t_ext0).count();
    out.extraction_status = res.status;
    out.source_file = res.source_file;
    out.rom_name = res.data.rom_name;
    out.score_count = res.data.high_scores.size();
    out.mode_count = res.data.mode_champions.size();

    if (!res.Ok()) {
        switch (res.status) {
            case ExtractionStatus::SkippedSpike:    return finish(TableGenOutcome::SkippedSpike, res.detail);
            case ExtractionStatus::SkippedUnmapped: return finish(TableGenOutcome::SkippedUnmapped, res.detail);
            case ExtractionStatus::SkippedNoSource: return finish(TableGenOutcome::SkippedNoSource, res.detail);
            default:                                return finish(TableGenOutcome::Error, res.detail);
        }
    }

    // 4. Canonical render state hash + <1 ms hash-gated skip
    out.state_hash = ComputeRenderStateHash(res.data, render_cfg);
    if (!opts.force && cache && cache->IsUpToDate(table_dir, out.state_hash)) {
        return finish(TableGenOutcome::SkippedUnchanged, "State hash matches cache and output APNG exists");
    }

    // 5. Render APNG natively
    const auto t_ren0 = Clock::now();
    std::vector<uint8_t> apng_bytes;
    std::string err;
    if (!RenderHighScoreCardApng(res.data, render_cfg, assets_dir, apng_bytes, err)) {
        return finish(TableGenOutcome::Error, "APNG render failed: " + err);
    }
    out.render_ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t_ren0).count();

    // 6. Atomic write
    const auto t_wr0 = Clock::now();
    std::filesystem::path written_path;
    bool unchanged_dummy = false;
    if (!WriteHashedHighScoreApng(table_dir, apng_bytes.data(), apng_bytes.size(), written_path, unchanged_dummy, err)) {
        return finish(TableGenOutcome::Error, "Atomic APNG write failed: " + err);
    }
    out.write_ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t_wr0).count();
    out.output_path = written_path;
    out.bytes_written = apng_bytes.size();

    // 7. Persist hash into StateCache
    if (cache) {
        StateCacheEntry entry;
        entry.hash = out.state_hash;
        entry.output_file = PathToUtf8(written_path.filename());
        entry.source_file = PathToUtf8(res.source_file.filename());
        entry.rom_name = res.data.rom_name;
        entry.style = static_cast<int>(render_cfg.style);
        entry.opacity = render_cfg.background_opacity;
        entry.updated_utc = StateCache::FormatCurrentUtcIso8601();
        cache->Upsert(table_dir, entry);
        if (opts.save_cache) {
            std::string save_err;
            cache->SaveIfDirty(save_err);
        }
    }

    return finish(TableGenOutcome::Generated, res.detail);
}

std::vector<std::filesystem::path> EnumerateTableFolders(
    const std::vector<std::filesystem::path>& table_roots)
{
    std::vector<std::filesystem::path> result;
    std::set<std::string> seen;

    for (const auto& root : table_roots) {
        std::error_code ec;
        if (root.empty() || !std::filesystem::is_directory(root, ec)) continue;
        for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
            if (!entry.is_directory(ec)) continue;
            const std::string key = StateCache::NormalizeTableKey(entry.path());
            if (seen.insert(key).second) {
                result.push_back(entry.path());
            }
        }
    }

    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return StateCache::NormalizeTableKey(a) < StateCache::NormalizeTableKey(b);
    });
    return result;
}

BatchSummary RunLibraryBatch(
    const std::vector<std::filesystem::path>& table_roots,
    const MemmapLoader& loader,
    const std::filesystem::path& assets_dir,
    const RenderSettings& render_cfg,
    StateCache* cache,
    BatchMode mode,
    const std::atomic<bool>& cancel_flag,
    const std::function<void(const BatchProgress&)>& progress_cb)
{
    const auto t0 = Clock::now();
    BatchSummary summary;
    const auto table_dirs = EnumerateTableFolders(table_roots);
    summary.total = table_dirs.size();

    BatchProgress prog;
    prog.total = summary.total;

    size_t since_last_save = 0;

    for (const auto& tdir : table_dirs) {
        if (cancel_flag.load()) {
            summary.cancelled = true;
            break;
        }

        prog.current_table = PathToUtf8(tdir.filename());
        if (progress_cb) {
            progress_cb(prog);
            if (cancel_flag.load()) {
                summary.cancelled = true;
                break;
            }
        }

        const bool enabled = ReadTableEnableForTableOverride(tdir);
        TableGenOptions opts;
        opts.enable_for_table = enabled;
        opts.remove_if_disabled = false; // Batch respects per-table disable without unexpectedly deleting files
        opts.missing_only = (mode == BatchMode::MissingOnly);
        opts.force = (mode == BatchMode::RegenerateAll);
        opts.save_cache = false;

        const TableGenResult res = GenerateTableCard(tdir, loader, assets_dir, render_cfg, cache, opts);

        switch (res.outcome) {
            case TableGenOutcome::Generated:
                ++summary.generated;
                ++prog.generated;
                ++since_last_save;
                break;
            case TableGenOutcome::SkippedUnchanged:
                ++summary.skipped_unchanged;
                ++prog.skipped;
                break;
            case TableGenOutcome::SkippedExists:
                ++summary.skipped_exists;
                ++prog.skipped;
                break;
            case TableGenOutcome::SkippedDisabled:
            case TableGenOutcome::RemovedDisabled:
                ++summary.skipped_disabled;
                ++prog.skipped;
                break;
            case TableGenOutcome::SkippedSpike:
            case TableGenOutcome::SkippedUnmapped:
            case TableGenOutcome::SkippedNoSource:
                ++summary.skipped_unsupported;
                ++prog.skipped;
                break;
            case TableGenOutcome::Error:
                ++summary.errors;
                ++prog.errors;
                break;
        }

        ++prog.completed;

        if (cache && since_last_save >= 10) {
            std::string save_err;
            cache->SaveIfDirty(save_err);
            since_last_save = 0;
        }
    }

    if (cache) {
        std::string save_err;
        cache->SaveIfDirty(save_err);
    }

    prog.current_table.clear();
    if (progress_cb) {
        progress_cb(prog);
    }

    summary.elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
    return summary;
}

} // namespace hsc
