#pragma once

#include "hsc/types.h"
#include "plugins/PagedUIPlugin.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace hsc_plugin {

// Shared state and callbacks bridging PagedUIPlugin.h callbacks with the plugin runtime.
// Designed to be completely decoupled from VPX globals so menu construction can be unit-tested.
struct PagedUiContext {
    // Context mode (true when a .vpx table is loaded, false in Frontend shell)
    std::atomic<bool> in_game{false};
    std::atomic<bool> batch_running{false};
    std::atomic<bool> settings_initialized{false};
    // Auto-detected active Frontend layout orientation (false = Portrait/Cabinet, true = Landscape/Desktop/VR)
    std::atomic<bool> is_landscape_layout{false};
    // True when a central PinMAME NVRAM folder (PinMAMEPath or VPinMAME Registry) is configured
    std::atomic<bool> central_nvram_detected{false};

    // Host-persisted settings backing storage (accessed on API thread and under mutex for worker snapshots)
    mutable std::mutex mutex;
    int style = 0;                // 0 = FloatingHUD, 1 = TranslucentDMD
    int background_opacity = 65;  // 0..100
    int pos_x = 50;               // 0..100 (%) Portrait horizontal center (50 = centered)
    int pos_y = 50;               // 0..100 (%) Portrait vertical center (50 = centered)
    int scale = 140;              // 10..200 (%) Portrait uniform scale (200 = full 9:16 width)
    int landscape_pos_x = 50;     // 0..100 (%) Landscape horizontal center (50 = centered)
    int landscape_pos_y = 38;     // 0..100 (%) Landscape vertical center (38 = playfield above wheel)
    int landscape_scale = 95;     // 10..200 (%) Landscape uniform scale (95 = fits 21:9 playfield strip)
    int show_in_attract = 1;      // 0/1
    int enable_for_table = 1;     // 0/1 (per-table override)
    std::string highlight_initials;

    // Dynamic strings owned by this context so const char* pointers remain valid during enumeration
    std::string active_table_name;
    std::string active_layout_summary;
    std::string batch_progress_text;
    std::string last_batch_summary;

    // Enumeration-local cached strings (refreshed inside GetItems under API thread)
    std::string banner_buf;
    std::string layout_info_buf;
    std::string progress_buf;
    std::string summary_buf;
    std::string highlight_buf;
    std::string central_nvram_buf;

    // Action / change hooks wired by plugin_main.cpp (nullable for unit tests)
    std::function<void()> on_appearance_changed;
    std::function<void(bool enabled)> on_enable_for_table_changed;
    std::function<void(hsc::ThemeSyncScope scope)> on_layout_changed;
    std::function<void()> on_regen_missing_only;
    std::function<void()> on_batch_regen_all;
    std::function<void()> on_cancel_batch;
    std::function<void()> on_regen_table_now;
};

// Builds a PagedUISheetDef (`id="settings"`, `isRoot=1`) backed by `ctx`.
PagedUISheetDef MakeHighScoreCardsSheetDef(PagedUiContext* ctx);

} // namespace hsc_plugin
