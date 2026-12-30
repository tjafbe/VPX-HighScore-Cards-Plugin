#include "hsc/vpreg_extractor.h"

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

} // namespace

ExtractionStatus ExtractVPRegIni(
    const std::filesystem::path& vpreg_path,
    const std::string& table_name,
    HighScoreData& out_data,
    std::string& detail_out)
{
    detail_out.clear();
    out_data = {};
    out_data.table_name = table_name;
    out_data.source_type = ScoreSourceType::VPReg;

    std::ifstream ifs(vpreg_path);
    if (!ifs) {
        detail_out = "Unable to open VPReg.ini: " + vpreg_path.string();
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

    // Choose the section with the most nonzero score entries (tie-break by total score entries)
    const std::map<int, Slot>* best_map = nullptr;
    std::string best_section;
    size_t best_nonzero = 0;
    size_t best_total = 0;

    for (const auto& [sec, slots] : section_slots) {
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
        detail_out = "No HighScore entries found in VPReg.ini";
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

    out_data.high_scores = std::move(entries);
    out_data.is_hstd_only = (!out_data.high_scores.empty() && !any_init);
    detail_out = "vpreg:[" + best_section + "]";
    return ExtractionStatus::Ok;
}

} // namespace hsc
