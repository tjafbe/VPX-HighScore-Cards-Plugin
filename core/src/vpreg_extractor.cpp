#include "hsc/vpreg_extractor.h"
#include "hsc/path_utf8.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace hsc {

namespace {

std::string TrimAscii(std::string_view sv) {
    size_t s = 0;
    while (s < sv.size() && (std::isspace(static_cast<unsigned char>(sv[s])) || sv[s] == '\0')) ++s;
    size_t e = sv.size();
    while (e > s && (std::isspace(static_cast<unsigned char>(sv[e - 1])) || sv[e - 1] == '\0')) --e;
    return std::string(sv.substr(s, e - s));
}

std::string ToLowerAscii(std::string_view sv) {
    std::string out(sv);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

bool ParseUintDigits(const std::string& s, uint64_t& num) {
    std::string digits;
    digits.reserve(s.size());
    for (char ch : s) {
        if (std::isdigit(static_cast<unsigned char>(ch))) {
            digits.push_back(ch);
        }
    }
    if (digits.empty()) return false;
    try {
        num = std::stoull(digits);
        return true;
    } catch (...) {
        return false;
    }
}

bool IsPlaceholderName(const std::string& name) {
    const std::string t = TrimAscii(name);
    if (t.empty()) return true;
    // Common VPX script blank/placeholder tokens when paired with score == 0
    return (t == "---" || t == "..." || t == "___" || t == "   ");
}

bool IsVPRegScoreKey(const std::string& key_lower) {
    if (key_lower == "grandchampion" || key_lower == "gcscore" || key_lower == "grandchampionscore") {
        return true;
    }
    if (key_lower.rfind("highscore", 0) == 0) {
        const std::string rest = key_lower.substr(9);
        size_t idx_end = 0;
        while (idx_end < rest.size() && std::isdigit(static_cast<unsigned char>(rest[idx_end]))) {
            ++idx_end;
        }
        if (idx_end > 0) {
            const std::string suffix = rest.substr(idx_end);
            return suffix.empty() || suffix == "score";
        }
    }
    return false;
}

} // namespace

VPRegSectionSnapshot SnapshotVPRegSections(const std::filesystem::path& vpreg_path) {
    VPRegSectionSnapshot snap;
    std::error_code ec;
    if (vpreg_path.empty() || !std::filesystem::is_regular_file(vpreg_path, ec)) {
        return snap;
    }
    std::ifstream ifs(vpreg_path);
    if (!ifs) return snap;

    std::map<std::string, std::vector<std::string>> sec_lines;
    std::map<std::string, std::string> sec_orig_names;
    std::map<std::string, bool> sec_has_scores;

    std::string current_sec_lower;
    std::string line;
    bool first_line = true;
    while (std::getline(ifs, line)) {
        if (first_line) {
            first_line = false;
            if (line.size() >= 3 &&
                static_cast<uint8_t>(line[0]) == 0xEF &&
                static_cast<uint8_t>(line[1]) == 0xBB &&
                static_cast<uint8_t>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
        }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = TrimAscii(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;

        if (t.front() == '[' && t.back() == ']') {
            const std::string orig = TrimAscii(t.substr(1, t.size() - 2));
            current_sec_lower = ToLowerAscii(orig);
            if (!current_sec_lower.empty() && sec_orig_names.find(current_sec_lower) == sec_orig_names.end()) {
                sec_orig_names[current_sec_lower] = orig;
            }
            continue;
        }
        if (current_sec_lower.empty()) continue;

        const size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = ToLowerAscii(TrimAscii(t.substr(0, eq)));
        const std::string val = TrimAscii(t.substr(eq + 1));
        sec_lines[current_sec_lower].push_back(key + "=" + val);
        if (IsVPRegScoreKey(key)) {
            uint64_t num = 0;
            if (ParseUintDigits(val, num)) {
                sec_has_scores[current_sec_lower] = true;
            }
        }
    }

    for (auto& [sec_lower, lines] : sec_lines) {
        std::sort(lines.begin(), lines.end());
        VPRegSectionInfo info;
        info.name = sec_orig_names[sec_lower];
        info.has_score_keys = sec_has_scores[sec_lower];
        for (const auto& l : lines) {
            info.body_digest += l;
            info.body_digest.push_back('\n');
        }
        snap.sections[sec_lower] = std::move(info);
    }
    return snap;
}

std::string DiffChangedVPRegSection(
    const VPRegSectionSnapshot& before,
    const VPRegSectionSnapshot& after)
{
    std::vector<std::string> changed_score_sections;
    for (const auto& [sec_lower, info] : after.sections) {
        if (!info.has_score_keys) continue;
        const auto it = before.sections.find(sec_lower);
        if (it == before.sections.end() || it->second.body_digest != info.body_digest) {
            changed_score_sections.push_back(info.name);
        }
    }
    if (changed_score_sections.size() == 1) {
        return changed_score_sections.front();
    }
    return {};
}

ExtractionStatus ExtractVPRegIni(
    const std::filesystem::path& vpreg_path,
    const std::string& table_name,
    HighScoreData& out_data,
    std::string& detail_out,
    const std::string& required_section)
{
    detail_out.clear();
    out_data = {};
    out_data.table_name = table_name;
    out_data.source_type = ScoreSourceType::VPReg;

    std::ifstream ifs(vpreg_path);
    if (!ifs) {
        detail_out = "Unable to open VPReg.ini: " + PathToUtf8(vpreg_path);
        return ExtractionStatus::Error;
    }

    struct Slot {
        uint64_t score = 0;
        bool has_score = false;
        std::string name;
        bool is_gc = false;
    };

    // Map section -> slot_id (0 = GC, 1..N = HighScoreN) -> Slot
    std::map<std::string, std::map<int, Slot>> section_slots;
    std::string current_section;

    std::string line;
    bool first_line = true;
    while (std::getline(ifs, line)) {
        if (first_line) {
            first_line = false;
            // Strip UTF-8 BOM if present
            if (line.size() >= 3 &&
                static_cast<uint8_t>(line[0]) == 0xEF &&
                static_cast<uint8_t>(line[1]) == 0xBB &&
                static_cast<uint8_t>(line[2]) == 0xBF) {
                line.erase(0, 3);
            }
        }
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = TrimAscii(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;

        if (t.front() == '[' && t.back() == ']') {
            current_section = TrimAscii(t.substr(1, t.size() - 2));
            continue;
        }
        const size_t eq = t.find('=');
        if (eq == std::string::npos) continue;

        const std::string key = ToLowerAscii(TrimAscii(t.substr(0, eq)));
        const std::string val = TrimAscii(t.substr(eq + 1));

        if (key == "grandchampion" || key == "gcscore" || key == "grandchampionscore") {
            uint64_t num = 0;
            if (ParseUintDigits(val, num)) {
                auto& s = section_slots[current_section][0];
                s.score = num;
                s.has_score = true;
                s.is_gc = true;
            }
        } else if (key == "grandchampionname" || key == "gcname" || key == "gcinitials" || key == "grandchampioninitials") {
            auto& s = section_slots[current_section][0];
            s.name = val;
            s.is_gc = true;
        } else if (key.rfind("highscore", 0) == 0) {
            const std::string rest = key.substr(9);
            if (rest.empty()) continue;

            size_t idx_end = 0;
            while (idx_end < rest.size() && std::isdigit(static_cast<unsigned char>(rest[idx_end]))) {
                ++idx_end;
            }
            if (idx_end == 0) continue;

            int slot_id = 0;
            try {
                slot_id = std::stoi(rest.substr(0, idx_end));
            } catch (...) {
                continue;
            }
            const std::string suffix = rest.substr(idx_end);
            if (suffix.empty() || suffix == "score") {
                uint64_t num = 0;
                if (ParseUintDigits(val, num)) {
                    auto& s = section_slots[current_section][slot_id];
                    s.score = num;
                    s.has_score = true;
                    if (slot_id == 0) s.is_gc = true;
                }
            } else if (suffix == "name" || suffix == "initials") {
                auto& s = section_slots[current_section][slot_id];
                s.name = val;
                if (slot_id == 0) s.is_gc = true;
            }
        }
    }

    // Choose the section: when `required_section` is specified (shared/central VPReg.ini),
    // strictly match only that section; otherwise choose the section with the most nonzero scores.
    const std::string req_lower = ToLowerAscii(TrimAscii(required_section));
    const std::map<int, Slot>* best_map = nullptr;
    std::string best_section;
    size_t best_nonzero = 0;
    size_t best_total = 0;

    for (const auto& [sec, slots] : section_slots) {
        if (!req_lower.empty() && ToLowerAscii(sec) != req_lower) {
            continue;
        }
        size_t nonzero = 0;
        size_t total = 0;
        for (const auto& [id, sl] : slots) {
            if (!sl.has_score) continue;
            ++total;
            if (sl.score > 0) ++nonzero;
        }
        if (total == 0) continue;
        if (best_map == nullptr || nonzero > best_nonzero || (nonzero == best_nonzero && total > best_total)) {
            best_map = &slots;
            best_section = sec;
            best_nonzero = nonzero;
            best_total = total;
        }
    }

    if (best_map == nullptr || best_total == 0) {
        if (!req_lower.empty()) {
            detail_out = "No HighScore entries found in VPReg.ini section [" + required_section + "]";
        } else {
            detail_out = "No HighScore entries found in VPReg.ini";
        }
        return ExtractionStatus::SkippedNoSource;
    }

    std::vector<HighScoreEntry> entries;
    bool has_nonzero = false;
    for (const auto& [id, sl] : *best_map) {
        if (!sl.has_score) continue;
        if (sl.score > 0) has_nonzero = true;

        HighScoreEntry e;
        e.initials = TrimAscii(sl.name);
        e.score_numeric = sl.score;
        e.score_formatted = FormatScoreWithCommas(sl.score);
        e.is_grand_champion = sl.is_gc;
        entries.push_back(std::move(e));
    }

    // Filter out zero-score placeholder rows when valid nonzero scores exist
    if (has_nonzero) {
        entries.erase(
            std::remove_if(entries.begin(), entries.end(), [](const HighScoreEntry& e) {
                return e.score_numeric == 0;
            }),
            entries.end());
    } else {
        // Even when all scores are zero, strip empty placeholder rows
        entries.erase(
            std::remove_if(entries.begin(), entries.end(), [](const HighScoreEntry& e) {
                return e.score_numeric == 0 && IsPlaceholderName(e.initials);
            }),
            entries.end());
    }

    if (entries.empty()) {
        detail_out = "VPReg.ini contains only blank/zero placeholder rows";
        return ExtractionStatus::SkippedNoSource;
    }

    // Sort descending by numeric score (fixes out-of-order scripts like Darkest Dungeon / John Wick).
    // Keep an explicit Grand Champion at the top if its score is >= the highest score.
    std::stable_sort(entries.begin(), entries.end(), [](const HighScoreEntry& a, const HighScoreEntry& b) {
        if (a.score_numeric != b.score_numeric) return a.score_numeric > b.score_numeric;
        if (a.is_grand_champion != b.is_grand_champion) return a.is_grand_champion;
        return false;
    });

    // Only index 0 may carry Grand Champion styling
    for (size_t i = 1; i < entries.size(); ++i) {
        entries[i].is_grand_champion = false;
    }

    if (entries.size() > 5) entries.resize(5);

    bool any_init = false;
    const bool has_gc = !entries.empty() && entries[0].is_grand_champion;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (!IsPlaceholderName(entries[i].initials)) any_init = true;
        if (entries[i].is_grand_champion) {
            entries[i].label = "Grand Champion";
            entries[i].short_label = "GC";
        } else {
            const size_t rank = has_gc ? i : (i + 1);
            entries[i].label = "High Score #" + std::to_string(rank);
            entries[i].short_label = "#" + std::to_string(rank);
        }
    }

    out_data.vpreg_section = best_section;
    out_data.high_scores = std::move(entries);
    out_data.is_hstd_only = (!out_data.high_scores.empty() && !any_init);
    detail_out = "vpreg:[" + best_section + "]";
    return ExtractionStatus::Ok;
}

} // namespace hsc
