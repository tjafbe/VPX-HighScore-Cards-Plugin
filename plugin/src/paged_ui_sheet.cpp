#include "paged_ui_sheet.h"

#include <algorithm>
#include <cstring>

namespace hsc_plugin {

namespace {

constexpr const char* kPageRootId = "root";
static const char* kStyleLabels[] = { "FloatingHUD", "TranslucentDMD" };

// --- Property Getters / Setters ---

int MSGPIAPI GetStyle(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    std::lock_guard<std::mutex> lock(c->mutex);
    return c->style;
}

void MSGPIAPI SetStyle(void* ctx, int val) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    const int clamped = (val == 1) ? 1 : 0;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        changed = (c->style != clamped);
        c->style = clamped;
    }
    if (changed && c->settings_initialized.load() && c->on_appearance_changed) {
        c->on_appearance_changed();
    }
}

int MSGPIAPI GetBackgroundOpacity(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    std::lock_guard<std::mutex> lock(c->mutex);
    return c->background_opacity;
}

void MSGPIAPI SetBackgroundOpacity(void* ctx, int val) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    const int clamped = std::clamp(val, 0, 100);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        changed = (c->background_opacity != clamped);
        c->background_opacity = clamped;
    }
    if (changed && c->settings_initialized.load() && c->on_appearance_changed) {
        c->on_appearance_changed();
    }
}

const char* MSGPIAPI GetHighlightInitials(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    std::lock_guard<std::mutex> lock(c->mutex);
    c->highlight_buf = c->highlight_initials;
    return c->highlight_buf.c_str();
}

void MSGPIAPI SetHighlightInitials(void* ctx, const char* val) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    const std::string safe = (val != nullptr) ? std::string(val) : std::string();
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        changed = (c->highlight_initials != safe);
        c->highlight_initials = safe;
    }
    if (changed && c->settings_initialized.load() && c->on_appearance_changed) {
        c->on_appearance_changed();
    }
}

int MSGPIAPI GetEnableForTable(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    std::lock_guard<std::mutex> lock(c->mutex);
    return c->enable_for_table;
}

void MSGPIAPI SetEnableForTable(void* ctx, int val) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    const int b = val ? 1 : 0;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        changed = (c->enable_for_table != b);
        c->enable_for_table = b;
    }
    if (changed && c->settings_initialized.load() && c->on_enable_for_table_changed) {
        c->on_enable_for_table_changed(b != 0);
    }
}

int MSGPIAPI GetPosX(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    std::lock_guard<std::mutex> lock(c->mutex);
    return c->pos_x;
}

void MSGPIAPI SetPosX(void* ctx, int val) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    const int clamped = std::clamp(val, 0, 100);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        changed = (c->pos_x != clamped);
        c->pos_x = clamped;
    }
    if (changed && c->settings_initialized.load() && c->on_layout_changed) {
        c->on_layout_changed(hsc::ThemeSyncScope::Portrait);
    }
}

int MSGPIAPI GetPosY(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    std::lock_guard<std::mutex> lock(c->mutex);
    return c->pos_y;
}

void MSGPIAPI SetPosY(void* ctx, int val) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    const int clamped = std::clamp(val, 0, 100);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        changed = (c->pos_y != clamped);
        c->pos_y = clamped;
    }
    if (changed && c->settings_initialized.load() && c->on_layout_changed) {
        c->on_layout_changed(hsc::ThemeSyncScope::Portrait);
    }
}

int MSGPIAPI GetScale(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    std::lock_guard<std::mutex> lock(c->mutex);
    return c->scale;
}

void MSGPIAPI SetScale(void* ctx, int val) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    const int clamped = std::clamp(val, 10, 200);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        changed = (c->scale != clamped);
        c->scale = clamped;
    }
    if (changed && c->settings_initialized.load() && c->on_layout_changed) {
        c->on_layout_changed(hsc::ThemeSyncScope::Portrait);
    }
}

int MSGPIAPI GetLandscapePosX(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    std::lock_guard<std::mutex> lock(c->mutex);
    return c->landscape_pos_x;
}

void MSGPIAPI SetLandscapePosX(void* ctx, int val) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    const int clamped = std::clamp(val, 0, 100);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        changed = (c->landscape_pos_x != clamped);
        c->landscape_pos_x = clamped;
    }
    if (changed && c->settings_initialized.load() && c->on_layout_changed) {
        c->on_layout_changed(hsc::ThemeSyncScope::Landscape);
    }
}

int MSGPIAPI GetLandscapePosY(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    std::lock_guard<std::mutex> lock(c->mutex);
    return c->landscape_pos_y;
}

