#include "plugins/MsgPlugin.h"
#include "plugins/VPXPlugin.h"
#include "plugins/LoggingPlugin.h"
#include "plugins/PagedUIPlugin.h"
#include "plugins/ControllerPlugin.h"
#include "plugins/PluginStrings.h"

#include "paged_ui_sheet.h"

#include "hsc/atomic_io.h"
#include "hsc/batch_generator.h"
#include "hsc/card_renderer.h"
#include "hsc/central_paths.h"
#include "hsc/content_hash.h"
#include "hsc/logger.h"
#include "hsc/memmap_loader.h"
#include "hsc/nvram_extractor.h"
#include "hsc/score_extractor.h"
#include "hsc/spike_nvram_extractor.h"
#include "hsc/state_cache.h"
#include "hsc/theme_yaml_sync.h"
#include "hsc/vpreg_extractor.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace HighScoreCards {

using Clock = std::chrono::steady_clock;

const MsgPluginAPI* g_msgApi = nullptr;
VPXPluginAPI* g_vpxApi = nullptr;
LoggingPluginAPI* g_loggingApi = nullptr;
PagedUIPluginAPI* g_pagedUiApi = nullptr;
const char* g_loggingSource = "HighScoreCards";

uint32_t g_endpointId = 0;

// Long-lived MsgIDs tracked with explicit bool flags (MsgIDs may be 0-based!)
unsigned int g_onGameStartId = 0;
bool g_hasOnGameStartId = false;
unsigned int g_onGameEndId = 0;
bool g_hasOnGameEndId = false;
unsigned int g_onControllersChgId = 0;
bool g_hasOnControllersChgId = false;
unsigned int g_getControllersId = 0;
bool g_hasGetControllersId = false;

std::filesystem::path g_vpxAppDir;
std::filesystem::path g_vpxPrefDir;
std::filesystem::path g_pluginDataDir;
std::filesystem::path g_memmapsDir;

hsc::MemmapLoader g_memmapLoader;
hsc::StateCache g_stateCache;

hsc_plugin::PagedUiContext g_uiCtx;
bool g_sheetRegistered = false;

std::atomic<bool> g_unloading{false};
std::atomic<bool> g_batchCancel{false};
std::atomic<bool> g_refreshScheduled{false};

struct FileStamp {
    std::filesystem::file_time_type mtime{};
    uintmax_t size = 0;
    bool operator==(const FileStamp&) const = default;
};

struct GameEndJob {
    std::filesystem::path table_dir;
    std::string rom_hint;
    bool enable_for_table = true;
    bool force_regen = false;
    std::map<std::wstring, FileStamp> start_stamps;
    hsc::CentralScorePaths central_paths;
    hsc::VPRegSectionSnapshot start_central_vpreg_snap;
};

struct ForcedTableJob {
    std::filesystem::path table_dir;
    std::string rom_hint;
    bool enable_for_table = true;
    hsc::CentralScorePaths central_paths;
};

std::mutex g_stateMutex;
std::condition_variable g_workerCv;
std::thread g_workerThread;
std::thread g_batchThread;

std::filesystem::path g_activeTableVpx;
std::filesystem::path g_activeTableDir;
std::string g_activeRomHint;
bool g_forceRegenOnGameEnd = false;
std::map<std::wstring, FileStamp> g_startFileStamps;
hsc::CentralScorePaths g_activeCentralPaths;
hsc::VPRegSectionSnapshot g_startCentralVPRegSnap;

hsc::ThemeSyncScope g_pendingThemeSyncScope = hsc::ThemeSyncScope::None;
Clock::time_point g_themeSyncDue{};

bool g_pendingLivePreview = false;
Clock::time_point g_livePreviewDue{};

std::optional<ForcedTableJob> g_pendingForcedTable;
std::optional<GameEndJob> g_pendingGameEnd;

// Main-thread notification message queue (safe for worker/batch threads)
std::mutex g_notifyMutex;
std::string g_pendingNotification;

hsc::ThemeSyncConfig CurrentThemeConfig() {
    std::lock_guard<std::mutex> lock(g_uiCtx.mutex);
    hsc::ThemeSyncConfig cfg;
    cfg.portrait.center_x = static_cast<float>(g_uiCtx.pos_x) / 100.0f;
    cfg.portrait.center_y = static_cast<float>(g_uiCtx.pos_y) / 100.0f;
    cfg.portrait.scale_pct = g_uiCtx.scale;
    cfg.landscape.center_x = static_cast<float>(g_uiCtx.landscape_pos_x) / 100.0f;
    cfg.landscape.center_y = static_cast<float>(g_uiCtx.landscape_pos_y) / 100.0f;
    cfg.landscape.scale_pct = g_uiCtx.landscape_scale;
    cfg.show_in_attract = (g_uiCtx.show_in_attract != 0);
    return cfg;
}

bool RefreshActiveLayoutOrientation() {
    VPXViewSetupDef view{};
    if (g_vpxApi) {
        g_vpxApi->GetActiveViewSetup(&view);
    }
    hsc::PlayerDisplayInfo pinfo{};
    std::string ini_err;
    if (!g_vpxPrefDir.empty()) {
        hsc::ReadVpxIniPlayerDisplayInfo(g_vpxPrefDir / "VPinballX.ini", pinfo, ini_err);
    }
    const hsc::LayoutOrientation orient = hsc::DetectActiveLayoutOrientation(
        view.viewportRotation, pinfo.playfield_width, pinfo.playfield_height, pinfo.vr_mode);
    const bool is_landscape = (orient == hsc::LayoutOrientation::Landscape);
    const std::string summary = hsc::DescribeActiveThemeLayout(g_vpxPrefDir, g_vpxAppDir, orient);

    const bool orient_changed = (g_uiCtx.is_landscape_layout.exchange(is_landscape) != is_landscape);
    bool summary_changed = false;
    {
        std::lock_guard<std::mutex> lock(g_uiCtx.mutex);
        summary_changed = (g_uiCtx.active_layout_summary != summary);
        g_uiCtx.active_layout_summary = summary;
    }

    if (orient_changed || summary_changed) {
        std::ostringstream oss;
        oss << "Detected active Frontend layout: " << summary
            << " (viewportRotation=" << static_cast<int>(view.viewportRotation)
            << ", playfield=" << pinfo.playfield_width << "x" << pinfo.playfield_height
            << ", vrMode=" << pinfo.vr_mode << ")";
        hsc::Logger::Instance().Info(oss.str());
    }
    return orient_changed || summary_changed;
}

