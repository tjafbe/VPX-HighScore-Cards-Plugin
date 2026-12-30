#include "hsc/apng_encoder.h"
#include "hsc/atomic_io.h"
#include "hsc/batch_generator.h"
#include "hsc/card_renderer.h"
#include "hsc/central_paths.h"
#include "hsc/content_hash.h"
#include "hsc/memmap_loader.h"
#include "hsc/nvram_extractor.h"
#include "hsc/path_utf8.h"
#include "hsc/score_extractor.h"
#include "hsc/state_cache.h"
#include "hsc/theme_yaml_sync.h"
#include "hsc/vpreg_extractor.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

std::filesystem::path FindDefaultStateCachePath() {
    if (const char* appdata = std::getenv("APPDATA"); appdata && *appdata) {
        return std::filesystem::path(appdata) / "VPinballX" / "10.9" / "plugins" / "HighScoreCards" / "state_cache.json";
    }
    return {};
}

void PrintUsage() {
    std::cout
        << "VPX HighScore Cards CLI (v" << HSC_VERSION_STRING << ")\n"
        << "Usage:\n"
        << "  highscorecards-cli --library <TablesDir> --dry-run [--central-nvram <dir>] [--central-vpreg <file>] [--memmaps <dir>] [--assets <dir>]\n"
        << "  highscorecards-cli --library <TablesDir> [--style hud|dmd] [--opacity 65] [--highlight ACE] [--missing-only] [--force] [--central-nvram <dir>] [--central-vpreg <file>] [--cache <state_cache.json>] [--memmaps <dir>] [--assets <dir>]\n"
        << "  highscorecards-cli --table <TableDir> [--out <file.apng>] [--style hud|dmd] [--opacity 65] [--highlight ACE] [--rom <rom>] [--vpreg-section <sec>] [--central-nvram <dir>] [--central-vpreg <file>] [--force] [--cache <state_cache.json>] [--dump-frames <dir>]\n"
        << "  highscorecards-cli --fixture <FileOrDir> --out <file.apng> [--style hud|dmd] [--opacity 65] [--highlight ACE] [--dump-frames <dir>]\n"
        << "  highscorecards-cli --smoke-out <file.apng> [--style hud|dmd] [--opacity 65] [--highlight ACE] [--two-page] [--dump-frames <dir>]\n";
}

bool DumpDebugFrames(
    const std::filesystem::path& dump_dir,
    const std::vector<hsc::DebugFrameSnapshot>& snapshots,
    std::string& error_out)
{
    std::error_code ec;
    std::filesystem::create_directories(dump_dir, ec);
    for (const auto& snap : snapshots) {
        std::vector<uint8_t> png;
        if (!hsc::EncodeStaticPng(snap.width, snap.height, snap.rgba, png, error_out)) {
            return false;
        }
        const auto dst = dump_dir / (snap.name + ".png");
        if (!hsc::WriteFileAtomic(dst, png.data(), png.size(), error_out)) {
            return false;
        }
        std::cout << "  Dumped frame: " << hsc::PathToUtf8(dst) << " (" << png.size() << " bytes)\n";
    }
    return true;
}

void PrintExtractedSummary(const hsc::HighScoreData& data) {
    std::cout << "Table: " << data.table_name
              << " | Source: " << (data.source_type == hsc::ScoreSourceType::PinMAME ? "PinMAME" : "VPReg")
              << (data.rom_name.empty() ? "" : (" (" + data.rom_name + ")"))
              << " | HighScores: " << data.high_scores.size()
              << " | ModeChamps: " << data.mode_champions.size()
              << " | HSTD-Only: " << (data.is_hstd_only ? "yes" : "no") << "\n";
    for (const auto& s : data.high_scores) {
        std::cout << "  [" << (s.short_label.empty() ? s.label : s.short_label) << "] "
                  << (s.initials.empty() ? "---" : s.initials) << "  " << s.score_formatted << "\n";
    }
    for (const auto& m : data.mode_champions) {
        std::cout << "  [MODE] " << (m.short_label.empty() ? m.label : m.short_label)
                  << " | " << (m.initials.empty() ? "---" : m.initials)
                  << " | " << m.value_formatted << "\n";
    }
}