void MSGPIAPI SetLandscapePosY(void* ctx, int val) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    const int clamped = std::clamp(val, 0, 100);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        changed = (c->landscape_pos_y != clamped);
        c->landscape_pos_y = clamped;
    }
    if (changed && c->settings_initialized.load() && c->on_layout_changed) {
        c->on_layout_changed(hsc::ThemeSyncScope::Landscape);
    }
}

int MSGPIAPI GetLandscapeScale(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    std::lock_guard<std::mutex> lock(c->mutex);
    return c->landscape_scale;
}

void MSGPIAPI SetLandscapeScale(void* ctx, int val) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    const int clamped = std::clamp(val, 10, 200);
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        changed = (c->landscape_scale != clamped);
        c->landscape_scale = clamped;
    }
    if (changed && c->settings_initialized.load() && c->on_layout_changed) {
        c->on_layout_changed(hsc::ThemeSyncScope::Landscape);
    }
}

int MSGPIAPI GetShowInAttract(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    std::lock_guard<std::mutex> lock(c->mutex);
    return c->show_in_attract;
}

void MSGPIAPI SetShowInAttract(void* ctx, int val) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    const int b = val ? 1 : 0;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        changed = (c->show_in_attract != b);
        c->show_in_attract = b;
    }
    if (changed && c->settings_initialized.load() && c->on_layout_changed) {
        c->on_layout_changed(hsc::ThemeSyncScope::Attract);
    }
}

// --- Action Callbacks ---

void MSGPIAPI ActionRegenMissing(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    if (c->on_regen_missing_only) c->on_regen_missing_only();
}

void MSGPIAPI ActionBatchAll(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    if (c->on_batch_regen_all) c->on_batch_regen_all();
}

void MSGPIAPI ActionCancelBatch(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    if (c->on_cancel_batch) c->on_cancel_batch();
}

void MSGPIAPI ActionRegenTableNow(void* ctx) {
    auto* c = static_cast<PagedUiContext*>(ctx);
    if (c->on_regen_table_now) c->on_regen_table_now();
}

// --- Item Builders ---

PagedUIItemDef MakeHeader(const char* id, const char* label) {
    PagedUIItemDef item{};
    item.type = PAGEDUI_ITEM_HEADER;
    item.id = id;
    item.label = label;
    return item;
}

PagedUIItemDef MakeInfo(const char* id, const char* text) {
    PagedUIItemDef item{};
    item.type = PAGEDUI_ITEM_INFO;
    item.id = id;
    item.label = text;
    return item;
}

PagedUIItemDef MakeAction(void* ctx, const char* id, const char* label, const char* tooltip, void(MSGPIAPI* fn)(void*)) {
    PagedUIItemDef item{};
    item.type = PAGEDUI_ITEM_ACTION;
    item.id = id;
    item.label = label;
    item.tooltip = tooltip;
    item.context = ctx;
    item.action.Run = fn;
    return item;
}

PagedUIItemDef MakeStyleItem(void* ctx) {
    PagedUIItemDef item{};
    item.type = PAGEDUI_ITEM_ENUM;
    item.id = "Style";
    item.label = "Card Style";
    item.tooltip = "Visual style for HighScore overlay cards (FloatingHUD or TranslucentDMD).";
    item.flags = 0;
    item.storage = PAGEDUI_STORAGE_HOST;
    item.context = ctx;
    item.enumProp.minVal = 0;
    item.enumProp.nValues = 2;
    item.enumProp.values = kStyleLabels;
    item.enumProp.defVal = 0;
    item.enumProp.Get = GetStyle;
    item.enumProp.Set = SetStyle;
    return item;
}

PagedUIItemDef MakeOpacityItem(void* ctx) {
    PagedUIItemDef item{};
    item.type = PAGEDUI_ITEM_INT;
    item.id = "BackgroundOpacity";
    item.label = "Background Opacity";
    item.tooltip = "Backdrop scrim/glass opacity (0% = floating text/LEDs, 100% = solid backdrop).";
    item.flags = 0;
    item.storage = PAGEDUI_STORAGE_HOST;
    item.context = ctx;
    item.intProp.minVal = 0;
    item.intProp.maxVal = 100;
    item.intProp.defVal = 65;
    item.intProp.format = "%d%%";
    item.intProp.Get = GetBackgroundOpacity;
    item.intProp.Set = SetBackgroundOpacity;
    return item;
}