hsc::RenderSettings CurrentRenderConfig() {
    std::lock_guard<std::mutex> lock(g_uiCtx.mutex);
    hsc::RenderSettings cfg;
    cfg.style = (g_uiCtx.style == 1) ? hsc::CardStyle::TranslucentDMD : hsc::CardStyle::FloatingHUD;
    cfg.background_opacity = g_uiCtx.background_opacity;
    cfg.highlight_initials = g_uiCtx.highlight_initials;
    return cfg;
}

bool CurrentEnableForTable() {
    std::lock_guard<std::mutex> lock(g_uiCtx.mutex);
    return g_uiCtx.enable_for_table != 0;
}

void MSGPIAPI OnMainThreadRefreshSheet(void* /*userData*/) {
    g_refreshScheduled.store(false);
    if (g_unloading.load()) return;

    std::string note;
    {
        std::lock_guard<std::mutex> lock(g_notifyMutex);
        note.swap(g_pendingNotification);
    }
    if (!note.empty() && g_vpxApi) {
        g_vpxApi->PushNotification(note.c_str(), 4500);
    }
    if (g_pagedUiApi && g_sheetRegistered) {
        g_pagedUiApi->RequestSheetRefresh(g_endpointId, "settings");
    }
}

void RequestSheetRefreshFromWorker(const std::string& optional_notification = "") {
    if (g_unloading.load() || !g_msgApi) return;
    if (!optional_notification.empty()) {
        std::lock_guard<std::mutex> lock(g_notifyMutex);
        g_pendingNotification = optional_notification;
    }
    bool expected = false;
    if (g_refreshScheduled.compare_exchange_strong(expected, true)) {
        g_msgApi->RunOnMainThread(g_endpointId, 0.0, OnMainThreadRefreshSheet, nullptr);
    }
}

void ScheduleThemeSync(hsc::ThemeSyncScope scope) {
    if (!g_uiCtx.settings_initialized.load() || g_unloading.load() || scope == hsc::ThemeSyncScope::None) return;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        g_pendingThemeSyncScope |= scope;
        g_themeSyncDue = Clock::now() + std::chrono::milliseconds(250);
    }
    g_workerCv.notify_one();
}

void ScheduleLivePreviewRegen() {
    // Only live-regenerate the active table while in-game; in the Frontend, global style/opacity
    // defaults apply on next game exit or when running Batch Regenerate All.
    if (!g_uiCtx.settings_initialized.load() || g_unloading.load() || !g_uiCtx.in_game.load()) return;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        g_pendingLivePreview = true;
        g_livePreviewDue = Clock::now() + std::chrono::milliseconds(350);
    }
    g_workerCv.notify_one();
}

hsc::CentralScorePaths ResolveCurrentCentralPaths(const std::filesystem::path& table_dir = {}) {
    auto paths = hsc::ResolveCentralScorePaths(g_vpxPrefDir, g_vpxAppDir, table_dir, nullptr, /*require_existing_dirs=*/true);
    if (paths.vpreg_path.empty() && !g_vpxAppDir.empty()) {
        // Keep candidate path even if not yet created so OnGameEnd can detect newly written VPReg.ini
        paths.vpreg_path = g_vpxAppDir / "user" / "VPReg.ini";
    }
    return paths;
}

bool RefreshCentralNvramDetection(bool log_paths = false) {
    const auto paths = ResolveCurrentCentralPaths();
    const bool has_central = paths.HasCentralNvram();
    const bool changed = (g_uiCtx.central_nvram_detected.exchange(has_central) != has_central);
    if (log_paths || changed) {
        if (has_central) {
            std::ostringstream oss;
            oss << "Central PinMAME NVRAM detected (" << paths.nvram_source_desc << "): ";
            for (size_t i = 0; i < paths.nvram_dirs.size(); ++i) {
                if (i > 0) oss << "; ";
                oss << PluginStrings::PathToUTF8(paths.nvram_dirs[i]);
            }
            hsc::Logger::Instance().Info(oss.str());
        } else if (log_paths) {
            hsc::Logger::Instance().Info("Central PinMAME NVRAM: none configured (using table-local NVRAM)");
        }
    }
    return changed;
}

void RefreshActiveRomHint() {
    if (!g_msgApi || !g_hasGetControllersId) return;
    const auto controllers = PinballPlugin::Controller::GetCtrlItems<ControllerDef>(
        g_msgApi, g_endpointId, g_getControllersId);
    std::string chosen;
    for (const auto& c : controllers) {
        if (!c.gameId) continue;
        const std::string_view ns = PinballPlugin::Controller::CtrlGetGameNamespace(c.gameId);
        const std::string_view key = PinballPlugin::Controller::CtrlGetGameKey(c.gameId);
        if ((ns == "pinmame" || ns == "vpmu") && !key.empty()) {
            chosen = std::string(key);
            break;
        }
    }
    if (!chosen.empty()) {
        bool changed = false;
        std::filesystem::path central_nv_to_stamp;
        {
            std::lock_guard<std::mutex> lock(g_stateMutex);
            if (g_activeRomHint != chosen) {
                g_activeRomHint = chosen;
                changed = true;
                if (!g_activeCentralPaths.nvram_dirs.empty()) {
                    central_nv_to_stamp = hsc::FindCentralNvramFile(g_activeCentralPaths.nvram_dirs, chosen);
                }
            }
        }
        if (changed) {
            if (!central_nv_to_stamp.empty()) {
                std::error_code ec;
                if (std::filesystem::is_regular_file(central_nv_to_stamp, ec)) {
                    FileStamp st;
                    st.mtime = std::filesystem::last_write_time(central_nv_to_stamp, ec);
                    st.size = std::filesystem::file_size(central_nv_to_stamp, ec);
                    if (!ec) {
                        std::lock_guard<std::mutex> lock(g_stateMutex);
                        g_startFileStamps.try_emplace(central_nv_to_stamp.wstring(), st);
                    }
                }
            }
            hsc::Logger::Instance().Info("Active session ROM hint captured: '" + chosen + "'");
        }
    }
}

void MSGPIAPI OnControllersChanged(const unsigned int /*eventId*/, void* /*userData*/, void* /*eventData*/) {
    RefreshActiveRomHint();
}

