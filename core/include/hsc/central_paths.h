#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace hsc {

struct CentralScorePaths {
    std::vector<std::filesystem::path> nvram_dirs;
    std::string nvram_source_desc;
    std::filesystem::path vpreg_path;

    bool HasCentralNvram() const { return !nvram_dirs.empty(); }
};

enum class RegistryHive {
    CurrentUser,
    ClassesRoot
};

// Injectable Windows Registry query seam so central PinMAME registry fallback
// can be unit-tested deterministically without touching the real Registry.
// wow64_flag: 0 (default), 64 (KEY_WOW64_64KEY), or 32 (KEY_WOW64_32KEY).
using RegistryStringReaderFn = std::function<std::wstring(
    RegistryHive hive,
    const wchar_t* subkey,
    const wchar_t* value_name,
    int wow64_view)>;

// Reads `PinMAMEPath` from a specific plugin section (e.g. "Plugin.PinMAME" or "Plugin.VPMU")
// inside a VPX INI file (VPinballX.ini or table override .ini).
std::filesystem::path ReadPluginPinMamePathFromIni(
    const std::filesystem::path& ini_path,
    std::string_view plugin_section);

// Reads [Plugin.PinMAME] PinMAMEPath from a VPX INI file (VPinballX.ini or table override .ini).
std::filesystem::path ReadPinMamePathFromIni(const std::filesystem::path& ini_path);

// Resolves central PinMAME / VPMU NVRAM directories and central VPReg.ini matching VPX 10.9's
// PinMAMEPlugin.cpp, VPMU, and FileLocator.cpp precedence:
//   1. [Plugin.PinMAME] PinMAMEPath and [Plugin.VPMU] PinMAMEPath from table override .ini
//      (if table_dir provided) or VPinballX.ini -> <PinMAMEPath>\nvram (deduplicated)
//   2. If [Plugin.PinMAME] PinMAMEPath is empty (Windows): Visual PinMAME Registry fallback
//      (HKCU\Software\Freeware\Visual PinMame\globals\nvram_directory, else VPinMAME install/rompath parent + \nvram)
//   3. Central / AppOnly VPReg.ini fallback: <vpx_app_dir>\user\VPReg.ini
// Pass `registry_override` in unit tests to bypass live Windows Registry reads.
// Set `require_existing_dirs = false` in tests that want to inspect resolved paths even before dirs are created.
CentralScorePaths ResolveCentralScorePaths(
    const std::filesystem::path& vpx_pref_dir,
    const std::filesystem::path& vpx_app_dir,
    const std::filesystem::path& table_dir = {},
    const RegistryStringReaderFn* registry_override = nullptr,
    bool require_existing_dirs = true);

} // namespace hsc
