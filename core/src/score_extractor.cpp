#include "hsc/score_extractor.h"

#include "hsc/nvram_extractor.h"
#include "hsc/vpreg_extractor.h"

#include <algorithm>
#include <regex>
#include <vector>

namespace hsc {

ExtractionResult ExtractTableHighScores(
    const std::filesystem::path& table_dir,
    const MemmapLoader& loader,
    const std::string& preferred_rom)
{
    const std::string table_name = table_dir.filename().string();

    // 1. Primary: PinMAME NVRAM under <TableDir>/pinmame/nvram
    ExtractionResult nv_res = ExtractPinMameFromTableDir(table_dir, loader, preferred_rom);
    if (nv_res.Ok()) {
        return nv_res;
    }

    // 2. Fallback: <TableDir>\user\VPReg.ini
    const std::filesystem::path vpreg_path = table_dir / "user" / "VPReg.ini";
    std::error_code ec;
    if (std::filesystem::is_regular_file(vpreg_path, ec)) {
        HighScoreData vp_data;
        std::string vp_detail;
        const ExtractionStatus vp_st = ExtractVPRegIni(vpreg_path, table_name, vp_data, vp_detail);
        if (vp_st == ExtractionStatus::Ok) {
            ExtractionResult res;
            res.status = ExtractionStatus::Ok;
            res.data = std::move(vp_data);
            res.source_file = vpreg_path;
            res.detail = vp_detail;
            return res;
        }
        // If there was no .nv at all, surface the VPReg status/detail
        if (nv_res.status == ExtractionStatus::SkippedNoSource) {
            ExtractionResult res;
            res.status = vp_st;
            res.source_file = vpreg_path;
            res.detail = vp_detail;
            return res;
        }
    }

    return nv_res;
}

std::filesystem::path FindDefaultMemmapsDir(const std::filesystem::path& vpx_root) {
    std::error_code ec;
    if (!std::filesystem::is_directory(vpx_root, ec)) {
        return {};
    }

    struct BuildEntry {
        std::vector<int> ver;
        long long rev = 0;
        std::filesystem::path memmaps;
    };

    std::vector<BuildEntry> builds;
    const std::regex pat(R"(^VPinballX-(\d+(?:\.\d+){1,3})-(\d+)-)");

    for (const auto& entry : std::filesystem::directory_iterator(vpx_root, ec)) {
        if (!entry.is_directory(ec)) continue;
        const std::string name = entry.path().filename().string();
        std::smatch m;
        if (!std::regex_search(name, m, pat)) continue;

        const auto exe = entry.path() / "VPinballX_BGFX64.exe";
        const auto mm = entry.path() / "plugins" / "pinmame" / "memmaps";
        if (!std::filesystem::is_regular_file(exe, ec) ||
            !std::filesystem::is_regular_file(mm / "index.json", ec)) {
            continue;
        }

        BuildEntry be;
        const std::string vstr = m[1].str();
        size_t pos = 0;
        while (pos < vstr.size()) {
            const size_t dot = vstr.find('.', pos);
            const std::string part = vstr.substr(pos, dot == std::string::npos ? std::string::npos : dot - pos);
            be.ver.push_back(std::stoi(part));
            if (dot == std::string::npos) break;
            pos = dot + 1;
        }
        while (be.ver.size() < 4) be.ver.push_back(0);
        be.rev = std::stoll(m[2].str());
        be.memmaps = mm;
        builds.push_back(std::move(be));
    }

    if (builds.empty()) return {};

    std::sort(builds.begin(), builds.end(), [](const BuildEntry& a, const BuildEntry& b) {
        if (a.ver != b.ver) return a.ver > b.ver;
        return a.rev > b.rev;
    });

    return builds.front().memmaps;
}

} // namespace hsc