std::map<std::wstring, FileStamp> SnapshotScoreFiles(
    const std::filesystem::path& table_dir,
    const hsc::CentralScorePaths* central_paths = nullptr,
    const std::string& rom_hint = "")
{
    std::map<std::wstring, FileStamp> stamps;
    std::error_code ec;
    if (table_dir.empty()) return stamps;

    const auto nv_dir = table_dir / "pinmame" / "nvram";
    if (std::filesystem::is_directory(nv_dir, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(nv_dir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            auto ext = entry.path().extension().wstring();
            for (auto& ch : ext) ch = static_cast<wchar_t>(towlower(ch));
            if (ext == L".nv") {
                FileStamp st;
                st.mtime = entry.last_write_time(ec);
                st.size = entry.file_size(ec);
                stamps[entry.path().wstring()] = st;
            }
        }
    }

    const auto vpreg = table_dir / "user" / "VPReg.ini";
    const bool has_local_vpreg = std::filesystem::is_regular_file(vpreg, ec);
    if (has_local_vpreg) {
        FileStamp st;
        st.mtime = std::filesystem::last_write_time(vpreg, ec);
        st.size = std::filesystem::file_size(vpreg, ec);
        stamps[vpreg.wstring()] = st;
    }

    if (central_paths) {
        if (!rom_hint.empty() && !central_paths->nvram_dirs.empty()) {
            const auto central_nv = hsc::FindCentralNvramFile(central_paths->nvram_dirs, rom_hint);
            if (!central_nv.empty() && std::filesystem::is_regular_file(central_nv, ec)) {
                FileStamp st;
                st.mtime = std::filesystem::last_write_time(central_nv, ec);
                st.size = std::filesystem::file_size(central_nv, ec);
                stamps[central_nv.wstring()] = st;
            }
        }
        if (!has_local_vpreg && !central_paths->vpreg_path.empty() &&
            std::filesystem::is_regular_file(central_paths->vpreg_path, ec)) {
            FileStamp st;
            st.mtime = std::filesystem::last_write_time(central_paths->vpreg_path, ec);
            st.size = std::filesystem::file_size(central_paths->vpreg_path, ec);
            stamps[central_paths->vpreg_path.wstring()] = st;
        }
    }

    return stamps;
}

void LogTableGenResult(const char* trigger_label, const std::filesystem::path& table_dir,
                       const hsc::RenderSettings& render_cfg, const hsc::TableGenResult& r)
{
    const std::string tname = PluginStrings::PathToUTF8(table_dir.filename());
    std::ostringstream oss;
    oss << "[" << trigger_label << "] " << hsc::TableGenOutcomeToString(r.outcome)
        << " table='" << tname << "'";
    if (!r.source_file.empty()) {
        oss << " source='" << PluginStrings::PathToUTF8(r.source_file.filename()) << "'";
    }
    if (!r.rom_name.empty()) {
        oss << " rom='" << r.rom_name << "'";
    }
    if (r.outcome == hsc::TableGenOutcome::Generated) {
        oss << " style=" << (render_cfg.style == hsc::CardStyle::TranslucentDMD ? "TranslucentDMD" : "FloatingHUD")
            << " opacity=" << render_cfg.background_opacity
            << " scores=" << r.score_count
            << " modes=" << r.mode_count
            << " hash=" << r.state_hash.substr(0, std::min<size_t>(12, r.state_hash.size()))
            << " bytes=" << r.bytes_written
            << " timingMs(extract=" << r.extract_ms
            << ",render=" << r.render_ms
            << ",write=" << r.write_ms
            << ",total=" << r.total_ms << ")"
            << " out='" << PluginStrings::PathToUTF8(r.output_path.filename()) << "'";
    } else if (r.outcome == hsc::TableGenOutcome::SkippedUnchanged) {
        oss << " hash=" << r.state_hash.substr(0, std::min<size_t>(12, r.state_hash.size()))
            << " timingMs(extract=" << r.extract_ms << ",total=" << r.total_ms << ")";
    } else if (!r.detail.empty()) {
        oss << " detail=\"" << r.detail << "\" timingMs(total=" << r.total_ms << ")";
    }

    if (r.outcome == hsc::TableGenOutcome::Error) {
        if (std::strcmp(trigger_label, "LivePreview") == 0 &&
            (r.detail.find("Win32 error 5") != std::string::npos || r.detail.find("Win32 error 32") != std::string::npos)) {
            hsc::Logger::Instance().Info(
                "[LivePreview] Target APNG is currently locked by VPX frontend decoder; updated style/opacity will apply on next table exit.");
            return;
        }
        hsc::Logger::Instance().Error(oss.str());
    } else {
        hsc::Logger::Instance().Info(oss.str());
    }
}

void RunGameEndJob(const GameEndJob& job, const hsc::RenderSettings& render_cfg) {
    const auto t_start = Clock::now();
    auto elapsed_ms = [&]() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t_start).count();
    };

    // PinMAME .nv and VBScript VPReg.ini flush on the main thread ~15-35ms AFTER OnGameEnd:1 returns.
    // Stern Spike 1/2 (PinMAME / VPMU) serializes a 250-450 KB S1ST/S1NV archive on exit and may take
    // longer to flush, so allow a wider settle window when a Spike .nv is tracked (still exiting
    // immediately after 2 consecutive stable polls once a write completes).
    auto prev_stamps = SnapshotScoreFiles(job.table_dir, &job.central_paths, job.rom_hint);
    bool has_spike_nv = false;
    auto check_spike_stamps = [&](const std::map<std::wstring, FileStamp>& stamps) {
        for (const auto& [wpath, _] : stamps) {
            const std::filesystem::path p(wpath);
            auto ext = p.extension().wstring();
            for (auto& ch : ext) ch = static_cast<wchar_t>(towlower(ch));
            if (ext == L".nv" && hsc::IsSternSpikeNvramFile(p)) {
                return true;
            }
        }
        return false;
    };
    has_spike_nv = check_spike_stamps(prev_stamps) || check_spike_stamps(job.start_stamps);

    bool changed_from_start = (prev_stamps != job.start_stamps);
    long long first_change_ms = changed_from_start ? elapsed_ms() : -1;
    int stable_polls = 0;

    if (job.enable_for_table) {
        while (!g_unloading.load() && elapsed_ms() < (has_spike_nv ? 900 : 300)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            const auto cur_stamps = SnapshotScoreFiles(job.table_dir, &job.central_paths, job.rom_hint);
            if (!has_spike_nv && check_spike_stamps(cur_stamps)) {
                has_spike_nv = true;
            }
            if (!changed_from_start && cur_stamps != job.start_stamps) {
                changed_from_start = true;
                first_change_ms = elapsed_ms();
            }
            if (cur_stamps == prev_stamps) {
                ++stable_polls;
                if (changed_from_start && stable_polls >= 2) break;
                if (!changed_from_start && elapsed_ms() >= (has_spike_nv ? 350 : 120)) break;
            } else {
                stable_polls = 0;
                prev_stamps = cur_stamps;
            }
        }
    }

    // Identify shared/central VPReg.ini section strictly via OnGameStart -> OnGameEnd diff,
    // falling back only to a previously cached vpreg_section (never guessing another table's section).
    std::string preferred_vpreg_section;
    std::error_code ec;
    const bool has_local_vpreg = std::filesystem::is_regular_file(job.table_dir / "user" / "VPReg.ini", ec);
    if (!has_local_vpreg && !job.central_paths.vpreg_path.empty() &&
        std::filesystem::is_regular_file(job.central_paths.vpreg_path, ec)) {
        const auto after_snap = hsc::SnapshotVPRegSections(job.central_paths.vpreg_path);
        preferred_vpreg_section = hsc::DiffChangedVPRegSection(job.start_central_vpreg_snap, after_snap);
        if (preferred_vpreg_section.empty()) {
            hsc::StateCacheEntry cached;
            if (g_stateCache.Lookup(job.table_dir, cached) && !cached.vpreg_section.empty()) {
                preferred_vpreg_section = cached.vpreg_section;
            }
        }
    }

    {
        std::ostringstream oss;
        oss << "[OnGameEnd] Settle: table='" << PluginStrings::PathToUTF8(job.table_dir.filename()) << "' "
            << "romHint='" << job.rom_hint << "' "
            << "vpregSec='" << preferred_vpreg_section << "' "
            << "centralNvDirs=" << job.central_paths.nvram_dirs.size() << " "
            << "spikeNv=" << (has_spike_nv ? "1" : "0") << " "
            << "enable=" << (job.enable_for_table ? "1" : "0")
            << " force=" << (job.force_regen ? "1" : "0")
            << " changed=" << (changed_from_start ? "yes" : "no")
            << " firstChangeMs=" << first_change_ms
            << " settleTotalMs=" << elapsed_ms();
        hsc::Logger::Instance().Info(oss.str());
    }

    // Note: Do NOT abort if g_unloading is set here; PluginUnload joins our worker so the card
    // commits atomically before FrontendUI reloads (~500ms later).
    hsc::TableGenOptions opts;
    opts.preferred_rom = job.rom_hint;
    opts.preferred_vpreg_section = preferred_vpreg_section;
    opts.central_nvram_dirs = job.central_paths.nvram_dirs;
    opts.central_vpreg_path = job.central_paths.vpreg_path;
    opts.enable_for_table = job.enable_for_table;
    opts.remove_if_disabled = true;
    opts.force = job.force_regen;
    opts.save_cache = true;

    const auto res = hsc::GenerateTableCard(
        job.table_dir, g_memmapLoader, g_pluginDataDir, render_cfg, &g_stateCache, opts);
    LogTableGenResult("OnGameEnd", job.table_dir, render_cfg, res);
}

