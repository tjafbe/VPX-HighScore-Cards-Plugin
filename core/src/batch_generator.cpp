#include "hsc/batch_generator.h"
#include "hsc/atomic_io.h"
#include "hsc/card_renderer.h"
#include "hsc/content_hash.h"
#include "hsc/path_utf8.h"
#include "hsc/score_extractor.h"
#include "hsc/theme_yaml_sync.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <set>
#include <unordered_set>

namespace hsc {

namespace {

using Clock = std::chrono::steady_clock;

std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

bool IsTableFileExtension(const std::filesystem::path& p) {
    const std::string ext = ToLowerAscii(PathToUtf8(p.extension()));
    return ext == ".vpx" || ext == ".vpz";
}

bool IsVpxAssetFolderName(const std::string& lower_name) {
    // Matches VPX 10.9 TableCatalog::ScanFolder assetFolders list
    static const std::unordered_set<std::string> kAssetFolders = {
        "medias", "cache", "user", "autosave", "music",
        "altsound", "altcolor", "pinmame", "pupvideos",
        "serum", "vni", "scripts", "dmd"
    };
    return kAssetFolders.find(lower_name) != kAssetFolders.end();
}

} // namespace

bool IsFlatMultiTableFolder(const std::filesystem::path& dir) {
    std::error_code ec;
    if (dir.empty() || !std::filesystem::is_directory(dir, ec)) {
        return false;
    }
    size_t table_count = 0;
    const auto dir_opts = std::filesystem::directory_options::skip_permission_denied;
    for (std::filesystem::directory_iterator it(dir, dir_opts, ec), end; it != end; it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        std::error_code f_ec;
        if (it->is_regular_file(f_ec) && !f_ec && IsTableFileExtension(it->path())) {
            ++table_count;
            if (table_count > 1) {
                return true;
            }
        }
    }
    return false;
}

std::string TableGenOutcomeToString(TableGenOutcome outcome) {
    switch (outcome) {
        case TableGenOutcome::Generated:         return "GENERATED";
        case TableGenOutcome::SkippedUnchanged:  return "SKIP_UNCHANGED";
        case TableGenOutcome::SkippedExists:     return "SKIP_EXISTS";
        case TableGenOutcome::SkippedDisabled:   return "SKIP_DISABLED";
        case TableGenOutcome::RemovedDisabled:   return "REMOVED_DISABLED";
        case TableGenOutcome::SkippedSpike:      return "SKIP_SPIKE";
        case TableGenOutcome::SkippedUnmapped:   return "SKIP_UNMAPPED";
        case TableGenOutcome::SkippedNoSource:     return "SKIP_NO_SOURCE";
        case TableGenOutcome::SkippedCentralNvram: return "SKIP_CENTRAL_NVRAM";
        case TableGenOutcome::SkippedFlatFolder:   return "SKIP_FLAT_FOLDER";
        case TableGenOutcome::Error:               return "ERROR";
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

    // 0. Flat multi-table folder guard (multiple .vpx files sharing one directory):
    // Prevent colliding Tables\medias\(HighScores) Tables.apng writes and VPX 10.9
    // TableCatalog::SelectMediaSet matchRank=0 bleed-through onto sibling tables.
    if (IsFlatMultiTableFolder(table_dir)) {
        return finish(
            TableGenOutcome::SkippedFlatFolder,
            "Flat multi-table folder (>1 .vpx file in directory); store each table in its own folder");
    }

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
    ExtractionContext ext_ctx;
    ext_ctx.preferred_rom = opts.preferred_rom;
    ext_ctx.preferred_vpreg_section = opts.preferred_vpreg_section;
    ext_ctx.central_nvram_dirs = opts.central_nvram_dirs;
    ext_ctx.central_vpreg_path = opts.central_vpreg_path;

    const ExtractionResult res = ExtractTableHighScores(table_dir, loader, ext_ctx);
    out.extract_ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t_ext0).count();
    out.extraction_status = res.status;
    out.source_file = res.source_file;
    out.rom_name = res.data.rom_name;
    out.vpreg_section = res.data.vpreg_section;
    out.is_central_source = res.data.is_central_source;
    out.score_count = res.data.high_scores.size();
    out.mode_count = res.data.mode_champions.size();

    if (!res.Ok()) {
        switch (res.status) {
            case ExtractionStatus::SkippedSpike:        return finish(TableGenOutcome::SkippedSpike, res.detail);
            case ExtractionStatus::SkippedUnmapped:     return finish(TableGenOutcome::SkippedUnmapped, res.detail);
            case ExtractionStatus::SkippedNoSource:     return finish(TableGenOutcome::SkippedNoSource, res.detail);
            case ExtractionStatus::SkippedCentralNvram: return finish(TableGenOutcome::SkippedCentralNvram, res.detail);
            default:                                    return finish(TableGenOutcome::Error, res.detail);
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
        entry.vpreg_section = res.data.vpreg_section;
        entry.is_central_source = res.data.is_central_source;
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
    const std::vector<std::filesystem::path>& table_roots,
    size_t* out_skipped_flat_folders)
{
    if (out_skipped_flat_folders) *out_skipped_flat_folders = 0;

    std::vector<std::filesystem::path> result;
    std::set<std::string> seen_results;
    std::set<std::string> visited_dirs;

    const auto dir_opts = std::filesystem::directory_options::skip_permission_denied;

    for (const auto& root : table_roots) {
        std::error_code ec;
        if (root.empty() || !std::filesystem::is_directory(root, ec)) continue;

        const std::string root_key = StateCache::NormalizeTableKey(root);
        std::vector<std::filesystem::path> worklist;
        worklist.push_back(root);

        while (!worklist.empty()) {
            const std::filesystem::path dir = std::move(worklist.back());
            worklist.pop_back();

            const std::string dir_key = StateCache::NormalizeTableKey(dir);
            if (!visited_dirs.insert(dir_key).second) continue;

            size_t table_file_count = 0;
            bool has_manifest = false;
            std::vector<std::filesystem::path> child_dirs;

            std::error_code it_ec;
            for (std::filesystem::directory_iterator it(dir, dir_opts, it_ec), end; it != end; it.increment(it_ec)) {
                if (it_ec) {
                    it_ec.clear();
                    continue;
                }
                const auto& entry_path = it->path();
                std::error_code type_ec;
                if (it->is_directory(type_ec) && !type_ec) {
                    const std::string name = PathToUtf8(entry_path.filename());
                    if (name.empty() || name[0] == '.') continue;
                    const std::string lname = ToLowerAscii(name);
                    if (IsVpxAssetFolderName(lname)) continue;
                    child_dirs.push_back(entry_path);
                } else if (it->is_regular_file(type_ec) && !type_ec) {
                    if (IsTableFileExtension(entry_path)) {
                        ++table_file_count;
                    } else if (ToLowerAscii(PathToUtf8(entry_path.filename())) == "manifest.json") {
                        has_manifest = true;
                    }
                }
            }

            if (table_file_count == 1 || has_manifest) {
                // Self-contained single-table folder (or VPX folder pack).
                if (seen_results.insert(dir_key).second) {
                    result.push_back(dir);
                }
                continue;
            }

            if (table_file_count > 1) {
                // Flat multi-table folder: skip the folder itself, but still scan non-asset
                // subdirectories in case self-contained table folders live alongside loose .vpx files.
                if (out_skipped_flat_folders) {
                    ++(*out_skipped_flat_folders);
                }
                for (auto& sub : child_dirs) {
                    worklist.push_back(std::move(sub));
                }
                continue;
            }

            // No .vpx files directly inside `dir`:
            // - If it has non-asset child directories, treat it as a category/root container and recurse.
            // - Otherwise (leaf directory != root), include it if it directly contains score sources
            //   (preserves compatibility with minimal test fixture folders without a .vpx file).
            if (!child_dirs.empty()) {
                for (auto& sub : child_dirs) {
                    worklist.push_back(std::move(sub));
                }
            } else if (dir_key != root_key) {
                std::error_code s_ec;
                const bool has_local_scores =
                    std::filesystem::is_directory(dir / "pinmame" / "nvram", s_ec) ||
                    std::filesystem::is_regular_file(dir / "user" / "VPReg.ini", s_ec);
                if (has_local_scores && seen_results.insert(dir_key).second) {
                    result.push_back(dir);
                }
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
    const std::function<void(const BatchProgress&)>& progress_cb,
    const CentralScorePaths* central_paths)
{
    const auto t0 = Clock::now();
    BatchSummary summary;
    size_t skipped_flat = 0;
    const auto table_dirs = EnumerateTableFolders(table_roots, &skipped_flat);
    summary.total = table_dirs.size();
    summary.skipped_flat_folders = skipped_flat;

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

        // Option 1A: Reuse previously learned ROM / VPReg section from state_cache.json
        // so previously-played central-NVRAM tables rebuild cleanly on Batch Regenerate All.
        if (cache) {
            StateCacheEntry cached;
            if (cache->Lookup(tdir, cached)) {
                opts.preferred_rom = cached.rom_name;
                opts.preferred_vpreg_section = cached.vpreg_section;
            }
        }
        if (central_paths) {
            opts.central_nvram_dirs = central_paths->nvram_dirs;
            opts.central_vpreg_path = central_paths->vpreg_path;
        }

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
            case TableGenOutcome::SkippedCentralNvram:
                ++summary.skipped_central_nvram;
                ++prog.skipped;
                break;
            case TableGenOutcome::SkippedFlatFolder:
                ++summary.skipped_flat_folders;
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