int RunLibraryMode(
    const std::filesystem::path& library_dir,
    const hsc::MemmapLoader& loader,
    const std::filesystem::path& assets_dir,
    const hsc::RenderSettings& render_cfg,
    hsc::StateCache* cache,
    const hsc::CentralScorePaths& central_paths,
    bool dry_run,
    bool force,
    bool missing_only)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(library_dir, ec)) {
        std::cerr << "Library directory not found: " << hsc::PathToUtf8(library_dir) << "\n";
        return 1;
    }

    size_t skipped_flat = 0;
    const auto table_dirs = hsc::EnumerateTableFolders({ library_dir }, &skipped_flat);
    const auto t0 = std::chrono::steady_clock::now();

    int count_ok = 0;
    int count_pinmame = 0;
    int count_vpreg = 0;
    int count_modes = 0;
    int count_hstd = 0;
    int count_spike = 0;
    int count_unmapped = 0;
    int count_no_source = 0;
    int count_central_nvram = 0;
    int count_disabled = 0;
    int count_error = 0;
    int count_written = 0;
    int count_unchanged = 0;

    std::cout << "=== HighScoreCards Library "
              << (dry_run ? "DRY-RUN AUDIT" : (missing_only ? "MISSING-ONLY GENERATE" : "BATCH GENERATE"))
              << " (" << table_dirs.size() << " folders) ===\n";

    size_t since_save = 0;
    for (const auto& tdir : table_dirs) {
        const std::string tname = hsc::PathToUtf8(tdir.filename());

        std::string cached_rom;
        std::string cached_vpreg_sec;
        if (cache) {
            hsc::StateCacheEntry ce;
            if (cache->Lookup(tdir, ce)) {
                cached_rom = ce.rom_name;
                cached_vpreg_sec = ce.vpreg_section;
            }
        }

        if (dry_run) {
            hsc::ExtractionContext ext_ctx;
            ext_ctx.preferred_rom = cached_rom;
            ext_ctx.preferred_vpreg_section = cached_vpreg_sec;
            ext_ctx.central_nvram_dirs = central_paths.nvram_dirs;
            ext_ctx.central_vpreg_path = central_paths.vpreg_path;

            const hsc::ExtractionResult res = hsc::ExtractTableHighScores(tdir, loader, ext_ctx);
            if (!res.Ok()) {
                switch (res.status) {
                    case hsc::ExtractionStatus::SkippedSpike:        ++count_spike; break;
                    case hsc::ExtractionStatus::SkippedUnmapped:     ++count_unmapped; break;
                    case hsc::ExtractionStatus::SkippedNoSource:     ++count_no_source; break;
                    case hsc::ExtractionStatus::SkippedCentralNvram: ++count_central_nvram; break;
                    default:                                         ++count_error; break;
                }
                std::cout << "[" << std::left << std::setw(18) << hsc::ExtractionStatusToString(res.status) << "] "
                          << tname << " -- " << res.detail << "\n";
                continue;
            }

            ++count_ok;
            if (res.data.source_type == hsc::ScoreSourceType::PinMAME) ++count_pinmame;
            else if (res.data.source_type == hsc::ScoreSourceType::VPReg) ++count_vpreg;
            if (!res.data.mode_champions.empty()) ++count_modes;
            if (res.data.is_hstd_only) ++count_hstd;

            std::string top_preview;
            if (!res.data.high_scores.empty()) {
                const auto& top = res.data.high_scores[0];
                top_preview = (top.initials.empty() ? "" : (top.initials + " ")) + top.score_formatted;
            }
            std::cout << "[" << std::left << std::setw(18) << "OK" << "] "
                      << tname
                      << " | src=" << (res.data.source_type == hsc::ScoreSourceType::PinMAME ? ("PinMAME:" + res.data.rom_name) : "VPReg")
                      << " | hs=" << res.data.high_scores.size()
                      << " mc=" << res.data.mode_champions.size()
                      << (res.data.is_hstd_only ? " [HSTD]" : "")
                      << " | top=\"" << top_preview << "\""
                      << " (" << res.detail << ")\n";
            continue;
        }

        hsc::TableGenOptions opts;
        opts.preferred_rom = cached_rom;
        opts.preferred_vpreg_section = cached_vpreg_sec;
        opts.central_nvram_dirs = central_paths.nvram_dirs;
        opts.central_vpreg_path = central_paths.vpreg_path;
        opts.enable_for_table = hsc::ReadTableEnableForTableOverride(tdir);
        opts.remove_if_disabled = false;
        opts.force = force;
        opts.missing_only = missing_only;
        opts.save_cache = false;

        const auto res = hsc::GenerateTableCard(tdir, loader, assets_dir, render_cfg, cache, opts);
        switch (res.outcome) {
            case hsc::TableGenOutcome::Generated:
                ++count_ok;
                ++count_written;
                ++since_save;
                std::cout << "[" << std::left << std::setw(18) << "GENERATED" << "] "
                          << tname << " (" << res.bytes_written << " bytes, " << res.total_ms << " ms)\n";
                break;
            case hsc::TableGenOutcome::SkippedUnchanged:
                ++count_ok;
                ++count_unchanged;
                std::cout << "[" << std::left << std::setw(18) << "SKIP_UNCHANGED" << "] "
                          << tname << " (" << res.total_ms << " ms)\n";
                break;
            case hsc::TableGenOutcome::SkippedExists:
                ++count_unchanged;
                std::cout << "[" << std::left << std::setw(18) << "SKIP_EXISTS" << "] " << tname << "\n";
                break;
            case hsc::TableGenOutcome::SkippedDisabled:
            case hsc::TableGenOutcome::RemovedDisabled:
                ++count_disabled;
                std::cout << "[" << std::left << std::setw(18) << "SKIP_DISABLED" << "] " << tname << "\n";
                break;
            case hsc::TableGenOutcome::SkippedSpike:
                ++count_spike;
                std::cout << "[" << std::left << std::setw(18) << "SKIP_SPIKE" << "] " << tname << " -- " << res.detail << "\n";
                break;
            case hsc::TableGenOutcome::SkippedUnmapped:
                ++count_unmapped;
                std::cout << "[" << std::left << std::setw(18) << "SKIP_UNMAPPED" << "] " << tname << " -- " << res.detail << "\n";
                break;
            case hsc::TableGenOutcome::SkippedNoSource:
                ++count_no_source;
                std::cout << "[" << std::left << std::setw(18) << "SKIP_NO_SOURCE" << "] " << tname << " -- " << res.detail << "\n";
                break;
            case hsc::TableGenOutcome::SkippedCentralNvram:
                ++count_central_nvram;
                std::cout << "[" << std::left << std::setw(18) << "SKIP_CENTRAL_NVRAM" << "] " << tname << " -- " << res.detail << "\n";
                break;
            case hsc::TableGenOutcome::SkippedFlatFolder:
                ++skipped_flat;
                std::cout << "[" << std::left << std::setw(18) << "SKIP_FLAT_FOLDER" << "] " << tname << " -- " << res.detail << "\n";
                break;
            case hsc::TableGenOutcome::Error:
                ++count_error;
                std::cerr << "[" << std::left << std::setw(18) << "ERROR" << "] " << tname << " -- " << res.detail << "\n";
                break;
        }

        if (cache && since_save >= 10) {
            std::string save_err;
            cache->SaveIfDirty(save_err);
            since_save = 0;
        }
    }

    if (cache) {
        std::string save_err;
        cache->SaveIfDirty(save_err);
    }

    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();

    std::cout << "\n=== Summary (" << elapsed_ms << " ms) ===\n"
              << "  Total folders:   " << table_dirs.size() << "\n";
    if (dry_run) {
        std::cout << "  Extracted OK:    " << count_ok
                  << " (PinMAME=" << count_pinmame << ", VPReg=" << count_vpreg
                  << ", 2-Page ModeChamps=" << count_modes << ", HSTD-Only=" << count_hstd << ")\n";
    } else {
        std::cout << "  Written:         " << count_written << " | Unchanged/Skipped: " << count_unchanged
                  << " | Disabled: " << count_disabled << "\n";
    }
    std::cout << "  Skipped Spike:   " << count_spike << "\n"
              << "  Skipped Unmapped:" << count_unmapped << "\n"
              << "  Skipped NoSource:" << count_no_source << "\n"
              << "  Skipped Central: " << count_central_nvram
              << (count_central_nvram > 0 ? " (play table once in VPX to identify ROM)" : "") << "\n"
              << "  Skipped FlatDirs:" << skipped_flat << "\n"
              << "  Errors:          " << count_error << "\n";
    return (count_error == 0) ? 0 : 2;
}

} // namespace