void StartBackgroundBatch(hsc::BatchMode mode) {
    if (g_unloading.load()) return;
    bool expected = false;
    if (!g_uiCtx.batch_running.compare_exchange_strong(expected, true)) {
        return; // Batch already running
    }

    if (g_batchThread.joinable()) {
        g_batchThread.join();
    }

    hsc::FrontendThemeInfo finfo;
    std::string ini_err;
    hsc::ReadVpxIniFrontendTheme(g_vpxPrefDir / "VPinballX.ini", finfo, ini_err);
    std::vector<std::filesystem::path> table_roots = finfo.table_folders;
    if (table_roots.empty() && !g_vpxAppDir.empty()) {
        std::error_code ec;
        const auto app_tables = g_vpxAppDir / "Tables";
        const auto parent_tables = g_vpxAppDir.parent_path() / "Tables";
        if (std::filesystem::is_directory(app_tables, ec)) {
            table_roots.push_back(app_tables);
        } else if (std::filesystem::is_directory(parent_tables, ec)) {
            table_roots.push_back(parent_tables);
        }
    }

    const hsc::CentralScorePaths central_paths = ResolveCurrentCentralPaths();
    g_uiCtx.central_nvram_detected.store(central_paths.HasCentralNvram());

    const hsc::RenderSettings render_cfg = CurrentRenderConfig();
    const char* mode_label = (mode == hsc::BatchMode::MissingOnly) ? "Regenerate Missing Only" : "Batch Regenerate All";

    g_batchCancel.store(false);
    {
        std::lock_guard<std::mutex> lock(g_uiCtx.mutex);
        g_uiCtx.batch_progress_text = std::string(mode_label) + ": scanning table library...";
    }
    hsc::Logger::Instance().Info(std::string("[Batch] Starting ") + mode_label +
                                 " across " + std::to_string(table_roots.size()) + " folder(s)" +
                                 (central_paths.HasCentralNvram() ? " (central NVRAM active)" : "") + ".");
    if (g_pagedUiApi && g_sheetRegistered) {
        g_pagedUiApi->RequestSheetRefresh(g_endpointId, "settings");
    }

    g_batchThread = std::thread([table_roots, central_paths, render_cfg, mode, mode_label]() {
        auto last_ui_push = Clock::now() - std::chrono::milliseconds(500);

        const hsc::BatchSummary summary = hsc::RunLibraryBatch(
            table_roots,
            g_memmapLoader,
            g_pluginDataDir,
            render_cfg,
            &g_stateCache,
            mode,
            g_batchCancel,
            [&](const hsc::BatchProgress& p) {
                std::ostringstream oss;
                if (!p.current_table.empty()) {
                    oss << "Generating " << (p.completed + 1) << " / " << p.total << ": " << p.current_table << "...";
                } else {
                    oss << "Finishing " << p.completed << " / " << p.total << "...";
                }
                {
                    std::lock_guard<std::mutex> lock(g_uiCtx.mutex);
                    g_uiCtx.batch_progress_text = oss.str();
                }
                const auto now = Clock::now();
                if (now - last_ui_push >= std::chrono::milliseconds(120)) {
                    last_ui_push = now;
                    RequestSheetRefreshFromWorker();
                }
            },
            &central_paths);

        std::ostringstream sum_oss;
        const double secs = static_cast<double>(summary.elapsed_ms) / 1000.0;
        const size_t total_skipped =
            summary.skipped_exists + summary.skipped_unchanged + summary.skipped_disabled +
            summary.skipped_unsupported + summary.skipped_central_nvram;
        if (summary.cancelled) {
            sum_oss << "Cancelled: " << summary.generated << " generated, "
                    << total_skipped << " skipped";
        } else {
            sum_oss << "Last batch (" << mode_label << "): "
                    << summary.generated << " generated, "
                    << total_skipped << " skipped";
        }
        if (summary.skipped_central_nvram > 0) {
            sum_oss << " (" << summary.skipped_central_nvram << " central NVRAM - play once to generate)";
        }
        if (summary.skipped_flat_folders > 0) {
            sum_oss << " (" << summary.skipped_flat_folders << " flat folder(s) skipped)";
        }
        sum_oss << ", " << summary.errors << " errors ("
                << std::fixed << std::setprecision(1) << secs << "s)";
        const std::string summary_str = sum_oss.str();
        hsc::Logger::Instance().Info("[Batch] " + summary_str);

        {
            std::lock_guard<std::mutex> lock(g_uiCtx.mutex);
            g_uiCtx.batch_progress_text.clear();
            g_uiCtx.last_batch_summary = summary_str;
        }
        g_uiCtx.batch_running.store(false);

        if (!g_unloading.load()) {
            RequestSheetRefreshFromWorker("HighScoreCards: " + summary_str);
        }
    });
}