PagedUIItemDef MakeHighlightItem(void* ctx) {
    PagedUIItemDef item{};
    item.type = PAGEDUI_ITEM_STRING;
    item.id = "HighlightInitials";
    item.label = "Highlight Initials";
    item.tooltip = "Optional comma-separated initials to highlight (e.g. ACE). Empty disables highlighting.";
    item.flags = 0;
    item.storage = PAGEDUI_STORAGE_HOST;
    item.context = ctx;
    item.stringProp.defVal = "";
    item.stringProp.Get = GetHighlightInitials;
    item.stringProp.Set = SetHighlightInitials;
    return item;
}

PagedUIItemDef MakeEnableForTableItem(void* ctx, bool hidden) {
    PagedUIItemDef item{};
    item.type = PAGEDUI_ITEM_BOOL;
    item.id = "EnableForTable";
    item.label = "Enable Card For This Table";
    item.tooltip = "When OFF, skips card generation and auto-removes this table's HighScore card on exit. Re-enabling regenerates it automatically.";
    item.flags = hidden ? PAGEDUI_ITEMF_HIDDEN : 0u;
    item.storage = PAGEDUI_STORAGE_HOST;
    item.context = ctx;
    item.boolProp.defVal = 1;
    item.boolProp.Get = GetEnableForTable;
    item.boolProp.Set = SetEnableForTable;
    return item;
}

void AppendGlobalLayoutItems(PagedUiContext* c, std::vector<PagedUIItemDef>& out) {
    const bool is_landscape = c->is_landscape_layout.load();
    std::string active_summary;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        active_summary = c->active_layout_summary;
    }
    if (active_summary.empty()) {
        active_summary = is_landscape ? "Landscape" : "Portrait";
    }

    c->layout_info_buf =
        "Active layout: " + active_summary +
        ". Position and Scale sliders update this layout orientation only (leaving the other orientation untouched). "
        "Changes require restarting the Frontend (or exiting a table) to take effect. 50% / 50% centers the card.";
    out.push_back(MakeInfo("info_layout_restart", c->layout_info_buf.c_str()));

    const unsigned int portrait_flags = PAGEDUI_ITEMF_GLOBAL_ONLY | (is_landscape ? PAGEDUI_ITEMF_HIDDEN : 0u);
    const unsigned int landscape_flags = PAGEDUI_ITEMF_GLOBAL_ONLY | (is_landscape ? 0u : PAGEDUI_ITEMF_HIDDEN);

    // Portrait layout keys (Cabinet 9:16) — visible in Portrait, hidden in Landscape to preserve host storage.
    {
        PagedUIItemDef item{};
        item.type = PAGEDUI_ITEM_INT;
        item.id = "PosX";
        item.label = "Card Center X";
        item.tooltip = "Horizontal center of the HighScore card for portrait layout (0% - 100%; 50% = dead center). Requires restarting the Frontend.";
        item.flags = portrait_flags;
        item.storage = PAGEDUI_STORAGE_HOST;
        item.context = c;
        item.intProp.minVal = 0;
        item.intProp.maxVal = 100;
        item.intProp.defVal = 50;
        item.intProp.format = "%d%%";
        item.intProp.Get = GetPosX;
        item.intProp.Set = SetPosX;
        out.push_back(item);
    }
    {
        PagedUIItemDef item{};
        item.type = PAGEDUI_ITEM_INT;
        item.id = "PosY";
        item.label = "Card Center Y";
        item.tooltip = "Vertical center of the HighScore card for portrait layout (0% - 100%; 50% = dead center). Requires restarting the Frontend.";
        item.flags = portrait_flags;
        item.storage = PAGEDUI_STORAGE_HOST;
        item.context = c;
        item.intProp.minVal = 0;
        item.intProp.maxVal = 100;
        item.intProp.defVal = 50;
        item.intProp.format = "%d%%";
        item.intProp.Get = GetPosY;
        item.intProp.Set = SetPosY;
        out.push_back(item);
    }
    {
        PagedUIItemDef item{};
        item.type = PAGEDUI_ITEM_INT;
        item.id = "Scale";
        item.label = "Card Scale";
        item.tooltip = "Uniform card size for portrait layout (10% - 200%; 140% default, 200% = full playfield width). Requires restarting the Frontend.";
        item.flags = portrait_flags;
        item.storage = PAGEDUI_STORAGE_HOST;
        item.context = c;
        item.intProp.minVal = 10;
        item.intProp.maxVal = 200;
        item.intProp.defVal = 140;
        item.intProp.format = "%d%%";
        item.intProp.Get = GetScale;
        item.intProp.Set = SetScale;
        out.push_back(item);
    }

    // Landscape layout keys (Desktop & VR 16:9 / 21:9) — visible in Landscape, hidden in Portrait to preserve host storage.
    {
        PagedUIItemDef item{};
        item.type = PAGEDUI_ITEM_INT;
        item.id = "LandscapePosX";
        item.label = "Card Center X";
        item.tooltip = "Horizontal center of the HighScore card for landscape layout (0% - 100%; 50% = dead center). Requires restarting the Frontend.";
        item.flags = landscape_flags;
        item.storage = PAGEDUI_STORAGE_HOST;
        item.context = c;
        item.intProp.minVal = 0;
        item.intProp.maxVal = 100;
        item.intProp.defVal = 50;
        item.intProp.format = "%d%%";
        item.intProp.Get = GetLandscapePosX;
        item.intProp.Set = SetLandscapePosX;
        out.push_back(item);
    }
    {
        PagedUIItemDef item{};
        item.type = PAGEDUI_ITEM_INT;
        item.id = "LandscapePosY";
        item.label = "Card Center Y";
        item.tooltip = "Vertical center of the HighScore card for landscape layout (0% - 100%; 38% default centers above the wheel). Requires restarting the Frontend.";
        item.flags = landscape_flags;
        item.storage = PAGEDUI_STORAGE_HOST;
        item.context = c;
        item.intProp.minVal = 0;
        item.intProp.maxVal = 100;
        item.intProp.defVal = 38;
        item.intProp.format = "%d%%";
        item.intProp.Get = GetLandscapePosY;
        item.intProp.Set = SetLandscapePosY;
        out.push_back(item);
    }
    {
        PagedUIItemDef item{};
        item.type = PAGEDUI_ITEM_INT;
        item.id = "LandscapeScale";
        item.label = "Card Scale";
        item.tooltip = "Uniform card size for landscape layout (10% - 200%; 95% default fits inside the 21:9 center playfield strip). Requires restarting the Frontend.";
        item.flags = landscape_flags;
        item.storage = PAGEDUI_STORAGE_HOST;
        item.context = c;
        item.intProp.minVal = 10;
        item.intProp.maxVal = 200;
        item.intProp.defVal = 95;
        item.intProp.format = "%d%%";
        item.intProp.Get = GetLandscapeScale;
        item.intProp.Set = SetLandscapeScale;
        out.push_back(item);
    }

    {
        PagedUIItemDef item{};
        item.type = PAGEDUI_ITEM_BOOL;
        item.id = "ShowInAttract";
        item.label = "Show in Attract Mode";
        item.tooltip = "Display HighScore cards during Frontend Jukebox / Attract mode (updates attract setting only without overwriting layout positions). Requires restarting the Frontend.";
        item.flags = PAGEDUI_ITEMF_GLOBAL_ONLY;
        item.storage = PAGEDUI_STORAGE_HOST;
        item.context = c;
        item.boolProp.defVal = 1;
        item.boolProp.Get = GetShowInAttract;
        item.boolProp.Set = SetShowInAttract;
        out.push_back(item);
    }
}