int main(int argc, char* argv[]) {
    std::filesystem::path library_dir;
    std::filesystem::path table_dir;
    std::filesystem::path fixture_path;
    std::filesystem::path fixture_nv;
    std::filesystem::path fixture_vpreg;
    std::filesystem::path smoke_out;
    std::filesystem::path memmaps_dir;
    std::filesystem::path assets_dir;
    std::filesystem::path out_path;
    std::filesystem::path dump_frames_dir;
    std::filesystem::path cache_path;
    hsc::CentralScorePaths central_paths;
    std::string preferred_rom;
    std::string preferred_vpreg_section;
    bool dry_run = false;
    bool force = false;
    bool missing_only = false;
    bool no_cache = false;
    hsc::RenderSettings render_cfg;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto next = [&](std::string& dst) -> bool {
            if (i + 1 >= argc) return false;
            dst = argv[++i];
            return true;
        };

        std::string val;
        if (arg == "--library" && next(val)) library_dir = val;
        else if (arg == "--dry-run") dry_run = true;
        else if (arg == "--force") force = true;
        else if (arg == "--missing-only") missing_only = true;
        else if (arg == "--no-cache") no_cache = true;
        else if (arg == "--cache" && next(val)) cache_path = hsc::PathFromUtf8OrNative(val);
        else if (arg == "--central-nvram" && next(val)) central_paths.nvram_dirs.push_back(hsc::PathFromUtf8OrNative(val));
        else if (arg == "--central-vpreg" && next(val)) central_paths.vpreg_path = hsc::PathFromUtf8OrNative(val);
        else if (arg == "--vpreg-section" && next(val)) preferred_vpreg_section = val;
        else if (arg == "--rom" && next(val)) preferred_rom = val;
        else if (arg == "--table" && next(val)) table_dir = hsc::PathFromUtf8OrNative(val);
        else if (arg == "--fixture" && next(val)) fixture_path = val;
        else if (arg == "--fixture-nv" && next(val)) fixture_nv = val;
        else if (arg == "--fixture-vpreg" && next(val)) fixture_vpreg = val;
        else if (arg == "--smoke-out" && next(val)) smoke_out = val;
        else if (arg == "--memmaps" && next(val)) memmaps_dir = val;
        else if (arg == "--assets" && next(val)) assets_dir = val;
        else if (arg == "--out" && next(val)) out_path = val;
        else if (arg == "--dump-frames" && next(val)) dump_frames_dir = val;
        else if (arg == "--style" && next(val)) {
            const std::string st = ToLowerAscii(val);
            if (st == "dmd" || st == "translucentdmd") {
                render_cfg.style = hsc::CardStyle::TranslucentDMD;
            } else if (st == "hud" || st == "floatinghud") {
                render_cfg.style = hsc::CardStyle::FloatingHUD;
            } else {
                std::cerr << "Invalid --style value '" << val << "' (expected hud or dmd)\n";
                return 1;
            }
        } else if (arg == "--opacity" && next(val)) {
            render_cfg.background_opacity = std::clamp(std::stoi(val), 0, 100);
        } else if (arg == "--highlight" && next(val)) {
            render_cfg.highlight_initials = val;
        } else if (arg == "--banner" && next(val)) {
            render_cfg.smoke_banner = val;
        } else if (arg == "--two-page") {
            render_cfg.force_two_page_smoke = true;
        } else if (arg == "-h" || arg == "--help") {
            PrintUsage();
            return 0;
        } else {
            std::cerr << "Unknown or incomplete argument: " << arg << "\n";
            PrintUsage();
            return 1;
        }
    }

    if (memmaps_dir.empty()) {
        memmaps_dir = hsc::FindDefaultMemmapsDir();
    }
    assets_dir = hsc::FindDefaultAssetsDir(assets_dir);

    const bool needs_memmaps = !library_dir.empty() || !table_dir.empty() || !fixture_nv.empty() || !fixture_path.empty();
    hsc::MemmapLoader loader;
    std::string err;
    if (needs_memmaps) {
        if (!loader.Initialize(memmaps_dir, assets_dir, err)) {
            std::cerr << "Warning: MemmapLoader init note: " << err << "\n";
        }
    }

    hsc::StateCache state_cache;
    hsc::StateCache* cache_ptr = nullptr;
    if (!no_cache && !dry_run && (!library_dir.empty() || (!table_dir.empty() && out_path.empty() && dump_frames_dir.empty()))) {
        if (cache_path.empty()) {
            cache_path = FindDefaultStateCachePath();
        }
        if (!cache_path.empty()) {
            std::string cerr_msg;
            if (!state_cache.Load(cache_path, cerr_msg)) {
                std::cerr << "Warning: StateCache load note: " << cerr_msg << "\n";
            }
            cache_ptr = &state_cache;
        }
    }

    // 1. Library audit / batch mode
    if (!library_dir.empty()) {
        return RunLibraryMode(library_dir, loader, assets_dir, render_cfg, cache_ptr, central_paths, dry_run, force, missing_only);
    }

    // 2. Hash-gated table generation mode (when writing directly to table's medias folder)
    if (!table_dir.empty() && out_path.empty() && dump_frames_dir.empty() && !dry_run) {
        hsc::TableGenOptions opts;
        opts.preferred_rom = preferred_rom;
        opts.preferred_vpreg_section = preferred_vpreg_section;
        opts.central_nvram_dirs = central_paths.nvram_dirs;
        opts.central_vpreg_path = central_paths.vpreg_path;
        opts.enable_for_table = hsc::ReadTableEnableForTableOverride(table_dir);
        opts.remove_if_disabled = true;
        opts.force = force;
        opts.missing_only = missing_only;
        opts.save_cache = true;

        const auto res = hsc::GenerateTableCard(table_dir, loader, assets_dir, render_cfg, cache_ptr, opts);
        std::cout << "[" << hsc::TableGenOutcomeToString(res.outcome) << "] "
                  << hsc::PathToUtf8(table_dir.filename())
                  << " | timingMs(extract=" << res.extract_ms
                  << ",render=" << res.render_ms
                  << ",write=" << res.write_ms
                  << ",total=" << res.total_ms << ")";
        if (!res.state_hash.empty()) {
            std::cout << " | hash=" << res.state_hash.substr(0, 12);
        }
        if (res.bytes_written > 0) {
            std::cout << " | bytes=" << res.bytes_written;
        }
        if (!res.detail.empty()) {
            std::cout << " | " << res.detail;
        }
        std::cout << "\n";
        return (res.outcome == hsc::TableGenOutcome::Error) ? 3 : 0;
    }

    // 3. Single-target inspection / custom output / fixture / smoke modes
    hsc::HighScoreData data;

    if (!smoke_out.empty()) {
        data = hsc::MakeSyntheticSmokeData("Phase 3 Preview");
        out_path = smoke_out;
    } else if (!fixture_path.empty()) {
        std::error_code ec;
        if (std::filesystem::is_directory(fixture_path, ec)) {
            const auto res = hsc::ExtractTableHighScores(fixture_path, loader, preferred_rom);
            if (!res.Ok()) {
                std::cerr << "Fixture directory extraction failed ["
                          << hsc::ExtractionStatusToString(res.status) << "]: " << res.detail << "\n";
                return 2;
            }
            data = res.data;
            std::cout << "Extracted from: " << hsc::PathToUtf8(res.source_file) << " (" << res.detail << ")\n";
        } else {
            const std::string ext = ToLowerAscii(hsc::PathToUtf8(fixture_path.extension()));
            if (ext == ".nv") {
                const auto st = hsc::ExtractPinMameNv(fixture_path, loader, hsc::PathToUtf8(fixture_path.stem()), data, err);
                if (st != hsc::ExtractionStatus::Ok) {
                    std::cerr << "NVRAM extraction failed [" << hsc::ExtractionStatusToString(st) << "]: " << err << "\n";
                    return 2;
                }
            } else {
                const auto st = hsc::ExtractVPRegIni(fixture_path, hsc::PathToUtf8(fixture_path.stem()), data, err);
                if (st != hsc::ExtractionStatus::Ok) {
                    std::cerr << "VPReg extraction failed [" << hsc::ExtractionStatusToString(st) << "]: " << err << "\n";
                    return 2;
                }
            }
        }
    } else if (!fixture_nv.empty()) {
        const auto st = hsc::ExtractPinMameNv(fixture_nv, loader, hsc::PathToUtf8(fixture_nv.stem()), data, err);
        if (st != hsc::ExtractionStatus::Ok) {
            std::cerr << "NVRAM extraction failed [" << hsc::ExtractionStatusToString(st) << "]: " << err << "\n";
            return 2;
        }
    } else if (!fixture_vpreg.empty()) {
        const auto st = hsc::ExtractVPRegIni(fixture_vpreg, hsc::PathToUtf8(fixture_vpreg.stem()), data, err);
        if (st != hsc::ExtractionStatus::Ok) {
            std::cerr << "VPReg extraction failed [" << hsc::ExtractionStatusToString(st) << "]: " << err << "\n";
            return 2;
        }
    } else if (!table_dir.empty()) {
        hsc::ExtractionContext ext_ctx;
        ext_ctx.preferred_rom = preferred_rom;
        ext_ctx.preferred_vpreg_section = preferred_vpreg_section;
        ext_ctx.central_nvram_dirs = central_paths.nvram_dirs;
        ext_ctx.central_vpreg_path = central_paths.vpreg_path;
        const auto res = hsc::ExtractTableHighScores(table_dir, loader, ext_ctx);
        if (!res.Ok()) {
            std::cerr << "Table extraction skipped/failed ["
                      << hsc::ExtractionStatusToString(res.status) << "]: " << res.detail << "\n";
            return 2;
        }
        data = res.data;
        std::cout << "Extracted from: " << hsc::PathToUtf8(res.source_file) << " (" << res.detail << ")\n";
    } else {
        PrintUsage();
        return 1;
    }

    PrintExtractedSummary(data);
    const std::string state_hash = hsc::ComputeRenderStateHash(data, render_cfg);
    std::cout << "StateHash: " << state_hash << "\n";

    if (dry_run) {
        std::cout << "[Dry-run] Skipping render & disk writes.\n";
        return 0;
    }

    std::vector<hsc::DebugFrameSnapshot> dbg_snaps;
    std::vector<uint8_t> apng_bytes;
    const auto t_ren0 = std::chrono::steady_clock::now();
    if (!hsc::RenderHighScoreCardApng(
            data,
            render_cfg,
            assets_dir,
            apng_bytes,
            err,
            dump_frames_dir.empty() ? nullptr : &dbg_snaps)) {
        std::cerr << "Render failed: " << err << "\n";
        return 3;
    }
    const auto ren_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t_ren0).count();
    std::cout << "Rendered APNG in " << ren_ms << " ms (" << apng_bytes.size() << " bytes)\n";

    if (!dump_frames_dir.empty()) {
        if (!DumpDebugFrames(dump_frames_dir, dbg_snaps, err)) {
            std::cerr << "Failed to dump debug frames: " << err << "\n";
            return 4;
        }
    }

    if (!table_dir.empty() && out_path.empty()) {
        std::filesystem::path written;
        bool unchanged = false;
        if (!hsc::WriteHashedHighScoreApng(table_dir, apng_bytes.data(), apng_bytes.size(), written, unchanged, err)) {
            std::cerr << "Write failed: " << err << "\n";
            return 4;
        }
        std::cout << "Wrote " << apng_bytes.size() << " bytes atomically to " << hsc::PathToUtf8(written) << "\n";
        return 0;
    }

    if (out_path.empty()) {
        std::cerr << "No output path specified (use --out <file.apng> or --table <TableDir>)\n";
        return 1;
    }

    if (!hsc::WriteFileAtomic(out_path, apng_bytes.data(), apng_bytes.size(), err)) {
        std::cerr << "Write failed: " << err << "\n";
        return 4;
    }

    std::cout << "Wrote " << apng_bytes.size() << " bytes atomically to " << hsc::PathToUtf8(out_path) << "\n";
    return 0;
}