void WorkerLoop() {
    while (true) {
        std::optional<GameEndJob> game_end_job;
        std::optional<ForcedTableJob> forced_job;
        hsc::ThemeSyncScope theme_scope = hsc::ThemeSyncScope::None;
        bool do_live_preview = false;
        hsc::ThemeSyncConfig theme_cfg;
        hsc::RenderSettings render_cfg;
        std::filesystem::path active_dir_snapshot;
        std::string active_rom_snapshot;
        hsc::CentralScorePaths active_central_snapshot;
        bool enable_for_table_snapshot = true;

        {
            std::unique_lock<std::mutex> lock(g_stateMutex);
            auto next_deadline = Clock::time_point::max();
            if (g_pendingThemeSyncScope != hsc::ThemeSyncScope::None) next_deadline = std::min(next_deadline, g_themeSyncDue);
            if (g_pendingLivePreview) next_deadline = std::min(next_deadline, g_livePreviewDue);

            auto has_immediate_work = [&]() {
                const auto now = Clock::now();
                return g_unloading.load() ||
                       g_pendingGameEnd.has_value() ||
                       g_pendingForcedTable.has_value() ||
                       (g_pendingThemeSyncScope != hsc::ThemeSyncScope::None && now >= g_themeSyncDue) ||
                       (g_pendingLivePreview && now >= g_livePreviewDue);
            };

            if (!has_immediate_work()) {
                if (next_deadline == Clock::time_point::max()) {
                    // Wake unconditionally on notify_one() so newly scheduled debounced
                    // deadlines (ThemeSync / LivePreview) are re-evaluated immediately.
                    g_workerCv.wait(lock);
                } else {
                    g_workerCv.wait_until(lock, next_deadline);
                }
            }

            const auto now = Clock::now();
            if (g_pendingThemeSyncScope != hsc::ThemeSyncScope::None && (now >= g_themeSyncDue || g_unloading.load())) {
                theme_scope = g_pendingThemeSyncScope;
                g_pendingThemeSyncScope = hsc::ThemeSyncScope::None;
                theme_cfg = CurrentThemeConfig();
            }
            if (g_pendingGameEnd.has_value()) {
                game_end_job = std::move(g_pendingGameEnd);
                g_pendingGameEnd.reset();
                render_cfg = CurrentRenderConfig();
                g_pendingLivePreview = false;
                g_pendingForcedTable.reset();
            } else if (g_pendingForcedTable.has_value() && !g_unloading.load()) {
                forced_job = std::move(g_pendingForcedTable);
                g_pendingForcedTable.reset();
                render_cfg = CurrentRenderConfig();
                g_pendingLivePreview = false;
            } else if (g_pendingLivePreview && now >= g_livePreviewDue && !g_unloading.load()) {
                do_live_preview = true;
                g_pendingLivePreview = false;
                render_cfg = CurrentRenderConfig();
                active_dir_snapshot = g_activeTableDir;
                active_rom_snapshot = g_activeRomHint;
                active_central_snapshot = g_activeCentralPaths;
                enable_for_table_snapshot = CurrentEnableForTable();
            }

            if (theme_scope == hsc::ThemeSyncScope::None && !game_end_job.has_value() && !forced_job.has_value() && !do_live_preview && g_unloading.load()) {
                break;
            }
        }

        if (theme_scope != hsc::ThemeSyncScope::None) {
            std::string status;
            const bool ok = hsc::SyncActiveCustomThemeYaml(g_vpxPrefDir, g_vpxAppDir, theme_cfg, theme_scope, status);
            if (ok) hsc::Logger::Instance().Info("[ThemeSync] " + status);
            else hsc::Logger::Instance().Warn("[ThemeSync] " + status);
        }

        if (game_end_job.has_value()) {
            RunGameEndJob(*game_end_job, render_cfg);
        } else if (forced_job.has_value()) {
            hsc::TableGenOptions opts;
            opts.preferred_rom = forced_job->rom_hint;
            opts.central_nvram_dirs = forced_job->central_paths.nvram_dirs;
            opts.central_vpreg_path = forced_job->central_paths.vpreg_path;
            hsc::StateCacheEntry cached;
            if (g_stateCache.Lookup(forced_job->table_dir, cached)) {
                if (opts.preferred_rom.empty()) opts.preferred_rom = cached.rom_name;
                opts.preferred_vpreg_section = cached.vpreg_section;
            }
            opts.enable_for_table = forced_job->enable_for_table;
            opts.remove_if_disabled = true;
            opts.force = true;
            opts.save_cache = true;
            const auto res = hsc::GenerateTableCard(
                forced_job->table_dir, g_memmapLoader, g_pluginDataDir, render_cfg, &g_stateCache, opts);
            LogTableGenResult("ForceRegen", forced_job->table_dir, render_cfg, res);
            if (!g_unloading.load()) {
                const std::string tname = PluginStrings::PathToUTF8(forced_job->table_dir.filename());
                if (res.outcome == hsc::TableGenOutcome::Generated) {
                    RequestSheetRefreshFromWorker("HighScoreCards: Regenerated card for " + tname);
                } else if (res.outcome == hsc::TableGenOutcome::RemovedDisabled || res.outcome == hsc::TableGenOutcome::SkippedDisabled) {
                    RequestSheetRefreshFromWorker("HighScoreCards: Disabled for " + tname + " (card removed)");
                } else {
                    RequestSheetRefreshFromWorker("HighScoreCards: " + hsc::TableGenOutcomeToString(res.outcome) + " (" + tname + ")");
                }
            }
        } else if (do_live_preview) {
            std::filesystem::path target_dir = active_dir_snapshot;
            bool enable_flag = enable_for_table_snapshot;
            if (target_dir.empty()) {
                enable_flag = true; // Frontend preview uses global settings on LastTable
                hsc::FrontendThemeInfo finfo;
                std::string err;
                if (hsc::ReadVpxIniFrontendTheme(g_vpxPrefDir / "VPinballX.ini", finfo, err) && !finfo.last_table.empty()) {
                    target_dir = finfo.last_table.parent_path();
                    enable_flag = hsc::ReadTableEnableForTableOverride(target_dir);
                }
            }
            if (!target_dir.empty()) {
                hsc::TableGenOptions opts;
                opts.preferred_rom = active_rom_snapshot;
                opts.central_nvram_dirs = active_central_snapshot.nvram_dirs;
                opts.central_vpreg_path = active_central_snapshot.vpreg_path;
                hsc::StateCacheEntry cached;
                if (g_stateCache.Lookup(target_dir, cached)) {
                    if (opts.preferred_rom.empty()) opts.preferred_rom = cached.rom_name;
                    opts.preferred_vpreg_section = cached.vpreg_section;
                }
                opts.enable_for_table = enable_flag;
                opts.remove_if_disabled = !active_dir_snapshot.empty();
                opts.force = false;
                opts.save_cache = true;
                const auto res = hsc::GenerateTableCard(
                    target_dir, g_memmapLoader, g_pluginDataDir, render_cfg, &g_stateCache, opts);
                LogTableGenResult("LivePreview", target_dir, render_cfg, res);
            }
        }

        if (g_unloading.load()) {
            std::lock_guard<std::mutex> lock(g_stateMutex);
            if (g_pendingThemeSyncScope == hsc::ThemeSyncScope::None && !g_pendingGameEnd.has_value()) {
                break;
            }
        }
    }
}