std::vector<PagedUIItemDef> BuildPageItems(PagedUiContext* c, const char* page_id) {
    std::vector<PagedUIItemDef> items;
    if (!c || !page_id) return items;

    const bool in_game = c->in_game.load();
    const bool batch_running = c->batch_running.load();

    std::string table_name;
    std::string progress_text;
    std::string summary_text;
    {
        std::lock_guard<std::mutex> lock(c->mutex);
        table_name = c->active_table_name;
        progress_text = c->batch_progress_text;
        summary_text = c->last_batch_summary;
    }

    if (!in_game) {
        // Frontend context: single root page with global defaults, theme-global layout, and library actions.
        if (std::strcmp(page_id, kPageRootId) != 0) return items;

        c->banner_buf = "Global HighScore Cards defaults & frontend theme layout. Global style/opacity changes apply on next game exit or via Batch Regenerate All.";
        items.push_back(MakeInfo("info_banner", c->banner_buf.c_str()));

        items.push_back(MakeHeader("hdr_appearance", "Default Card Appearance"));
        items.push_back(MakeStyleItem(c));
        items.push_back(MakeOpacityItem(c));
        items.push_back(MakeHighlightItem(c));
        // Keep EnableForTable declared (hidden) so host settings persistence knows the key at registration.
        items.push_back(MakeEnableForTableItem(c, /*hidden=*/true));

        items.push_back(MakeHeader("hdr_layout", "Frontend Overlay Layout (Theme-Global)"));
        AppendGlobalLayoutItems(c, items);

        items.push_back(MakeHeader("hdr_actions", "Library Actions"));
        if (c->central_nvram_detected.load()) {
            c->central_nvram_buf =
                "Central PinMAME NVRAM detected: unplayed tables cannot be batch-discovered and will generate cards automatically after you play them once. "
                "Batch actions cover self-contained tables and previously played central-NVRAM tables.";
            items.push_back(MakeInfo("info_central_nvram", c->central_nvram_buf.c_str()));
        }
        if (batch_running) {
            c->progress_buf = progress_text.empty() ? "Batch generation in progress..." : progress_text;
            items.push_back(MakeInfo("info_batch_progress", c->progress_buf.c_str()));
            items.push_back(MakeAction(
                c,
                "act_cancel_batch",
                "Cancel Batch",
                "Stop the running background batch generation cleanly after the current table.",
                ActionCancelBatch));
        } else {
            items.push_back(MakeAction(
                c,
                "act_regen_missing",
                "Regenerate Missing Only",
                "Generates cards only for tables in Frontend.TableFolders that do not yet have a (HighScores) file.",
                ActionRegenMissing));
            items.push_back(MakeAction(
                c,
                "act_batch_all",
                "Batch Regenerate All",
                "WARNING: Overwrites all existing (HighScores) animations across your table library.",
                ActionBatchAll));
            if (!summary_text.empty()) {
                c->summary_buf = summary_text;
                items.push_back(MakeInfo("info_batch_status", c->summary_buf.c_str()));
            }
        }
        return items;
    }

    // In-Game context: single focused page for per-table settings & actions only.
    // Global frontend overlay placement lives exclusively in the Frontend menu.
    if (std::strcmp(page_id, kPageRootId) == 0) {
        c->banner_buf = "Card settings for '" + (table_name.empty() ? std::string("Current Table") : table_name) +
                        "'. Save as Table Override for per-table style/opacity, or Global for defaults. Frontend layout position is configured in the Frontend Plugins menu.";
        items.push_back(MakeInfo("info_banner", c->banner_buf.c_str()));

        items.push_back(MakeHeader("hdr_appearance", "This Table Appearance"));
        items.push_back(MakeEnableForTableItem(c, /*hidden=*/false));
        items.push_back(MakeStyleItem(c));
        items.push_back(MakeOpacityItem(c));
        items.push_back(MakeHighlightItem(c));

        items.push_back(MakeHeader("hdr_actions", "This Table Actions"));
        items.push_back(MakeAction(
            c,
            "act_regen_table",
            "Regenerate This Table Now",
            "Forces immediate re-extraction and rendering for this table (even if scores did not change).",
            ActionRegenTableNow));
        return items;
    }

    return items;
}

