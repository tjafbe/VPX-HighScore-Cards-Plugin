#include "hsc/central_paths.h"
#include "hsc/path_utf8.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>

#ifdef _WIN32
#include <windows.h>
#endif

namespace hsc {

namespace {

std::string TrimAscii(std::string_view sv) {
    size_t s = 0;
    while (s < sv.size() && std::isspace(static_cast<unsigned char>(sv[s]))) ++s;
    size_t e = sv.size();
    while (e > s && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    return std::string(sv.substr(s, e - s));
}

std::wstring TrimWide(std::wstring_view sv) {
    size_t s = 0;
    while (s < sv.size() && (sv[s] == L' ' || sv[s] == L'\t' || sv[s] == L'\r' || sv[s] == L'\n')) ++s;
    size_t e = sv.size();
    while (e > s && (sv[e - 1] == L' ' || sv[e - 1] == L'\t' || sv[e - 1] == L'\r' || sv[e - 1] == L'\n')) --e;
    return std::wstring(sv.substr(s, e - s));
}

std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

std::string NormalizePathKey(const std::filesystem::path& p) {
    std::error_code ec;
    auto norm = std::filesystem::weakly_canonical(p, ec);
    if (ec || norm.empty()) norm = p.lexically_normal();
    std::string key = PathToUtf8(norm);
    for (char& ch : key) {
        if (ch == '\\') ch = '/';
        else if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    while (key.size() > 1 && key.back() == '/') {
        if (key.size() == 3 && key[1] == ':') break;
        key.pop_back();
    }
    return key;
}

#ifdef _WIN32
// Load advapi32.dll dynamically so plugin-highscorecards64.dll keeps its strict
// KERNEL32.dll-only PE import table (verified by scripts/package_release.ps1).
std::wstring ReadWindowsRegistryStringDynamic(
    RegistryHive hive,
    const wchar_t* subkey,
    const wchar_t* value_name,
    int wow64_view)
{
    if (!subkey) return {};

    using RegOpenKeyExWFn = LSTATUS(WINAPI*)(HKEY, LPCWSTR, DWORD, REGSAM, PHKEY);
    using RegGetValueWFn = LSTATUS(WINAPI*)(HKEY, LPCWSTR, LPCWSTR, DWORD, LPDWORD, PVOID, LPDWORD);
    using RegCloseKeyFn = LSTATUS(WINAPI*)(HKEY);

    HMODULE hAdvapi = LoadLibraryW(L"advapi32.dll");
    if (!hAdvapi) return {};

    auto pRegOpenKeyExW = reinterpret_cast<RegOpenKeyExWFn>(GetProcAddress(hAdvapi, "RegOpenKeyExW"));
    auto pRegGetValueW = reinterpret_cast<RegGetValueWFn>(GetProcAddress(hAdvapi, "RegGetValueW"));
    auto pRegCloseKey = reinterpret_cast<RegCloseKeyFn>(GetProcAddress(hAdvapi, "RegCloseKey"));
    if (!pRegOpenKeyExW || !pRegGetValueW || !pRegCloseKey) {
        FreeLibrary(hAdvapi);
        return {};
    }

    HKEY root = (hive == RegistryHive::ClassesRoot) ? HKEY_CLASSES_ROOT : HKEY_CURRENT_USER;
    REGSAM sam = KEY_QUERY_VALUE;
    if (wow64_view == 64) sam |= KEY_WOW64_64KEY;
    else if (wow64_view == 32) sam |= KEY_WOW64_32KEY;

    HKEY hKey = nullptr;
    if (pRegOpenKeyExW(root, subkey, 0, sam, &hKey) != ERROR_SUCCESS || !hKey) {
        FreeLibrary(hAdvapi);
        return {};
    }

    std::wstring result;
    DWORD bytes = 0;
    constexpr DWORD kFlags = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ;
    LSTATUS st = pRegGetValueW(hKey, nullptr, value_name, kFlags, nullptr, nullptr, &bytes);
    if (st == ERROR_SUCCESS && bytes >= sizeof(wchar_t)) {
        result.resize(bytes / sizeof(wchar_t) + 1, L'\0');
        DWORD buf_bytes = static_cast<DWORD>(result.size() * sizeof(wchar_t));
        st = pRegGetValueW(hKey, nullptr, value_name, kFlags, nullptr, result.data(), &buf_bytes);
        if (st == ERROR_SUCCESS) {
            result.resize(wcsnlen(result.c_str(), result.size()));
        } else {
            result.clear();
        }
    }

    pRegCloseKey(hKey);
    FreeLibrary(hAdvapi);
    return result;
}
#endif

std::vector<std::filesystem::path> SplitSemicolonWidePaths(const std::wstring& raw) {
    std::vector<std::filesystem::path> out;
    size_t start = 0;
    while (start <= raw.size()) {
        const size_t sep = raw.find(L';', start);
        const std::wstring_view part = (sep == std::wstring::npos)
            ? std::wstring_view(raw).substr(start)
            : std::wstring_view(raw).substr(start, sep - start);
        const std::wstring trimmed = TrimWide(part);
        if (!trimmed.empty()) {
            out.emplace_back(trimmed);
        }
        if (sep == std::wstring::npos) break;
        start = sep + 1;
    }
    return out;
}

std::filesystem::path FindTableOverrideIni(const std::filesystem::path& table_dir) {
    std::error_code ec;
    if (table_dir.empty() || !std::filesystem::is_directory(table_dir, ec)) return {};
    for (const auto& entry : std::filesystem::directory_iterator(table_dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = ToLowerAscii(PathToUtf8(entry.path().extension()));
        if (ext == ".vpx" || ext == ".vpz") {
            auto ini = entry.path();
            ini.replace_extension(".ini");
            if (std::filesystem::is_regular_file(ini, ec)) {
                return ini;
            }
        }
    }
    auto folder_ini = table_dir / (table_dir.filename().wstring() + L".ini");
    if (std::filesystem::is_regular_file(folder_ini, ec)) {
        return folder_ini;
    }
    return {};
}

} // namespace

std::filesystem::path ReadPluginPinMamePathFromIni(
    const std::filesystem::path& ini_path,
    std::string_view plugin_section)
{
    std::error_code ec;
    if (ini_path.empty() || plugin_section.empty() || !std::filesystem::is_regular_file(ini_path, ec)) {
        return {};
    }
    std::ifstream ifs(ini_path);
    if (!ifs) return {};

    const std::string target_section = ToLowerAscii(TrimAscii(plugin_section));
    bool in_section = false;
    std::string line;
    bool first_line = true;
    while (std::getline(ifs, line)) {
        if (first_line) {
            first_line = false;
            if (line.size() >= 3 &&
                static_cast<unsigned char>(line[0]) == 0xEF &&
                static_cast<unsigned char>(line[1]) == 0xBB &&
                static_cast<unsigned char>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
        }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = TrimAscii(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        if (t.front() == '[' && t.back() == ']') {
            in_section = (ToLowerAscii(TrimAscii(t.substr(1, t.size() - 2))) == target_section);
            continue;
        }
        if (!in_section) continue;

        const size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = ToLowerAscii(TrimAscii(t.substr(0, eq)));
        if (key == "pinmamepath") {
            const std::string val = TrimAscii(t.substr(eq + 1));
            if (!val.empty()) {
                return PathFromUtf8OrNative(val);
            }
            return {};
        }
    }
    return {};
}

std::filesystem::path ReadPinMamePathFromIni(const std::filesystem::path& ini_path) {
    return ReadPluginPinMamePathFromIni(ini_path, "Plugin.PinMAME");
}

CentralScorePaths ResolveCentralScorePaths(
    const std::filesystem::path& vpx_pref_dir,
    const std::filesystem::path& vpx_app_dir,
    const std::filesystem::path& table_dir,
    const RegistryStringReaderFn* registry_override,
    bool require_existing_dirs)
{
    CentralScorePaths result;
    std::set<std::string> seen;

    auto add_nvram_dir = [&](const std::filesystem::path& dir) {
        if (dir.empty()) return;
        std::error_code ec;
        if (require_existing_dirs && !std::filesystem::is_directory(dir, ec)) return;
        const std::string key = NormalizePathKey(dir);
        if (seen.insert(key).second) {
            result.nvram_dirs.push_back(dir);
        }
    };

    auto append_source_desc = [&](const std::string& label) {
        if (label.empty()) return;
        if (!result.nvram_source_desc.empty()) result.nvram_source_desc += " + ";
        result.nvram_source_desc += label;
    };

    auto resolve_plugin_pinmame_path = [&](std::string_view section_name) -> std::filesystem::path {
        std::filesystem::path p;
        if (!table_dir.empty()) {
            const auto table_ini = FindTableOverrideIni(table_dir);
            if (!table_ini.empty()) {
                p = ReadPluginPinMamePathFromIni(table_ini, section_name);
            }
        }
        if (p.empty() && !vpx_pref_dir.empty()) {
            p = ReadPluginPinMamePathFromIni(vpx_pref_dir / "VPinballX.ini", section_name);
        }
        if (p.empty() && !vpx_app_dir.empty()) {
            p = ReadPluginPinMamePathFromIni(vpx_app_dir / "VPinballX.ini", section_name);
        }
        return p;
    };

    // 1. Check [Plugin.PinMAME] PinMAMEPath and [Plugin.VPMU] PinMAMEPath
    //    (table override .ini first, then global VPinballX.ini)
    const std::filesystem::path pinmame_path = resolve_plugin_pinmame_path("Plugin.PinMAME");
    const std::filesystem::path vpmu_path = resolve_plugin_pinmame_path("Plugin.VPMU");

    if (!pinmame_path.empty()) {
        const size_t before = result.nvram_dirs.size();
        add_nvram_dir(pinmame_path / "nvram");
        if (result.nvram_dirs.size() > before) {
            append_source_desc("PinMAMEPath");
        }
    }
    if (!vpmu_path.empty()) {
        const size_t before = result.nvram_dirs.size();
        add_nvram_dir(vpmu_path / "nvram");
        if (result.nvram_dirs.size() > before) {
            append_source_desc("VPMU PinMAMEPath");
        }
    }

    if (pinmame_path.empty()) {
        // 2. Fallback to Visual PinMAME Windows Registry folders (matches VPX PinMAMEPlugin.cpp & VPMU)
        const size_t before_reg = result.nvram_dirs.size();
        auto read_reg = [&](RegistryHive hive, const wchar_t* subkey, const wchar_t* name, int view) -> std::wstring {
            if (registry_override && *registry_override) {
                return (*registry_override)(hive, subkey, name, view);
            }
#ifdef _WIN32
            return ReadWindowsRegistryStringDynamic(hive, subkey, name, view);
#else
            (void)hive; (void)subkey; (void)name; (void)view;
            return {};
#endif
        };

        const std::wstring nv_reg = read_reg(
            RegistryHive::CurrentUser,
            L"Software\\Freeware\\Visual PinMame\\globals",
            L"nvram_directory",
            0);
        for (const auto& dir : SplitSemicolonWidePaths(nv_reg)) {
            add_nvram_dir(dir);
        }

        if (result.nvram_dirs.size() == before_reg) {
            // Check registered VPinMAME COM DLL install path (any bitness)
            std::filesystem::path install_root;
            for (int view : { 0, 64, 32 }) {
                const std::wstring dll_str = read_reg(
                    RegistryHive::ClassesRoot,
                    L"CLSID\\{F389C8B7-144F-4C63-A2E3-246D168F9D39}\\InprocServer32",
                    nullptr,
                    view);
                if (!dll_str.empty()) {
                    const std::filesystem::path dll_path(dll_str);
                    std::error_code ec;
                    if (!require_existing_dirs || std::filesystem::is_regular_file(dll_path, ec)) {
                        install_root = dll_path.parent_path();
                        break;
                    }
                }
            }
            if (install_root.empty()) {
                // Fallback: parent of first rompath entry (mirrors VPX PinMAMEPlugin.cpp)
                const std::wstring rom_reg = read_reg(
                    RegistryHive::CurrentUser,
                    L"Software\\Freeware\\Visual PinMame\\globals",
                    L"rompath",
                    0);
                const auto rom_dirs = SplitSemicolonWidePaths(rom_reg);
                if (!rom_dirs.empty()) {
                    const auto norm = rom_dirs.front().lexically_normal();
                    install_root = (norm.has_filename() ? norm : norm.parent_path()).parent_path();
                }
            }
            if (!install_root.empty()) {
                add_nvram_dir(install_root / "nvram");
            }
        }

        if (result.nvram_dirs.size() > before_reg) {
            append_source_desc("Windows Registry (Visual PinMAME)");
        }
    }

    // 3. Central / AppOnly VPReg.ini candidate (<VPXAppDir>\user\VPReg.ini)
    if (!vpx_app_dir.empty()) {
        const auto candidate = vpx_app_dir / "user" / "VPReg.ini";
        std::error_code ec;
        if (!require_existing_dirs || std::filesystem::is_regular_file(candidate, ec)) {
            result.vpreg_path = candidate;
        }
    }

    return result;
}

} // namespace hsc