void RegisterOrRefreshPagedUiSheet() {
    if (!g_pagedUiApi) return;
    const bool prev_init = g_uiCtx.settings_initialized.exchange(false);
    const PagedUISheetDef sheet = hsc_plugin::MakeHighScoreCardsSheetDef(&g_uiCtx);
    g_pagedUiApi->RegisterSheet(g_endpointId, &sheet);
    g_sheetRegistered = true;
    g_uiCtx.settings_initialized.store(prev_init);
}

void WireUiCallbacks() {
    g_uiCtx.on_appearance_changed = []() {
        ScheduleLivePreviewRegen();
    };

    g_uiCtx.on_enable_for_table_changed = [](bool enabled) {
        hsc::Logger::Instance().Info(std::string("EnableForTable changed -> ") + (enabled ? "ON" : "OFF"));
        ScheduleLivePreviewRegen();
    };

    g_uiCtx.on_layout_changed = [](hsc::ThemeSyncScope scope) {
        ScheduleThemeSync(scope);
    };

    g_uiCtx.on_regen_missing_only = []() {
        StartBackgroundBatch(hsc::BatchMode::MissingOnly);
    };

    g_uiCtx.on_batch_regen_all = []() {
        StartBackgroundBatch(hsc::BatchMode::RegenerateAll);
    };

    g_uiCtx.on_cancel_batch = []() {
        g_batchCancel.store(true);
        hsc::Logger::Instance().Info("[Batch] Cancellation requested by user.");
        {
            std::lock_guard<std::mutex> lock(g_uiCtx.mutex);
            g_uiCtx.batch_progress_text = "Cancelling batch after current table...";
        }
        if (g_pagedUiApi && g_sheetRegistered) {
            g_pagedUiApi->RequestSheetRefresh(g_endpointId, "settings");
        }
    };

    g_uiCtx.on_regen_table_now = []() {
        std::filesystem::path table_dir;
        std::string rom_hint;
        hsc::CentralScorePaths central_paths;
        {
            std::lock_guard<std::mutex> lock(g_stateMutex);
            table_dir = g_activeTableDir;
            rom_hint = g_activeRomHint;
            central_paths = g_activeCentralPaths;
            g_forceRegenOnGameEnd = true;
        }
        if (table_dir.empty()) return;

        const bool enabled = CurrentEnableForTable();
        hsc::Logger::Instance().Info(
            "Regenerate This Table Now queued for '" + PluginStrings::PathToUTF8(table_dir.filename()) +
            "' (enable=" + (enabled ? "1" : "0") + ", romHint='" + rom_hint + "')");
        if (g_vpxApi) {
            g_vpxApi->PushNotification(
                enabled ? "HighScoreCards: Regenerating table card..." : "HighScoreCards: Table disabled; removing card...",
                2500);
        }
        {
            std::lock_guard<std::mutex> lock(g_stateMutex);
            g_pendingForcedTable = ForcedTableJob{ std::move(table_dir), std::move(rom_hint), enabled, std::move(central_paths) };
        }
        g_workerCv.notify_one();
    };
}

void MSGPIAPI OnGameStart(const unsigned int /*eventId*/, void* /*userData*/, void* /*eventData*/) {
    if (!g_vpxApi) return;

    VPXTableInfo tinfo{};
    g_vpxApi->GetTableInfo(&tinfo);
    const std::filesystem::path vpx_path = PluginStrings::PathFromNative(tinfo.path);
    const bool in_game = !vpx_path.empty();
    const std::filesystem::path table_dir = in_game ? vpx_path.parent_path() : std::filesystem::path();
    const bool is_flat = in_game && hsc::IsFlatMultiTableFolder(table_dir);
    if (is_flat) {
        hsc::Logger::Instance().Warn(
            "Flat multi-table folder detected at '" + PluginStrings::PathToUTF8(table_dir) +
            "' (>1 .vpx file in directory). HighScore card generation will be skipped for '" +
            PluginStrings::PathToUTF8(vpx_path.filename()) +
            "' to avoid media collisions in VPX Frontend. Store each table in its own folder.");
    }

    const hsc::CentralScorePaths central_paths = ResolveCurrentCentralPaths(in_game ? table_dir : std::filesystem::path());
    const bool central_changed = !in_game ? (g_uiCtx.central_nvram_detected.exchange(central_paths.HasCentralNvram()) != central_paths.HasCentralNvram()) : false;

    const auto stamps = (in_game && !is_flat) ? SnapshotScoreFiles(table_dir, &central_paths) : std::map<std::wstring, FileStamp>{};
    hsc::VPRegSectionSnapshot central_vpreg_snap;
    if (in_game && !is_flat && !central_paths.vpreg_path.empty()) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(table_dir / "user" / "VPReg.ini", ec) &&
            std::filesystem::is_regular_file(central_paths.vpreg_path, ec)) {
            central_vpreg_snap = hsc::SnapshotVPRegSections(central_paths.vpreg_path);
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        g_activeTableVpx = vpx_path;
        g_activeTableDir = table_dir;
        g_activeRomHint.clear();
        g_forceRegenOnGameEnd = false;
        g_startFileStamps = stamps;
        g_activeCentralPaths = central_paths;
        g_startCentralVPRegSnap = std::move(central_vpreg_snap);
    }

    {
        std::lock_guard<std::mutex> lock(g_uiCtx.mutex);
        g_uiCtx.active_table_name = in_game ? PluginStrings::PathToUTF8(table_dir.filename()) : std::string();
    }
    const bool context_changed = (g_uiCtx.in_game.exchange(in_game) != in_game);
    const bool layout_changed = !in_game ? RefreshActiveLayoutOrientation() : false;
    if (g_pagedUiApi && (context_changed || in_game || layout_changed || central_changed)) {
        RegisterOrRefreshPagedUiSheet();
        g_pagedUiApi->RequestSheetRefresh(g_endpointId, "settings");
    }

    if (in_game) {
        RefreshActiveRomHint();
    }

    std::ostringstream oss;
    oss << "OnGameStart:1 mode=" << (in_game ? "InGame" : "Frontend")
        << " table='" << PluginStrings::PathToUTF8(vpx_path)
        << "' trackedScoreFiles=" << stamps.size()
        << " enableForTable=" << (CurrentEnableForTable() ? "1" : "0");
    hsc::Logger::Instance().Info(oss.str());
}