// --- PagedUISheetDef Callbacks ---

unsigned int MSGPIAPI SheetGetPageCount(void* /*context*/) {
    return 1u;
}

void MSGPIAPI SheetGetPageInfo(void* context, unsigned int /*pageIndex*/, PagedUIPageInfo* info) {
    if (!info) return;
    auto* c = static_cast<PagedUiContext*>(context);
    const bool in_game = c ? c->in_game.load() : false;

    info->id = kPageRootId;
    info->title = "HighScore Cards";
    info->info = in_game
        ? "Per-table HighScore card settings (save as Table Override or Global)."
        : "Global HighScore Cards defaults, frontend overlay layout & library batch tools.";
}

unsigned int MSGPIAPI SheetGetItemCount(void* context, const char* pageId) {
    auto* c = static_cast<PagedUiContext*>(context);
    return static_cast<unsigned int>(BuildPageItems(c, pageId).size());
}

void MSGPIAPI SheetGetItems(void* context, const char* pageId, PagedUIItemDef* items) {
    auto* c = static_cast<PagedUiContext*>(context);
    if (!items) return;
    const auto built = BuildPageItems(c, pageId);
    for (size_t i = 0; i < built.size(); ++i) {
        items[i] = built[i];
    }
}

} // namespace

PagedUISheetDef MakeHighScoreCardsSheetDef(PagedUiContext* ctx) {
    PagedUISheetDef sheet{};
    sheet.version = 1;
    sheet.id = "settings";
    sheet.name = "HighScore Cards";
    sheet.description = "Animated high score overlay cards for the VPX 10.9 built-in frontend.";
    sheet.context = ctx;
    sheet.GetPageCount = SheetGetPageCount;
    sheet.GetPageInfo = SheetGetPageInfo;
    sheet.GetItemCount = SheetGetItemCount;
    sheet.GetItems = SheetGetItems;
    sheet.BeginEdit = nullptr;
    sheet.CommitEdit = nullptr;
    sheet.EndEdit = nullptr;
    sheet.IsDirty = nullptr;
    sheet.isRoot = 1;
    return sheet;
}

} // namespace hsc_plugin