void MSGPIAPI OnGameEnd(const unsigned int /*eventId*/, void* /*userData*/, void* /*eventData*/) {
    std::filesystem::path table_dir;
    std::string rom_hint;
    bool force_regen = false;
    std::map<std::wstring, FileStamp> start_stamps;
    hsc::CentralScorePaths central_paths;
    hsc::VPRegSectionSnapshot start_vpreg_snap;
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        table_dir = g_activeTableDir;
        rom_hint = g_activeRomHint;
        force_regen = g_forceRegenOnGameEnd;
        start_stamps = g_startFileStamps;
        central_paths = g_activeCentralPaths;
        start_vpreg_snap = g_startCentralVPRegSnap;
        g_activeTableVpx.clear();
        g_activeTableDir.clear();
        g_activeRomHint.clear();
        g_forceRegenOnGameEnd = false;
        g_startFileStamps.clear();
        g_activeCentralPaths = {};
        g_startCentralVPRegSnap = {};
    }

    if (table_dir.empty()) {
        hsc::Logger::Instance().Debug("OnGameEnd:1 received outside active table (frontend shell exit).");
        return;
    }

    if (hsc::IsFlatMultiTableFolder(table_dir)) {
        hsc::Logger::Instance().Info(
            "[OnGameEnd] SKIP_FLAT_FOLDER table_dir='" + PluginStrings::PathToUTF8(table_dir) +
            "' (>1 .vpx file in folder; skipping to prevent colliding (HighScores) media files).");
        return;
    }

    const bool enable_for_table = CurrentEnableForTable();
    hsc::Logger::Instance().Info(
        "OnGameEnd:1 queued async update for '" + PluginStrings::PathToUTF8(table_dir.filename()) +
        "' (enable=" + (enable_for_table ? "1" : "0") + ", romHint='" + rom_hint + "')");
    {
        std::lock_guard<std::mutex> lock(g_stateMutex);
        g_pendingGameEnd = GameEndJob{
            std::move(table_dir),
            std::move(rom_hint),
            enable_for_table,
            force_regen,
            std::move(start_stamps),
            std::move(central_paths),
            std::move(start_vpreg_snap)
        };
    }
    g_workerCv.notify_one();
}

} // namespace HighScoreCards

using namespace HighScoreCards;

MSGPI_EXPORT void MSGPIAPI HighScoreCardsPluginLoad(const uint32_t sessionId, const MsgPluginAPI* api) {
    g_msgApi = api;
    g_endpointId = sessionId;
    g_unloading.store(false);
    g_batchCancel.store(false);
    g_refreshScheduled.store(false);
    g_sheetRegistered = false;
    g_uiCtx.settings_initialized.store(false);
    g_uiCtx.batch_running.store(false);
    g_uiCtx.in_game.store(false);
    g_uiCtx.is_landscape_layout.store(false);
    g_uiCtx.central_nvram_detected.store(false);
    g_pendingThemeSyncScope = hsc::ThemeSyncScope::None;

    // One-shot API lookups: always release MsgID immediately after BroadcastMsg (never guard with != 0!).
    unsigned int logApiMsgId = 0;
    unsigned int vpxApiMsgId = 0;
    unsigned int pagedUiApiMsgId = 0;
    {
        logApiMsgId = g_msgApi->GetMsgID(LOGPI_NAMESPACE, LOGPI_MSG_GET_API);
        g_msgApi->BroadcastMsg(g_endpointId, logApiMsgId, &g_loggingApi);
        g_msgApi->ReleaseMsgID(logApiMsgId);

        MsgEndpointInfo ep{};
        g_msgApi->GetEndpointInfo(g_endpointId, &ep);
        if (ep.id != nullptr) g_loggingSource = ep.id;
    }

    {
        vpxApiMsgId = g_msgApi->GetMsgID(VPXPI_NAMESPACE, VPXPI_MSG_GET_API);
        g_msgApi->BroadcastMsg(g_endpointId, vpxApiMsgId, &g_vpxApi);
        g_msgApi->ReleaseMsgID(vpxApiMsgId);
    }

    {
        pagedUiApiMsgId = g_msgApi->GetMsgID(PAGEDUIPI_NAMESPACE, PAGEDUIPI_MSG_GET_API);
        g_msgApi->BroadcastMsg(g_endpointId, pagedUiApiMsgId, &g_pagedUiApi);
        g_msgApi->ReleaseMsgID(pagedUiApiMsgId);
    }

    if (g_vpxApi) {
        VPXInfo vinfo{};
        g_vpxApi->GetVpxInfo(&vinfo);
        g_vpxAppDir = PluginStrings::PathFromNative(vinfo.path);
        g_vpxPrefDir = PluginStrings::PathFromNative(vinfo.prefPath);
    }

    g_pluginDataDir = g_vpxPrefDir / "plugins" / "HighScoreCards";
    g_memmapsDir = g_vpxAppDir / "plugins" / "pinmame" / "memmaps";

    hsc::Logger::Instance().Initialize(g_pluginDataDir / "highscorecards.log");
    hsc::Logger::Instance().SetExternalSink([](hsc::LogLevel lvl, const char* msg) {
        if (!g_loggingApi || !msg) return;
        unsigned int lpi = LPI_LVL_INFO;
        switch (lvl) {
            case hsc::LogLevel::Debug: lpi = LPI_LVL_DEBUG; break;
            case hsc::LogLevel::Info:  lpi = LPI_LVL_INFO; break;
            case hsc::LogLevel::Warn:  lpi = LPI_LVL_WARN; break;
            case hsc::LogLevel::Error: lpi = LPI_LVL_ERROR; break;
        }
        g_loggingApi->Log(g_loggingSource, "HighScoreCards", 0, lpi, msg);
    });

    hsc::Logger::Instance().Info(std::string("=== HighScoreCardsPluginLoad (v") + HSC_VERSION_STRING + ") ===");
    hsc::Logger::Instance().Info("VPX AppDir:  " + PluginStrings::PathToUTF8(g_vpxAppDir));
    hsc::Logger::Instance().Info("VPX PrefDir: " + PluginStrings::PathToUTF8(g_vpxPrefDir));
    hsc::Logger::Instance().Info("MemmapsDir:  " + PluginStrings::PathToUTF8(g_memmapsDir));
    hsc::Logger::Instance().Info(
        "MsgIDs (one-shot released): Logging.GetAPI=" + std::to_string(logApiMsgId) +
        " VPX.GetAPI=" + std::to_string(vpxApiMsgId) +
        " PagedUI.GetAPI=" + std::to_string(pagedUiApiMsgId) +
        " PagedUI=" + (g_pagedUiApi ? "available" : "unavailable"));

    {
        std::string mm_err;
        if (!g_memmapLoader.Initialize(g_memmapsDir, g_pluginDataDir, mm_err)) {
            hsc::Logger::Instance().Warn("MemmapLoader init warning: " + mm_err);
        }
    }

    {
        std::string cache_err;
        const auto cache_path = g_pluginDataDir / "state_cache.json";
        if (!g_stateCache.Load(cache_path, cache_err)) {
            hsc::Logger::Instance().Warn("StateCache load note: " + cache_err);
        } else {
            hsc::Logger::Instance().Info(
                "StateCache loaded: " + std::to_string(g_stateCache.Size()) + " cached table(s) from " +
                PluginStrings::PathToUTF8(cache_path));
        }
    }

    WireUiCallbacks();
    RefreshCentralNvramDetection(/*log_paths=*/true);

    // Check if VPX already has a table path active at load time.
    // Note: Never call GetActiveViewSetup() here; VPX's m_renderer is not created until OnGameStart:1.
    if (g_vpxApi) {
        VPXTableInfo tinfo{};
        g_vpxApi->GetTableInfo(&tinfo);
        const auto vpx_path = PluginStrings::PathFromNative(tinfo.path);
        if (!vpx_path.empty()) {
            g_uiCtx.in_game.store(true);
            std::lock_guard<std::mutex> lock(g_uiCtx.mutex);
            g_uiCtx.active_table_name = PluginStrings::PathToUTF8(vpx_path.parent_path().filename());
        }
    }

    if (g_pagedUiApi) {
        RegisterOrRefreshPagedUiSheet();
    } else {
        hsc::Logger::Instance().Warn("PagedUIPluginAPI unavailable; F12 UI sheet not registered.");
    }
    g_uiCtx.settings_initialized.store(true);

    {
        std::lock_guard<std::mutex> lock(g_uiCtx.mutex);
        std::ostringstream oss;
        oss << "Settings loaded: Style=" << (g_uiCtx.style == 1 ? "TranslucentDMD" : "FloatingHUD")
            << " Opacity=" << g_uiCtx.background_opacity
            << " EnableForTable=" << g_uiCtx.enable_for_table
            << " Portrait=[" << g_uiCtx.pos_x << "%," << g_uiCtx.pos_y << "% @" << g_uiCtx.scale << "%]"
            << " Landscape=[" << g_uiCtx.landscape_pos_x << "%," << g_uiCtx.landscape_pos_y << "% @" << g_uiCtx.landscape_scale << "%]"
            << " ShowInAttract=" << g_uiCtx.show_in_attract
            << " HighlightInitials='" << g_uiCtx.highlight_initials << "'";
        hsc::Logger::Instance().Info(oss.str());
    }

    g_workerThread = std::thread(WorkerLoop);

    g_onGameStartId = g_msgApi->GetMsgID(VPXPI_NAMESPACE, VPXPI_EVT_ON_GAME_START);
    g_hasOnGameStartId = true;
    g_onGameEndId = g_msgApi->GetMsgID(VPXPI_NAMESPACE, VPXPI_EVT_ON_GAME_END);
    g_hasOnGameEndId = true;
    g_msgApi->SubscribeMsg(g_endpointId, g_onGameStartId, OnGameStart, nullptr);
    g_msgApi->SubscribeMsg(g_endpointId, g_onGameEndId, OnGameEnd, nullptr);

    g_getControllersId = g_msgApi->GetMsgID(CTLPI_NAMESPACE, CTLPI_CONTROLLERS_GET_MSG);
    g_hasGetControllersId = true;
    g_onControllersChgId = g_msgApi->GetMsgID(CTLPI_NAMESPACE, CTLPI_CONTROLLERS_ON_CHG_MSG);
    g_hasOnControllersChgId = true;
    g_msgApi->SubscribeMsg(g_endpointId, g_onControllersChgId, OnControllersChanged, nullptr);
}

MSGPI_EXPORT void MSGPIAPI HighScoreCardsPluginUnload() {
    hsc::Logger::Instance().Info("=== HighScoreCardsPluginUnload ===");
    g_uiCtx.settings_initialized.store(false);
    g_batchCancel.store(true);
    g_unloading.store(true);
    g_workerCv.notify_all();

    if (g_batchThread.joinable()) {
        g_batchThread.join();
    }
    g_uiCtx.batch_running.store(false);

    if (g_workerThread.joinable()) {
        g_workerThread.join();
    }

    {
        std::string save_err;
        g_stateCache.SaveIfDirty(save_err);
    }

    if (g_msgApi) {
        if (g_hasOnControllersChgId) {
            g_msgApi->UnsubscribeMsg(g_onControllersChgId, OnControllersChanged, nullptr);
            g_msgApi->ReleaseMsgID(g_onControllersChgId);
            g_hasOnControllersChgId = false;
        }
        if (g_hasGetControllersId) {
            g_msgApi->ReleaseMsgID(g_getControllersId);
            g_hasGetControllersId = false;
        }
        if (g_hasOnGameStartId) {
            g_msgApi->UnsubscribeMsg(g_onGameStartId, OnGameStart, nullptr);
            g_msgApi->ReleaseMsgID(g_onGameStartId);
            g_hasOnGameStartId = false;
        }
        if (g_hasOnGameEndId) {
            g_msgApi->UnsubscribeMsg(g_onGameEndId, OnGameEnd, nullptr);
            g_msgApi->ReleaseMsgID(g_onGameEndId);
            g_hasOnGameEndId = false;
        }

        // Flush any queued RunOnMainThread callbacks before unregistering sheet / releasing APIs
        g_msgApi->FlushPendingCallbacks(g_endpointId);
    }

    if (g_pagedUiApi && g_sheetRegistered) {
        g_pagedUiApi->UnregisterSheet(g_endpointId, "settings");
        g_sheetRegistered = false;
    }

    hsc::Logger::Instance().Shutdown();
    g_pagedUiApi = nullptr;
    g_loggingApi = nullptr;
    g_vpxApi = nullptr;
    g_msgApi = nullptr;
}
