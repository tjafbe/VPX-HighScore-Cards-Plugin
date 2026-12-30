#include "hsc/apng_encoder.h"
#include "hsc/atomic_io.h"
#include "hsc/batch_generator.h"
#include "hsc/card_renderer.h"
#include "hsc/content_hash.h"
#include "hsc/memmap_loader.h"
#include "hsc/nvram_extractor.h"
#include "hsc/score_extractor.h"
#include "hsc/state_cache.h"
#include "hsc/theme_yaml_sync.h"
#include "hsc/vpreg_extractor.h"

#include "paged_ui_sheet.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(cond, msg) \
    do { \
        if (!(cond)) { \
            std::cerr << "[FAIL] " << (msg) << " (" << __FILE__ << ":" << __LINE__ << ")\n"; \
            ++g_failures; \
        } else { \
            std::cout << "[PASS] " << (msg) << "\n"; \
        } \
    } while (0)

uint32_t ReadBE32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

struct ApngInspect {
    bool valid_sig = false;
    bool has_ihdr = false;
    bool has_actl = false;
    bool has_idat = false;
    bool has_iend = false;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t actl_frames = 0;
    int fctl_count = 0;
    int fdat_count = 0;
    int subrect_count = 0;
    bool all_blend_src = true;
    bool all_in_bounds = true;
};

ApngInspect InspectApng(const std::vector<uint8_t>& bytes) {
    ApngInspect info;
    const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    info.valid_sig = (bytes.size() >= 8 && std::memcmp(bytes.data(), sig, 8) == 0);
    if (!info.valid_sig) return info;

    size_t pos = 8;
    while (pos + 12 <= bytes.size()) {
        const uint32_t len = ReadBE32(bytes.data() + pos);
        const std::string type(reinterpret_cast<const char*>(bytes.data() + pos + 4), 4);
        const uint8_t* payload = bytes.data() + pos + 8;
        if (pos + 12 + len > bytes.size()) break;

        if (type == "IHDR" && len >= 13) {
            info.has_ihdr = true;
            info.width = ReadBE32(payload);
            info.height = ReadBE32(payload + 4);
        } else if (type == "acTL" && len >= 8) {
            info.has_actl = true;
            info.actl_frames = ReadBE32(payload);
        } else if (type == "fcTL" && len >= 26) {
            ++info.fctl_count;
            const uint32_t fw = ReadBE32(payload + 4);
            const uint32_t fh = ReadBE32(payload + 8);
            const uint32_t fx = ReadBE32(payload + 12);
            const uint32_t fy = ReadBE32(payload + 16);
            const uint8_t blend_op = payload[25];
            if (blend_op != hsc::kApngBlendOpSource) info.all_blend_src = false;
            if (fw < info.width || fh < info.height) ++info.subrect_count;
            if (fx + fw > info.width || fy + fh > info.height) info.all_in_bounds = false;
        } else if (type == "IDAT") {
            info.has_idat = true;
        } else if (type == "fdAT") {
            ++info.fdat_count;
        } else if (type == "IEND") {
            info.has_iend = true;
            break;
        }
        pos += 12 + len;
    }
    return info;
}

void WriteBytes(const std::filesystem::path& p, const std::vector<uint8_t>& bytes) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void WriteText(const std::filesystem::path& p, const std::string& text) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
}

void TestSha256AndContentHash() {
    // Standard FIPS 180-4 test vectors
    CHECK(hsc::Sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
          "SHA-256 empty vector matches NIST");
    CHECK(hsc::Sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "SHA-256 'abc' vector matches NIST");

    const auto d1 = hsc::MakeSyntheticSmokeData("HashTest");
    hsc::RenderSettings s1;
    s1.style = hsc::CardStyle::FloatingHUD;
    s1.background_opacity = 65;
    s1.highlight_initials = " ace , JBL ";

    hsc::RenderSettings s1_equiv = s1;
    s1_equiv.highlight_initials = "JBL,ACE,ace";

    const std::string h1 = hsc::ComputeRenderStateHash(d1, s1);
    const std::string h1_eq = hsc::ComputeRenderStateHash(d1, s1_equiv);
    CHECK(h1.size() == 64 && h1 == h1_eq, "Content hash normalizes HighlightInitials order/case/duplicates");

    hsc::RenderSettings s_style = s1;
    s_style.style = hsc::CardStyle::TranslucentDMD;
    CHECK(hsc::ComputeRenderStateHash(d1, s_style) != h1, "Content hash changes when CardStyle changes");

    hsc::RenderSettings s_op = s1;
    s_op.background_opacity = 70;
    CHECK(hsc::ComputeRenderStateHash(d1, s_op) != h1, "Content hash changes when BackgroundOpacity changes");

    hsc::RenderSettings s_hl = s1;
    s_hl.highlight_initials = "SAM";
    CHECK(hsc::ComputeRenderStateHash(d1, s_hl) != h1, "Content hash changes when HighlightInitials changes");

    CHECK(hsc::ComputeRenderStateHash(d1, s1, "2.0.1") != h1, "Content hash changes when renderer_version changes");

    auto d2 = d1;
    d2.high_scores[0].score_numeric += 100;
    d2.high_scores[0].score_formatted = hsc::FormatScoreWithCommas(d2.high_scores[0].score_numeric);
    CHECK(hsc::ComputeRenderStateHash(d2, s1) != h1, "Content hash changes when score changes");
}

void TestSyntheticNvramDecoderAndMultiNv() {
    const auto tmp = std::filesystem::temp_directory_path() / "hsc_unit_test_nvram";
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);

    const auto mm_dir = tmp / "memmaps";
    const auto assets_dir = tmp / "assets";

    // Platform with single-object memory_layout (like Capcom) and base 0x30000000
    WriteText(mm_dir / "platforms" / "synth_obj.json", R"({
        "endian": "big",
        "memory_layout": { "label": "NVRAM", "address": "0x30000000", "size": "0x100", "type": "nvram" }
    })");

    // Platform with 4-bit low nibble (like Gottlieb 80B)
    WriteText(mm_dir / "platforms" / "synth_nib.json", R"({
        "endian": "big",
        "memory_layout": [
            { "label": "NVRAM", "address": "0x1800", "size": "0x100", "type": "nvram", "nibble": "low" }
        ]
    })");

    // Synthetic map exercising: offsets, int little-endian, bcd unpacked, mask, null:terminate,
    // float scale + units, counter, default_value, and top-5 mode champion cap (6 defined -> 5 extracted)
    WriteText(mm_dir / "maps" / "synth_a.json", R"({
        "_metadata": { "platform": "synth_obj" },
        "high_scores": [
            {
                "label": "Grand Champion",
                "short_label": "GC",
                "initials": { "start": "0x30000000", "length": 6, "encoding": "ch", "null": "terminate", "mask": "0x7F" },
                "score": { "offsets": ["0x30000010", "0x30000012", "0x30000014", "0x30000016"], "encoding": "int", "endian": "little", "scale": 10 }
            },
            {
                "label": "High Score #1",
                "short_label": "1st",
                "initials": { "start": "0x30000020", "length": 3, "encoding": "ch", "default_value": "DEF" },
                "score": { "start": "0x30000024", "length": 4, "encoding": "bcd", "packed": false }
            }
        ],
        "mode_champions": [
            { "label": "Timed Mode", "initials": { "start": "0x30000030", "length": 3, "encoding": "ch" }, "score": { "start": "0x30000034", "length": 2, "encoding": "int", "scale": 0.01, "units": "seconds" } },
            { "label": "Combo Champ", "initials": { "start": "0x30000030", "length": 3, "encoding": "ch" }, "counter": { "start": "0x30000036", "length": 2, "encoding": "int", "suffix": " Combos" } },
            { "label": "Mode 3", "initials": { "start": "0x30000030", "length": 3, "encoding": "ch" } },
            { "label": "Mode 4", "initials": { "start": "0x30000030", "length": 3, "encoding": "ch" } },
            { "label": "Mode 5", "initials": { "start": "0x30000030", "length": 3, "encoding": "ch" } },
            { "label": "Mode 6 Should Cap", "initials": { "start": "0x30000030", "length": 3, "encoding": "ch" } }
        ]
    })");

    // 4-bit nibble map (Gottlieb 80B 2-nibble ASCII + low-nibble BCD)
    WriteText(mm_dir / "maps" / "synth_nib.json", R"({
        "_metadata": { "platform": "synth_nib" },
        "high_scores": [
            {
                "label": "High Score #1",
                "short_label": "1st",
                "initials": { "start": "0x1800", "length": 6, "encoding": "ch", "default": "\u0000\u0000\u0000" },
                "score": { "start": "0x1806", "length": 5, "encoding": "bcd", "scale": 10 }
            }
        ]
    })");

    WriteText(mm_dir / "index.json", R"({
        "synth_a": "maps/synth_a.json",
        "synth_nib": "maps/synth_nib.json"
    })");

    // Alias synth_clone -> synth_a
    WriteText(assets_dir / "rom_aliases.json", R"({
        "aliases": { "synth_clone": "synth_a" }
    })");

    // Custom map with char_map
    WriteText(assets_dir / "custom_maps" / "synth_custom.json", R"({
        "endian": "big",
        "char_map": { "0x11": "A", "0x12": "B", "0x13": "C", "0x4F": " " },
        "high_scores": [
            {
                "label": "High Score #1",
                "initials": { "start": "0x00", "length": 3, "encoding": "ch" },
                "score": { "start": "0x04", "length": 3, "encoding": "bcd" }
            }
        ]
    })");

    hsc::MemmapLoader loader;
    std::string err;
    CHECK(loader.Initialize(mm_dir, assets_dir, err), "MemmapLoader initializes with bundled + aliases + custom_maps");
    CHECK(loader.HasMapForRom("synth_a") && loader.HasMapForRom("synth_clone") && loader.HasMapForRom("synth_custom"),
          "MemmapLoader resolves direct, aliased, and custom ROMs");

    // Test 1: synth_clone (alias -> synth_a)
    {
        std::vector<uint8_t> nv(64, 0);
        // GC initials at 0x00 with high bit set (mask 0x7F) + null terminator + trailing garbage
        nv[0] = 'A' | 0x80; nv[1] = 'C' | 0x80; nv[2] = 'E' | 0x80; nv[3] = 0x00; nv[4] = 'X'; nv[5] = 'Y';
        // GC score at offsets 0x10,12,14,16 little-endian int = 0x000186A0 (100000) * scale 10 = 1,000,000
        nv[0x10] = 0xA0; nv[0x12] = 0x86; nv[0x14] = 0x01; nv[0x16] = 0x00;
        // #1 initials blank -> default_value "DEF"; unpacked BCD 5, 4, 3, 2 -> 5432
        nv[0x24] = 5; nv[0x25] = 4; nv[0x26] = 3; nv[0x27] = 2;
        // Mode champs: initials "VPX", timed = 4523 * 0.01 = 45.23 SEC, combo counter = 18
        nv[0x30] = 'V'; nv[0x31] = 'P'; nv[0x32] = 'X';
        nv[0x34] = 0x11; nv[0x35] = 0xAB; // 0x11AB = 4523
        nv[0x36] = 0x00; nv[0x37] = 0x12; // 18
        const auto nv_path = tmp / "synth_clone.nv";
        WriteBytes(nv_path, nv);

        hsc::HighScoreData d;
        std::string detail;
        const auto st = hsc::ExtractPinMameNv(nv_path, loader, "Synth Clone", d, detail);
        CHECK(st == hsc::ExtractionStatus::Ok, "Aliased synth_clone extracts OK (" + detail + ")");
        CHECK(d.high_scores.size() == 2, "synth_clone extracted 2 high scores");
        if (d.high_scores.size() == 2) {
            CHECK(d.high_scores[0].is_grand_champion && d.high_scores[0].initials == "ACE" && d.high_scores[0].score_numeric == 1000000,
                  "synth_clone GC decodes mask + null:terminate + offsets + little-endian int * scale");
            CHECK(d.high_scores[1].initials == "DEF" && d.high_scores[1].score_numeric == 5432,
                  "synth_clone #1 decodes default_value + unpacked BCD");
        }
        CHECK(d.mode_champions.size() == 5, "Mode champions capped strictly at top 5");
        if (d.mode_champions.size() >= 2) {
            CHECK(d.mode_champions[0].value_formatted == "45.23 SEC",
                  "Float scale + units formats as '45.23 SEC' (got '" + d.mode_champions[0].value_formatted + "')");
            CHECK(d.mode_champions[1].value_formatted == "18 Combos",
                  "Mode champion counter + suffix formats as '18 Combos'");
        }
    }

    // Test 2: Gottlieb 80B 2-nibble ASCII + low-nibble BCD
    {
        std::vector<uint8_t> nv(32, 0);
        // 'A'=0x41, 'C'=0x43, 'E'=0x45 stored in low nibbles with dirty high nibbles
        nv[0] = 0xF4; nv[1] = 0x41; nv[2] = 0x04; nv[3] = 0x43; nv[4] = 0x04; nv[5] = 0x45;
        // 57196 * 10 = 571,960
        nv[6] = 0x05; nv[7] = 0x07; nv[8] = 0x01; nv[9] = 0x09; nv[10] = 0x06;
        const auto p = tmp / "synth_nib.nv";
        WriteBytes(p, nv);
        hsc::HighScoreData d;
        std::string detail;
        CHECK(hsc::ExtractPinMameNv(p, loader, "SynthNib", d, detail) == hsc::ExtractionStatus::Ok, "4-bit nibble NVRAM extracts OK");
        CHECK(d.high_scores.size() == 1 && d.high_scores[0].initials == "ACE" && d.high_scores[0].score_numeric == 571960,
              "4-bit nibble reassembles 2-nibble ASCII 'ACE' and BCD 571,960");
    }

    // Test 2b: Bally-35 leading 0xF blank nibble BCD (e.g. Skateball 0F 1F 6F 3F 9F 6F FF -> 693,610)
    {
        WriteText(mm_dir / "platforms" / "synth_b35.json", R"({
            "endian": "little",
            "memory_layout": [ { "label": "NVRAM", "address": "0x200", "size": "0x100", "type": "nvram", "nibble": "high" } ]
        })");
        WriteText(mm_dir / "maps" / "synth_b35.json", R"({
            "_metadata": { "platform": "synth_b35" },
            "high_scores": [
                { "label": "High Score", "score": { "start": "0x200", "length": 7, "encoding": "bcd" } }
            ]
        })");
        WriteText(mm_dir / "index.json", R"({
            "synth_a": "maps/synth_a.json",
            "synth_nib": "maps/synth_nib.json",
            "synth_b35": "maps/synth_b35.json"
        })");
        hsc::MemmapLoader loader2;
        CHECK(loader2.Initialize(mm_dir, assets_dir, err), "Reload MemmapLoader for Bally-35 test");
        const auto p = tmp / "synth_b35.nv";
        WriteBytes(p, { 0x0F, 0x1F, 0x6F, 0x3F, 0x9F, 0x6F, 0xFF, 0x00 });
        hsc::HighScoreData d;
        std::string detail;
        CHECK(hsc::ExtractPinMameNv(p, loader2, "SynthB35", d, detail) == hsc::ExtractionStatus::Ok &&
              d.is_hstd_only && d.high_scores.size() == 1 && d.high_scores[0].score_numeric == 693610,
              "Bally-35 leading 0xF blank nibble decodes 693,610");
    }

    // Test 3: Custom map with char_map
    {
        std::vector<uint8_t> nv = { 0x11, 0x4F, 0x13, 0x00, 0x12, 0x34, 0x50, 0x00 };
        const auto p = tmp / "synth_custom.nv";
        WriteBytes(p, nv);
        hsc::HighScoreData d;
        std::string detail;
        CHECK(hsc::ExtractPinMameNv(p, loader, "SynthCustom", d, detail) == hsc::ExtractionStatus::Ok, "Custom map with char_map extracts OK");
        CHECK(d.high_scores.size() == 1 && d.high_scores[0].initials == "A C" && d.high_scores[0].score_numeric == 123450,
              "char_map decodes 'A C' and packed BCD 123,450");
    }

    // Test 4: Stern Spike graceful skip (S1ST & S1NV)
    {
        const auto p1 = tmp / "dpool_116.nv";
        const auto p2 = tmp / "spike2.nv";
        WriteBytes(p1, {'S', '1', 'S', 'T', 0, 1, 2, 3});
        WriteBytes(p2, {'S', '1', 'N', 'V', 0, 1, 2, 3});
        hsc::HighScoreData d;
        std::string detail;
        CHECK(hsc::ExtractPinMameNv(p1, loader, "Deadpool", d, detail) == hsc::ExtractionStatus::SkippedSpike, "S1ST container skips gracefully as SkippedSpike");
        CHECK(hsc::ExtractPinMameNv(p2, loader, "Spike2", d, detail) == hsc::ExtractionStatus::SkippedSpike, "S1NV container skips gracefully as SkippedSpike");
    }

    // Test 5: Multi-.nv newest-mtime picker
    {
        const auto tdir = tmp / "MultiNvTable";
        const auto older = tdir / "pinmame" / "nvram" / "synth_custom.nv";
        const auto newer = tdir / "pinmame" / "nvram" / "synth_nib.nv";
        WriteBytes(older, { 0x11, 0x12, 0x13, 0x00, 0x01, 0x00, 0x00, 0x00 });
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        WriteBytes(newer, { 0x04, 0x0E, 0x04, 0x09, 0x04, 0x03, 0x01, 0x02, 0x03, 0x04, 0x05, 0x00 });
        // Explicitly bump newer mtime by +10s to avoid coarse filesystem timer ties
        const auto now_ft = std::filesystem::last_write_time(older);
        std::filesystem::last_write_time(newer, now_ft + std::chrono::seconds(10));

        const auto res = hsc::ExtractTableHighScores(tdir, loader);
        CHECK(res.Ok() && res.data.rom_name == "synth_nib", "Multi-.nv picker selects newest-mtime mapped .nv");

        const auto res_pref = hsc::ExtractTableHighScores(tdir, loader, "synth_custom");
        CHECK(res_pref.Ok() && res_pref.data.rom_name == "synth_custom", "Multi-.nv picker honors preferred_rom hint");
    }

    std::filesystem::remove_all(tmp, ec);
}

void TestVPRegExtractorFull() {
    const auto tmp = std::filesystem::temp_directory_path() / "hsc_unit_test_vpreg";
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);

    // UTF-8 BOM + GrandChampion + out-of-order HighScoreN + zero/blank placeholder rows
    const std::string ini_gc =
        "\xEF\xBB\xBF"
        "[Settings]\r\n"
        "Volume=80\r\n"
        "[MyOriginalTable]\r\n"
        "GrandChampion=9500000\r\n"
        "GrandChampionName=ACE\r\n"
        "HighScore1=100000\r\n"
        "HighScore1Name=AAA\r\n"
        "HighScore2=5500000\r\n"
        "HighScore2Name=JBL\r\n"
        "HighScore3=0\r\n"
        "HighScore3Name=---\r\n"
        "HighScore4=3200000\r\n"
        "HighScore4Name=KME\r\n";

    const auto p1 = tmp / "VPReg_gc.ini";
    WriteText(p1, ini_gc);

    hsc::HighScoreData d;
    std::string detail;
    CHECK(hsc::ExtractVPRegIni(p1, "MyOriginalTable", d, detail) == hsc::ExtractionStatus::Ok, "VPReg with BOM + GC extracts OK");
    CHECK(d.high_scores.size() == 4, "VPReg filters zero placeholder row (4 nonzero kept)");
    if (d.high_scores.size() == 4) {
        CHECK(d.high_scores[0].is_grand_champion && d.high_scores[0].initials == "ACE" && d.high_scores[0].score_numeric == 9500000,
              "VPReg GC placed first with is_grand_champion=true");
        CHECK(d.high_scores[1].score_numeric == 5500000 && d.high_scores[2].score_numeric == 3200000 && d.high_scores[3].score_numeric == 100000,
              "VPReg sorts remaining scores strictly descending");
    }

    // HSTD-only VPReg (no initials)
    const auto p2 = tmp / "VPReg_hstd.ini";
    WriteText(p2, "[Classic]\r\nHighScore1=88420\r\n");
    CHECK(hsc::ExtractVPRegIni(p2, "Classic", d, detail) == hsc::ExtractionStatus::Ok && d.is_hstd_only && d.high_scores[0].score_numeric == 88420,
          "VPReg detects HSTD-only when no initials present");

    std::filesystem::remove_all(tmp, ec);
}

void TestFreeTypeRenderersAndCompactApng() {
    const auto assets_dir = hsc::FindDefaultAssetsDir();
    CHECK(!assets_dir.empty(), "FindDefaultAssetsDir resolves bundled fonts dir (" + assets_dir.string() + ")");

    const auto data_2p = hsc::MakeSyntheticSmokeData("RenderTest");

    // 1. Style 1: FloatingHUD 2-page + sub-rect shimmer verification
    {
        hsc::RenderSettings cfg;
        cfg.style = hsc::CardStyle::FloatingHUD;
        cfg.background_opacity = 65;

        std::vector<uint8_t> apng;
        std::vector<hsc::DebugFrameSnapshot> snaps;
        std::string err;
        CHECK(hsc::RenderHighScoreCardApng(data_2p, cfg, assets_dir, apng, err, &snaps),
              "RenderHighScoreCardApng (FloatingHUD 2-page) succeeds: " + err);
        const auto info = InspectApng(apng);
        CHECK(info.valid_sig && info.has_ihdr && info.has_actl && info.has_idat && info.has_iend,
              "FloatingHUD APNG has valid PNG/APNG chunk structure");
        CHECK(info.width == 960 && info.height == 540, "FloatingHUD APNG is 960x540");
        CHECK(info.actl_frames == static_cast<uint32_t>(info.fctl_count) && info.fdat_count == info.fctl_count - 1,
              "FloatingHUD APNG frame counts match (" + std::to_string(info.actl_frames) + " frames, " + std::to_string(apng.size()) + " bytes)");
        CHECK(info.subrect_count >= 16 && info.all_in_bounds && info.all_blend_src,
              "FloatingHUD uses in-bounds sub-rect shimmer/hold frames with BLEND_OP_SOURCE (" + std::to_string(info.subrect_count) + " sub-rects)");
        CHECK(!snaps.empty(), "FloatingHUD captures debug frame snapshots");

        // Verify BackgroundOpacity 0% vs 65% alpha on interior scrim pixel (320, 250)
        cfg.background_opacity = 0;
        std::vector<uint8_t> apng0;
        std::vector<hsc::DebugFrameSnapshot> snaps0;
        CHECK(hsc::RenderHighScoreCardApng(data_2p, cfg, assets_dir, apng0, err, &snaps0), "FloatingHUD opacity=0% renders OK");
        const size_t sample_idx = (static_cast<size_t>(250) * 960 + 320) * 4 + 3;
        CHECK(snaps0[0].rgba[sample_idx] == 0 && snaps[0].rgba[sample_idx] > 80,
              "FloatingHUD opacity=0% leaves scrim transparent while 65% draws translucent scrim");

        // Verify HighlightInitials produces distinct visual output
        cfg.background_opacity = 65;
        cfg.highlight_initials = "JBL";
        std::vector<uint8_t> apng_hl;
        CHECK(hsc::RenderHighScoreCardApng(data_2p, cfg, assets_dir, apng_hl, err) && apng_hl != apng,
              "FloatingHUD HighlightInitials modifies rendered output");
    }

    // 2. Style 2: TranslucentDMD 2-page + opacity 0/70/100 + HighlightInitials
    {
        hsc::RenderSettings cfg;
        cfg.style = hsc::CardStyle::TranslucentDMD;
        cfg.background_opacity = 70;

        std::vector<uint8_t> apng;
        std::vector<hsc::DebugFrameSnapshot> snaps;
        std::string err;
        CHECK(hsc::RenderHighScoreCardApng(data_2p, cfg, assets_dir, apng, err, &snaps),
              "RenderHighScoreCardApng (TranslucentDMD 2-page) succeeds: " + err);
        const auto info = InspectApng(apng);
        CHECK(info.valid_sig && info.width == 960 && info.height == 540 && info.subrect_count >= 16 && info.all_in_bounds && info.all_blend_src,
              "TranslucentDMD APNG valid with compact sub-rect frames (" + std::to_string(apng.size()) + " bytes)");

        // Opacity 0% = bare floating LEDs (no bezel/glass at bezel pixel 30, 270)
        cfg.background_opacity = 0;
        std::vector<uint8_t> apng0;
        std::vector<hsc::DebugFrameSnapshot> snaps0;
        CHECK(hsc::RenderHighScoreCardApng(data_2p, cfg, assets_dir, apng0, err, &snaps0), "TranslucentDMD opacity=0% renders OK");
        const size_t bezel_idx = (static_cast<size_t>(270) * 960 + 30) * 4 + 3;
        CHECK(snaps0[0].rgba[bezel_idx] == 0 && snaps[0].rgba[bezel_idx] > 100,
              "TranslucentDMD opacity=0% removes bezel/glass while 70% renders smoked bezel");

        // HighlightInitials visual difference
        cfg.background_opacity = 70;
        cfg.highlight_initials = "KME";
        std::vector<uint8_t> apng_hl;
        CHECK(hsc::RenderHighScoreCardApng(data_2p, cfg, assets_dir, apng_hl, err) && apng_hl != apng,
              "TranslucentDMD HighlightInitials modifies rendered output");
    }

    // 3. Early-SS HSTD-only 1-page cards (both styles)
    {
        hsc::HighScoreData hstd;
        hstd.table_name = "Haunted House";
        hstd.source_type = hsc::ScoreSourceType::PinMAME;
        hstd.rom_name = "hh";
        hstd.is_hstd_only = true;
        hstd.high_scores = { {"High Score", "HSTD", "", "421,760", 421760, false} };

        for (auto style : { hsc::CardStyle::FloatingHUD, hsc::CardStyle::TranslucentDMD }) {
            hsc::RenderSettings cfg;
            cfg.style = style;
            cfg.background_opacity = 65;
            std::vector<uint8_t> apng;
            std::string err;
            CHECK(hsc::RenderHighScoreCardApng(hstd, cfg, assets_dir, apng, err),
                  std::string("HSTD-only 1-page renders cleanly for ") + (style == hsc::CardStyle::FloatingHUD ? "FloatingHUD" : "TranslucentDMD"));
            const auto info = InspectApng(apng);
            CHECK(info.actl_frames == 10 && info.subrect_count == 9,
                  "1-page card has 1 base + 8 shimmer sub-rects + 1 hold frame (compact " + std::to_string(apng.size()) + " bytes)");
        }
    }
}

void TestAtomicWriteAndThemeYamlSync() {
    const auto dir = std::filesystem::temp_directory_path() / "hsc_unit_test_atomic";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    const auto target = dir / "test.bin";
    std::string err;
    CHECK(hsc::WriteStringAtomic(target, "first-payload", err), "Atomic write create succeeds");
    CHECK(hsc::WriteStringAtomic(target, "second-payload-replaced", err), "Atomic write overwrite succeeds");

    std::ifstream ifs(target, std::ios::binary);
    std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    CHECK(content == "second-payload-replaced", "Atomic write target content matches final overwrite");

    const std::string sample_yaml =
        "elements:\r\n"
        "  - type: media\r\n"
        "    source: table-type:Playfield\r\n"
        "  - type: wheel\r\n";
    hsc::LayoutPlacement portrait_p;
    portrait_p.center_x = 0.50f; portrait_p.center_y = 0.50f; portrait_p.scale_pct = 140;
    const auto r916 = hsc::ComputeCardThemeRect(portrait_p, 9.0f / 16.0f);
    CHECK(std::abs((r916.x + r916.w * 0.5f) - 0.50f) < 0.001f &&
          std::abs((r916.y + r916.h * 0.5f) - 0.50f) < 0.001f &&
          std::abs(r916.w - 0.70f) < 0.001f,
          "ComputeCardThemeRect 50%/50% Scale=140% dead-centers 16:9 card on 9:16 canvas");

    portrait_p.scale_pct = 200;
    const auto r200 = hsc::ComputeCardThemeRect(portrait_p, 9.0f / 16.0f);
    CHECK(std::abs(r200.w - 1.00f) < 0.001f && std::abs(r200.x) < 0.001f,
          "ComputeCardThemeRect Scale=200% fills 100% of 9:16 width without clipping");

    portrait_p.scale_pct = 140;
    hsc::LayoutPlacement landscape_p{ 0.50f, 0.38f, 95 };
    const auto r219 = hsc::ComputeCardThemeRect(landscape_p, 21.0f / 9.0f);
    CHECK(std::abs((r219.x + r219.w * 0.5f) - 0.50f) < 0.001f &&
          std::abs((r219.y + r219.h * 0.5f) - 0.38f) < 0.001f &&
          std::abs(r219.w - 0.2316f) < 0.002f &&
          std::abs(r219.h - 0.304f) < 0.001f,
          "ComputeCardThemeRect default landscape 50%/38%/95% fits inside 21:9 center playfield strip");

    const std::string inserted = hsc::UpdateHighScoreBlockInYamlText(sample_yaml, portrait_p, /*show_in_attract=*/false, 9.0f / 16.0f);
    CHECK(inserted.find("# BEGIN HighScoreCards\r\n") != std::string::npos &&
          inserted.find("rect: [0.150, 0.389, 0.700, 0.221]") != std::string::npos &&
          inserted.find("attract: false") != std::string::npos,
          "Theme YAML sync inserts centered aspect-exact fenced block preserving CRLF");

    // Orientation auto-detection tests
    CHECK(hsc::DetectActiveLayoutOrientation(270.0f, 2560, 1440, 0) == hsc::LayoutOrientation::Portrait &&
          hsc::DetectActiveLayoutOrientation(90.0f, 2560, 1440, 0) == hsc::LayoutOrientation::Portrait &&
          hsc::DetectActiveLayoutOrientation(0.0f, 2560, 1440, 0) == hsc::LayoutOrientation::Landscape &&
          hsc::DetectActiveLayoutOrientation(0.0f, 1440, 2560, 0) == hsc::LayoutOrientation::Portrait &&
          hsc::DetectActiveLayoutOrientation(0.0f, 1440, 2560, 1) == hsc::LayoutOrientation::Landscape,
          "DetectActiveLayoutOrientation handles rotated cabinet, VR/desktop landscape, and native portrait displays");

    // Dynamic layout discovery & independent Portrait / Landscape / Attract sync tests
    const auto pref_dir = dir / "pref";
    const auto app_dir = dir / "vpx_app";
    const auto themes_root = dir / "custom_themes";
    const auto theme_dir = themes_root / "my-theme";
    WriteText(pref_dir / "VPinballX.ini",
        "[Frontend]\r\nTheme = my-theme\r\nThemeFolders = " + themes_root.string() + "\r\n"
        "[Player]\r\nPlayfieldWidth = 2560\r\nPlayfieldHeight = 1440\r\nVRMode = 0\r\n");
    WriteText(theme_dir / "layout-9x16.yaml", sample_yaml);
    WriteText(theme_dir / "layout-16x9.yaml", sample_yaml);
    WriteText(theme_dir / "layout-21x9.yaml", sample_yaml);
    WriteText(theme_dir / "layout-16x10.yaml", sample_yaml);
    WriteText(theme_dir / "layout.yaml", sample_yaml); // Ignored when layout-WxH.yaml variants exist
    WriteText(theme_dir / "layout-0x16.yaml", sample_yaml);
    WriteText(theme_dir / "layout-9x16-bak.yaml", sample_yaml);
    WriteText(theme_dir / "layout.webp", "not-yaml");

    hsc::PlayerDisplayInfo pinfo;
    CHECK(hsc::ReadVpxIniPlayerDisplayInfo(pref_dir / "VPinballX.ini", pinfo, err) &&
          pinfo.playfield_width == 2560 && pinfo.playfield_height == 1440 && pinfo.vr_mode == 0,
          "ReadVpxIniPlayerDisplayInfo parses Player display dimensions and VRMode");

    const auto discovered = hsc::DiscoverThemeLayouts(theme_dir);
    CHECK(discovered.size() == 4 &&
          discovered[0].filename == "layout-16x10.yaml" && !discovered[0].is_portrait && std::abs(discovered[0].aspect - 1.6f) < 0.001f &&
          discovered[1].filename == "layout-16x9.yaml" && !discovered[1].is_portrait && std::abs(discovered[1].aspect - (16.0f / 9.0f)) < 0.001f &&
          discovered[2].filename == "layout-21x9.yaml" && !discovered[2].is_portrait && std::abs(discovered[2].aspect - (21.0f / 9.0f)) < 0.001f &&
          discovered[3].filename == "layout-9x16.yaml" && discovered[3].is_portrait && std::abs(discovered[3].aspect - (9.0f / 16.0f)) < 0.001f,
          "DiscoverThemeLayouts parses valid layout-<W>x<H>.yaml, sorts deterministically, and ignores invalid/unused fallback files");

    CHECK(hsc::DescribeActiveThemeLayout(pref_dir, app_dir, hsc::LayoutOrientation::Portrait) == "Portrait (layout-9x16.yaml)" &&
          hsc::DescribeActiveThemeLayout(pref_dir, app_dir, hsc::LayoutOrientation::Landscape) == "Landscape (layout-16x10.yaml, layout-16x9.yaml, layout-21x9.yaml)",
          "DescribeActiveThemeLayout summarizes active custom theme targets per orientation");

    auto read_all = [](const std::filesystem::path& p) {
        std::ifstream f(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    };

    hsc::ThemeSyncConfig sync_cfg;
    sync_cfg.portrait = { 0.50f, 0.20f, 100 };
    sync_cfg.landscape = { 0.50f, 0.38f, 95 };
    sync_cfg.show_in_attract = true;

    // 1. Portrait-only sync updates ONLY layout-9x16.yaml; landscape & unused fallback remain untouched
    std::string status;
    CHECK(hsc::SyncActiveCustomThemeYaml(pref_dir, app_dir, sync_cfg, hsc::ThemeSyncScope::Portrait, status),
          "Portrait-only SyncActiveCustomThemeYaml succeeds: " + status);
    const std::string p916_after_p = read_all(theme_dir / "layout-9x16.yaml");
    CHECK(p916_after_p.find("# BEGIN HighScoreCards") != std::string::npos &&
          p916_after_p.find("rect: [0.250, 0.121, 0.500, 0.158]") != std::string::npos &&
          read_all(theme_dir / "layout-21x9.yaml") == sample_yaml &&
          read_all(theme_dir / "layout-16x9.yaml") == sample_yaml &&
          read_all(theme_dir / "layout.yaml") == sample_yaml,
          "Portrait-only sync updates layout-9x16.yaml and leaves landscape/fallback files untouched");

    // 2. Landscape-only sync updates landscape variants with per-file aspect rects and leaves layout-9x16.yaml untouched
    sync_cfg.portrait = { 0.10f, 0.90f, 180 }; // Mutated portrait values must NOT leak during Landscape sync
    CHECK(hsc::SyncActiveCustomThemeYaml(pref_dir, app_dir, sync_cfg, hsc::ThemeSyncScope::Landscape, status),
          "Landscape-only SyncActiveCustomThemeYaml succeeds: " + status);
    const std::string l219_after_l = read_all(theme_dir / "layout-21x9.yaml");
    const std::string l169_after_l = read_all(theme_dir / "layout-16x9.yaml");
    CHECK(read_all(theme_dir / "layout-9x16.yaml") == p916_after_p &&
          l219_after_l.find("rect: [0.384, 0.228, 0.232, 0.304]") != std::string::npos &&
          l169_after_l.find("rect: [0.348, 0.228, 0.304, 0.304]") != std::string::npos,
          "Landscape-only sync computes aspect-exact rects per landscape file and leaves layout-9x16.yaml untouched");

    // 3. Attract-only sync toggles attract without clobbering a manually edited rect
    const std::string custom_219 =
        "elements:\r\n"
        "  # BEGIN HighScoreCards\r\n"
        "  - type: media\r\n"
        "    rect: [0.111, 0.222, 0.333, 0.444]\r\n"
        "    attract: true\r\n"
        "    source: table-type:HighScores\r\n"
        "  # END HighScoreCards\r\n";
    WriteText(theme_dir / "layout-21x9.yaml", custom_219);
    sync_cfg.show_in_attract = false;
    CHECK(hsc::SyncActiveCustomThemeYaml(pref_dir, app_dir, sync_cfg, hsc::ThemeSyncScope::Attract, status),
          "Attract-only SyncActiveCustomThemeYaml succeeds: " + status);
    const std::string l219_after_a = read_all(theme_dir / "layout-21x9.yaml");
    const std::string p916_after_a = read_all(theme_dir / "layout-9x16.yaml");
    CHECK(l219_after_a.find("rect: [0.111, 0.222, 0.333, 0.444]") != std::string::npos &&
          l219_after_a.find("attract: false") != std::string::npos &&
          p916_after_a.find("rect: [0.250, 0.121, 0.500, 0.158]") != std::string::npos &&
          p916_after_a.find("attract: false") != std::string::npos,
          "Attract-only sync updates attract flag across all layouts without overwriting custom rects");

    // 4. Fallback-only custom theme (unsuffixed layout.yaml only)
    const auto fb_theme = themes_root / "fallback-only";
    WriteText(fb_theme / "layout.yaml", sample_yaml);
    WriteText(pref_dir / "VPinballX.ini",
        "[Frontend]\r\nTheme = fallback-only\r\nThemeFolders = " + themes_root.string() + "\r\n");
    const auto fb_discovered = hsc::DiscoverThemeLayouts(fb_theme);
    CHECK(fb_discovered.size() == 1 && fb_discovered[0].is_fallback && fb_discovered[0].filename == "layout.yaml",
          "DiscoverThemeLayouts returns unsuffixed layout.yaml when no layout-<W>x<H>.yaml exist");
    sync_cfg.show_in_attract = true;
    CHECK(hsc::SyncActiveCustomThemeYaml(pref_dir, app_dir, sync_cfg, hsc::ThemeSyncScope::Landscape, status) &&
          read_all(fb_theme / "layout.yaml").find("rect: [0.348, 0.228, 0.304, 0.304]") != std::string::npos,
          "Fallback-only layout.yaml syncs cleanly with Landscape 16:9 placement");

    // 5. Strict refusal of bundled assets\frontend\ themes
    const auto bundled_theme = app_dir / "assets" / "frontend" / "base";
    WriteText(bundled_theme / "layout-9x16.yaml", sample_yaml);
    WriteText(pref_dir / "VPinballX.ini",
        "[Frontend]\r\nTheme = base\r\nThemeFolders = " + (app_dir / "assets" / "frontend").string() + "\r\n");
    CHECK(!hsc::SyncActiveCustomThemeYaml(pref_dir, app_dir, sync_cfg, hsc::ThemeSyncScope::Portrait, status) &&
          status.find("refused") != std::string::npos &&
          read_all(bundled_theme / "layout-9x16.yaml") == sample_yaml,
          "SyncActiveCustomThemeYaml strictly refuses to modify bundled assets\\frontend\\ themes");

    std::filesystem::remove_all(dir, ec);
}

void TestLocalFixturesIfPresent() {
    std::error_code ec;
    std::filesystem::path fix_dir;
    if (const char* env_dir = std::getenv("HSC_LOCAL_FIXTURES_DIR"); env_dir && *env_dir) {
        fix_dir = env_dir;
    } else {
        auto probe = std::filesystem::current_path(ec);
        for (int depth = 0; depth < 4 && !probe.empty(); ++depth) {
            const auto candidate = probe / "tests" / "local_fixtures";
            if (std::filesystem::is_directory(candidate, ec)) {
                fix_dir = candidate;
                break;
            }
            if (!probe.has_parent_path() || probe == probe.parent_path()) break;
            probe = probe.parent_path();
        }
    }
    const auto memmaps = hsc::FindDefaultMemmapsDir();
    const auto assets = hsc::FindDefaultAssetsDir();
    if (fix_dir.empty() || !std::filesystem::is_directory(fix_dir, ec)) {
        std::cout << "[SKIP] local_fixtures not present\n";
        return;
    }

    // Darkest Dungeon VPReg.ini
    {
        hsc::HighScoreData d;
        std::string detail;
        CHECK(hsc::ExtractVPRegIni(fix_dir / "DarkestDungeon_VPReg.ini", "Darkest Dungeon", d, detail) == hsc::ExtractionStatus::Ok,
              "Fixture DarkestDungeon VPReg extracts OK");
        bool descending = d.high_scores.size() >= 5 && d.high_scores[0].score_numeric > 0;
        for (size_t i = 1; i < d.high_scores.size() && descending; ++i) {
            if (d.high_scores[i - 1].score_numeric < d.high_scores[i].score_numeric) descending = false;
        }
        CHECK(descending, "Fixture DarkestDungeon sorted descending");
    }

    if (memmaps.empty()) return;
    hsc::MemmapLoader loader;
    std::string err;
    CHECK(loader.Initialize(memmaps, assets, err), "MemmapLoader loads active VPX memmaps + repo assets");

    auto check_nv = [&](const char* fname, const char* tname, hsc::HighScoreData& out) -> bool {
        const auto p = fix_dir / fname;
        if (!std::filesystem::is_regular_file(p, ec)) return false;
        std::string detail;
        const auto st = hsc::ExtractPinMameNv(p, loader, tname, out, detail);
        CHECK(st == hsc::ExtractionStatus::Ok, std::string("Fixture ") + fname + " extracts OK (" + detail + ")");
        return st == hsc::ExtractionStatus::Ok;
    };

    hsc::HighScoreData d;
    if (check_nv("afm_113b.nv", "Attack from Mars", d)) {
        CHECK(d.high_scores.size() == 5 && d.high_scores[0].is_grand_champion &&
              !d.high_scores[0].initials.empty() && d.high_scores[0].score_numeric > 0 && d.mode_champions.size() >= 1,
              "Fixture AFM extracts 5 scores (GC + 4) and mode champions");
    }
    if (check_nv("hh.nv", "Haunted House", d)) {
        CHECK(d.is_hstd_only && d.high_scores.size() == 1 && d.high_scores[0].score_numeric > 0,
              "Fixture Haunted House extracts HSTD-only numeric score");
    }
    if (check_nv("quicksic.nv", "Quicksilver", d)) {
        CHECK(d.is_hstd_only && d.high_scores.size() == 1 && d.high_scores[0].score_numeric > 0,
              "Fixture Quicksilver resolves via rom_aliases.json (quicksic -> quicksil)");
    }
    if (check_nv("trucksp3.nv", "Truck Stop", d)) {
        CHECK(d.high_scores.size() == 4 &&
              !d.high_scores[0].initials.empty() && d.high_scores[0].score_numeric > 0 &&
              !d.high_scores[3].initials.empty() && d.high_scores[3].score_numeric > 0,
              "Fixture Truck Stop custom_maps/trucksp3.json decodes 4 high scores");
    }
    if (check_nv("genesis.nv", "Genesis", d)) {
        CHECK(d.high_scores.size() >= 1 && !d.high_scores[0].initials.empty() && d.high_scores[0].score_numeric > 0,
              "Fixture Genesis Gottlieb 80B decodes 2-nibble ASCII initials and BCD score");
    }
    if (check_nv("twenty4_150.nv", "24", d)) {
        CHECK(d.high_scores.size() >= 4 && !d.high_scores[0].initials.empty() && d.high_scores[0].score_numeric > 0,
              "Fixture 24 Stern SAM decodes null:terminate + little-endian int");
    }
    if (check_nv("bbb109.nv", "Big Bang Bar", d)) {
        CHECK(d.high_scores.size() >= 4 && !d.high_scores[0].initials.empty() && d.high_scores[0].score_numeric > 0,
              "Fixture Big Bang Bar Capcom decodes single-object memory_layout (0x30000000)");
    }
    if (check_nv("lotr.nv", "Lord of the Rings", d)) {
        CHECK(d.high_scores.size() >= 4 && d.mode_champions.size() >= 1 &&
              d.mode_champions[0].value_formatted.find("SEC") != std::string::npos,
              "Fixture LOTR decodes float scale 0.01 + units 'SEC' (" +
                  (d.mode_champions.empty() ? std::string("") : d.mode_champions[0].value_formatted) + ")");
    }
}

void TestStateCacheAndFastSkip() {
    const auto tmp = std::filesystem::temp_directory_path() / "hsc_unit_test_state_cache";
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);

    const auto cache_file = tmp / "AppData" / "state_cache.json";
    const auto table_dir = tmp / "Tables" / "Alpha Table";
    WriteText(table_dir / "user" / "VPReg.ini",
        "[Alpha]\r\nHighScore1=5000000\r\nHighScore1Name=ACE\r\nHighScore2=2500000\r\nHighScore2Name=JBL\r\n");

    const auto assets_dir = hsc::FindDefaultAssetsDir();
    hsc::MemmapLoader loader;
    hsc::StateCache cache;
    std::string err;
    CHECK(cache.Load(cache_file, err) && cache.Size() == 0, "StateCache loads cleanly when file does not exist");

    hsc::RenderSettings cfg;
    cfg.style = hsc::CardStyle::FloatingHUD;
    cfg.background_opacity = 65;

    // 1. First run generates card and persists cache entry
    const auto r1 = hsc::GenerateTableCard(table_dir, loader, assets_dir, cfg, &cache);
    CHECK(r1.outcome == hsc::TableGenOutcome::Generated && r1.bytes_written > 0,
          "First GenerateTableCard renders APNG and writes state_cache.json");
    CHECK(std::filesystem::is_regular_file(cache_file, ec), "state_cache.json persisted atomically outside Tables\\");
    CHECK(std::filesystem::is_regular_file(hsc::GetHighScoreApngPath(table_dir), ec),
          "Canonical (HighScores) Alpha Table.apng exists");

    // 2. Reload cache from disk and verify <1 ms hash-gated skip path
    hsc::StateCache reloaded;
    CHECK(reloaded.Load(cache_file, err) && reloaded.Size() == 1, "Reloaded StateCache contains 1 persisted table");
    const auto t_skip0 = std::chrono::steady_clock::now();
    const auto r2 = hsc::GenerateTableCard(table_dir, loader, assets_dir, cfg, &reloaded);
    const auto skip_us = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - t_skip0).count();
    CHECK(r2.outcome == hsc::TableGenOutcome::SkippedUnchanged && r2.render_ms == 0 && r2.write_ms == 0,
          "Second GenerateTableCard hits hash-gated SkippedUnchanged (" + std::to_string(skip_us) + " us)");

    // 3. Deleting the output APNG invalidates IsUpToDate even though hash matches
    bool removed = false;
    CHECK(hsc::RemoveHighScoreApng(table_dir, removed, err) && removed, "RemoveHighScoreApng deletes existing file");
    CHECK(!reloaded.IsUpToDate(table_dir, r1.state_hash), "StateCache invalidates when target APNG is missing");
    const auto r3 = hsc::GenerateTableCard(table_dir, loader, assets_dir, cfg, &reloaded);
    CHECK(r3.outcome == hsc::TableGenOutcome::Generated, "Missing APNG triggers regeneration");

    // 4. Changing visual settings invalidates hash and regenerates
    cfg.background_opacity = 80;
    const auto r4 = hsc::GenerateTableCard(table_dir, loader, assets_dir, cfg, &reloaded);
    CHECK(r4.outcome == hsc::TableGenOutcome::Generated && r4.state_hash != r1.state_hash,
          "Changing BackgroundOpacity invalidates cached hash and regenerates");

    // 5. Force option bypasses hash skip even when unchanged
    hsc::TableGenOptions force_opts;
    force_opts.force = true;
    const auto r5 = hsc::GenerateTableCard(table_dir, loader, assets_dir, cfg, &reloaded, force_opts);
    CHECK(r5.outcome == hsc::TableGenOutcome::Generated, "force=true regenerates even when hash matches");

    // 6. Corrupt JSON recovers gracefully without crashing
    WriteText(cache_file, "{ invalid json !!!");
    hsc::StateCache corrupt_cache;
    CHECK(!corrupt_cache.Load(cache_file, err) && corrupt_cache.Size() == 0,
          "Corrupt state_cache.json resets cleanly and reports error");

    std::filesystem::remove_all(tmp, ec);
}

void TestEnableForTableAndBatchGenerator() {
    const auto tmp = std::filesystem::temp_directory_path() / "hsc_unit_test_batch";
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);

    const auto root = tmp / "Tables";
    const auto t1 = root / "Table One";
    const auto t2 = root / "Table Two";
    const auto t3 = root / "Table Three";
    const auto t4 = root / "Table Four Disabled";

    WriteText(t1 / "user" / "VPReg.ini", "[T1]\r\nHighScore1=111111\r\nHighScore1Name=AAA\r\n");
    WriteText(t2 / "user" / "VPReg.ini", "[T2]\r\nHighScore1=222222\r\nHighScore1Name=BBB\r\n");
    WriteText(t3 / "user" / "VPReg.ini", "[T3]\r\nHighScore1=333333\r\nHighScore1Name=CCC\r\n");
    WriteText(t4 / "user" / "VPReg.ini", "[T4]\r\nHighScore1=444444\r\nHighScore1Name=DDD\r\n");
    WriteText(t4 / "Table Four Disabled.ini", "[Plugin.HighScoreCards]\r\nEnableForTable = 0\r\n");

    CHECK(!hsc::ReadTableEnableForTableOverride(t4) && hsc::ReadTableEnableForTableOverride(t1),
          "ReadTableEnableForTableOverride reads EnableForTable=0 from table .ini");

    const auto assets_dir = hsc::FindDefaultAssetsDir();
    hsc::MemmapLoader loader;
    hsc::StateCache cache;
    cache.SetPath(tmp / "state_cache.json");
    hsc::RenderSettings cfg;

    // 1. Pre-populate Table One, then test EnableForTable=false auto-removal
    const auto gen1 = hsc::GenerateTableCard(t1, loader, assets_dir, cfg, &cache);
    CHECK(gen1.outcome == hsc::TableGenOutcome::Generated, "Table One generated initially");

    hsc::TableGenOptions disable_opts;
    disable_opts.enable_for_table = false;
    disable_opts.remove_if_disabled = true;
    const auto rem1 = hsc::GenerateTableCard(t1, loader, assets_dir, cfg, &cache, disable_opts);
    CHECK(rem1.outcome == hsc::TableGenOutcome::RemovedDisabled &&
          !std::filesystem::exists(hsc::GetHighScoreApngPath(t1), ec),
          "EnableForTable=false auto-removes existing APNG and clears cache entry");

    // Re-enabling Table One regenerates cleanly
    const auto regen1 = hsc::GenerateTableCard(t1, loader, assets_dir, cfg, &cache);
    CHECK(regen1.outcome == hsc::TableGenOutcome::Generated, "Re-enabling Table One auto-regenerates APNG");

    // 2. BatchMode::MissingOnly skips Table One (exists) and Table Four (disabled), generates Two & Three
    std::atomic<bool> cancel{false};
    const auto sum_missing = hsc::RunLibraryBatch({ root }, loader, assets_dir, cfg, &cache, hsc::BatchMode::MissingOnly, cancel);
    CHECK(sum_missing.total == 4 && sum_missing.generated == 2 &&
          sum_missing.skipped_exists == 1 && sum_missing.skipped_disabled == 1 && sum_missing.errors == 0,
          "BatchMode::MissingOnly skips existing & disabled tables and generates only missing ones");

    // 3. BatchMode::RegenerateAll overwrites all 3 enabled tables, skips disabled table
    const auto sum_all = hsc::RunLibraryBatch({ root }, loader, assets_dir, cfg, &cache, hsc::BatchMode::RegenerateAll, cancel);
    CHECK(sum_all.total == 4 && sum_all.generated == 3 && sum_all.skipped_disabled == 1 && sum_all.errors == 0,
          "BatchMode::RegenerateAll overwrites enabled tables while respecting EnableForTable=0");

    // 4. Mid-batch cancellation stops cleanly after 1st generated table
    std::atomic<bool> cancel_mid{false};
    const auto sum_cancel = hsc::RunLibraryBatch(
        { root }, loader, assets_dir, cfg, &cache, hsc::BatchMode::RegenerateAll, cancel_mid,
        [&](const hsc::BatchProgress& p) {
            if (p.generated == 1) {
                cancel_mid.store(true);
            }
        });
    CHECK(sum_cancel.cancelled && sum_cancel.generated == 1 && sum_cancel.total == 4,
          "Batch cancellation halts cleanly after 1st generated table");

    // 5. VPinballX.ini [Frontend] TableFolders parsing
    const auto fake_ini = tmp / "VPinballX.ini";
    WriteText(fake_ini,
        "[Frontend]\r\nTheme = base-highscores\r\n"
        "ThemeFolders = C:\\VPX\\Themes\r\n"
        "TableFolders = C:\\VPX\\Tables;D:\\MoreTables\r\n");
    hsc::FrontendThemeInfo finfo;
    std::string err;
    CHECK(hsc::ReadVpxIniFrontendTheme(fake_ini, finfo, err) && finfo.table_folders.size() == 2,
          "ReadVpxIniFrontendTheme parses multiple Frontend.TableFolders");

    std::filesystem::remove_all(tmp, ec);
}

void TestPagedUiMenuLayout() {
    hsc_plugin::PagedUiContext ctx;
    ctx.settings_initialized.store(true);
    const PagedUISheetDef sheet = hsc_plugin::MakeHighScoreCardsSheetDef(&ctx);

    CHECK(sheet.version == 1 && std::strcmp(sheet.id, "settings") == 0 && sheet.isRoot == 1,
          "PagedUI sheet uses reserved 'settings' id with isRoot=1");

    // 1. Frontend mode (idle, Portrait active)
    hsc::ThemeSyncScope last_scope = hsc::ThemeSyncScope::None;
    ctx.on_layout_changed = [&](hsc::ThemeSyncScope s) { last_scope = s; };
    ctx.in_game.store(false);
    ctx.batch_running.store(false);
    ctx.is_landscape_layout.store(false);
    {
        std::lock_guard<std::mutex> lock(ctx.mutex);
        ctx.active_layout_summary = "Portrait (layout-9x16.yaml)";
    }
    CHECK(sheet.GetPageCount(&ctx) == 1, "Frontend menu has 1 root page");
    const unsigned int fe_count = sheet.GetItemCount(&ctx, "root");
    std::vector<PagedUIItemDef> fe_items(fe_count);
    sheet.GetItems(&ctx, "root", fe_items.data());

    auto find_item = [](const std::vector<PagedUIItemDef>& items, const char* id) -> const PagedUIItemDef* {
        for (const auto& it : items) {
            if (it.id && std::strcmp(it.id, id) == 0) return &it;
        }
        return nullptr;
    };

    const auto* pos_x = find_item(fe_items, "PosX");
    const auto* pos_y = find_item(fe_items, "PosY");
    const auto* scale_item = find_item(fe_items, "Scale");
    const auto* l_pos_x = find_item(fe_items, "LandscapePosX");
    const auto* l_pos_y = find_item(fe_items, "LandscapePosY");
    const auto* l_scale = find_item(fe_items, "LandscapeScale");
    const auto* attract_item = find_item(fe_items, "ShowInAttract");
    const auto* restart_note = find_item(fe_items, "info_layout_restart");
    const auto* enable_fe = find_item(fe_items, "EnableForTable");
    const auto* act_missing = find_item(fe_items, "act_regen_missing");
    const auto* act_all = find_item(fe_items, "act_batch_all");
    CHECK(pos_x && (pos_x->flags & PAGEDUI_ITEMF_GLOBAL_ONLY) != 0 && (pos_x->flags & PAGEDUI_ITEMF_HIDDEN) == 0 && pos_x->intProp.defVal == 50 &&
          pos_y && (pos_y->flags & PAGEDUI_ITEMF_GLOBAL_ONLY) != 0 && (pos_y->flags & PAGEDUI_ITEMF_HIDDEN) == 0 && pos_y->intProp.defVal == 50 &&
          scale_item && (scale_item->flags & PAGEDUI_ITEMF_GLOBAL_ONLY) != 0 && (scale_item->flags & PAGEDUI_ITEMF_HIDDEN) == 0 &&
          scale_item->intProp.minVal == 10 && scale_item->intProp.maxVal == 200 && scale_item->intProp.defVal == 140,
          "Frontend Portrait mode shows PosX/PosY/Scale as visible GLOBAL_ONLY sliders");
    CHECK(l_pos_x && (l_pos_x->flags & PAGEDUI_ITEMF_GLOBAL_ONLY) != 0 && (l_pos_x->flags & PAGEDUI_ITEMF_HIDDEN) != 0 && l_pos_x->intProp.defVal == 50 &&
          l_pos_y && (l_pos_y->flags & PAGEDUI_ITEMF_GLOBAL_ONLY) != 0 && (l_pos_y->flags & PAGEDUI_ITEMF_HIDDEN) != 0 && l_pos_y->intProp.defVal == 38 &&
          l_scale && (l_scale->flags & PAGEDUI_ITEMF_GLOBAL_ONLY) != 0 && (l_scale->flags & PAGEDUI_ITEMF_HIDDEN) != 0 && l_scale->intProp.defVal == 95,
          "Frontend Portrait mode hides LandscapePosX/Y/Scale while preserving GLOBAL_ONLY host storage");
    CHECK(restart_note && restart_note->type == PAGEDUI_ITEM_INFO &&
          std::strstr(restart_note->label, "Active layout: Portrait (layout-9x16.yaml)") != nullptr &&
          std::strstr(restart_note->label, "restarting the Frontend") != nullptr,
          "Frontend layout displays active portrait target and restart-required notice");
    pos_x->intProp.Set(&ctx, 42);
    CHECK(last_scope == hsc::ThemeSyncScope::Portrait && pos_x->intProp.Get(&ctx) == 42,
          "Editing Portrait PosX dispatches ThemeSyncScope::Portrait");

    // 1b. Frontend mode (Landscape active -> flips visibility to Landscape keys)
    ctx.is_landscape_layout.store(true);
    {
        std::lock_guard<std::mutex> lock(ctx.mutex);
        ctx.active_layout_summary = "Landscape (layout-21x9.yaml)";
    }
    std::vector<PagedUIItemDef> fe_land(sheet.GetItemCount(&ctx, "root"));
    sheet.GetItems(&ctx, "root", fe_land.data());
    const auto* lp_pos_x = find_item(fe_land, "PosX");
    const auto* ll_pos_x = find_item(fe_land, "LandscapePosX");
    const auto* ll_pos_y = find_item(fe_land, "LandscapePosY");
    const auto* ll_scale = find_item(fe_land, "LandscapeScale");
    const auto* ll_note = find_item(fe_land, "info_layout_restart");
    CHECK(lp_pos_x && (lp_pos_x->flags & PAGEDUI_ITEMF_HIDDEN) != 0 &&
          ll_pos_x && (ll_pos_x->flags & PAGEDUI_ITEMF_HIDDEN) == 0 &&
          ll_pos_y && (ll_pos_y->flags & PAGEDUI_ITEMF_HIDDEN) == 0 &&
          ll_scale && (ll_scale->flags & PAGEDUI_ITEMF_HIDDEN) == 0 &&
          ll_note && std::strstr(ll_note->label, "Active layout: Landscape (layout-21x9.yaml)") != nullptr,
          "Frontend Landscape mode flips visibility to LandscapePosX/Y/Scale and hides Portrait keys");
    ll_pos_y->intProp.Set(&ctx, 35);
    CHECK(last_scope == hsc::ThemeSyncScope::Landscape && ll_pos_y->intProp.Get(&ctx) == 35,
          "Editing LandscapePosY dispatches ThemeSyncScope::Landscape");
    CHECK(attract_item != nullptr, "ShowInAttract item present");
    attract_item->boolProp.Set(&ctx, 0);
    CHECK(last_scope == hsc::ThemeSyncScope::Attract && attract_item->boolProp.Get(&ctx) == 0,
          "Toggling ShowInAttract dispatches ThemeSyncScope::Attract");

    CHECK(find_item(fe_items, "Width") == nullptr && find_item(fe_items, "Height") == nullptr &&
          find_item(fe_items, "LivePositionGuide") == nullptr,
          "Removed legacy Width, Height, and LivePositionGuide settings from Frontend menu");
    CHECK(enable_fe && (enable_fe->flags & PAGEDUI_ITEMF_HIDDEN) != 0,
          "Frontend hides per-table EnableForTable while keeping host storage key declared");
    CHECK(act_missing && act_missing->type == PAGEDUI_ITEM_ACTION &&
          act_all && act_all->type == PAGEDUI_ITEM_ACTION &&
          act_all->tooltip && std::strstr(act_all->tooltip, "WARNING") != nullptr,
          "Frontend exposes Regenerate Missing Only & Batch Regenerate All (with overwrite warning)");

    // 2. Frontend mode (batch running -> progress info + Cancel Batch action)
    ctx.batch_running.store(true);
    {
        std::lock_guard<std::mutex> lock(ctx.mutex);
        ctx.batch_progress_text = "Generating 12 / 115: Attack from Mars...";
    }
    const unsigned int fe_run_count = sheet.GetItemCount(&ctx, "root");
    std::vector<PagedUIItemDef> fe_run_items(fe_run_count);
    sheet.GetItems(&ctx, "root", fe_run_items.data());
    const auto* prog_item = find_item(fe_run_items, "info_batch_progress");
    const auto* cancel_item = find_item(fe_run_items, "act_cancel_batch");
    CHECK(prog_item && prog_item->type == PAGEDUI_ITEM_INFO &&
          std::strstr(prog_item->label, "12 / 115") != nullptr &&
          cancel_item && cancel_item->type == PAGEDUI_ITEM_ACTION &&
          find_item(fe_run_items, "act_batch_all") == nullptr,
          "Frontend swaps batch actions to live progress line + Cancel Batch while running");

    // 3. In-Game mode (single focused per-table page; global layout stays Frontend-only)
    ctx.batch_running.store(false);
    ctx.in_game.store(true);
    {
        std::lock_guard<std::mutex> lock(ctx.mutex);
        ctx.active_table_name = "Attack from Mars";
    }
    CHECK(sheet.GetPageCount(&ctx) == 1, "In-Game menu exposes 1 focused per-table page (global layout is Frontend-only)");
    PagedUIPageInfo p0{};
    sheet.GetPageInfo(&ctx, 0, &p0);
    CHECK(std::strcmp(p0.id, "root") == 0, "In-Game page ID is 'root'");

    std::vector<PagedUIItemDef> ig_root(sheet.GetItemCount(&ctx, "root"));
    sheet.GetItems(&ctx, "root", ig_root.data());
    const auto* ig_enable = find_item(ig_root, "EnableForTable");
    const auto* ig_style = find_item(ig_root, "Style");
    const auto* ig_regen = find_item(ig_root, "act_regen_table");
    CHECK(ig_enable && (ig_enable->flags & PAGEDUI_ITEMF_HIDDEN) == 0 && (ig_enable->flags & PAGEDUI_ITEMF_GLOBAL_ONLY) == 0,
          "In-Game root exposes visible per-table EnableForTable supporting table overrides");
    CHECK(ig_style && (ig_style->flags & PAGEDUI_ITEMF_GLOBAL_ONLY) == 0 &&
          ig_regen && ig_regen->type == PAGEDUI_ITEM_ACTION,
          "In-Game root exposes per-table Style and Regenerate This Table Now");
    CHECK(find_item(ig_root, "PosX") == nullptr && find_item(ig_root, "Scale") == nullptr &&
          find_item(ig_root, "LandscapePosX") == nullptr && find_item(ig_root, "LandscapeScale") == nullptr &&
          find_item(ig_root, "act_batch_all") == nullptr,
          "In-Game root omits global layout controls and Frontend-only library batch actions");
}

void TestRepeatTemplateAndModeFormatting() {
    const auto tmp = std::filesystem::temp_directory_path() / "hsc_unit_test_repeat_tpl";
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);

    const auto mm_dir = tmp / "memmaps";
    const auto assets_dir = tmp / "assets";
    WriteText(mm_dir / "platforms" / "tpl_plat.json", R"({
        "endian": "big",
        "memory_layout": [ { "label": "NVRAM", "address": "0x0000", "size": "0x100", "type": "nvram" } ]
    })");
    WriteText(mm_dir / "maps" / "tpl_rom.json", R"({
        "_metadata": { "platform": "tpl_plat" },
        "high_scores": [
            { "label": "Grand Champion", "short_label": "GC",
              "initials": { "start": "0x00", "length": 3, "encoding": "ch" },
              "score": { "start": "0x04", "length": 4, "encoding": "bcd" } }
        ],
        "mode_champions": [
            { "label": "Buy-In High Score #{#}",
              "initials": { "start": "0x10", "length": 3, "encoding": "ch" },
              "score": { "start": "0x14", "length": 5, "encoding": "bcd" },
              "repeat": { "count": 3, "step": 10 } }
        ]
    })");
    WriteText(mm_dir / "index.json", R"({ "tpl_rom": "maps/tpl_rom.json" })");

    std::vector<uint8_t> nv(0x80, 0);
    nv[0x00] = 'A'; nv[0x01] = 'C'; nv[0x02] = 'E';
    nv[0x04] = 0x12; nv[0x05] = 0x34; nv[0x06] = 0x56; nv[0x07] = 0x78;
    // 3 repeated Buy-In entries with billion-scale scores (2,600,000,000 .. 2,200,000,000)
    const char* inits[3] = { "CJS", "VLK", "SAC" };
    const uint8_t bcds[3][5] = {
        { 0x26, 0x00, 0x00, 0x00, 0x00 },
        { 0x24, 0x00, 0x00, 0x00, 0x00 },
        { 0x22, 0x00, 0x00, 0x00, 0x00 },
    };
    for (int i = 0; i < 3; ++i) {
        const size_t base = 0x10 + static_cast<size_t>(i) * 10;
        nv[base + 0] = static_cast<uint8_t>(inits[i][0]);
        nv[base + 1] = static_cast<uint8_t>(inits[i][1]);
        nv[base + 2] = static_cast<uint8_t>(inits[i][2]);
        for (int b = 0; b < 5; ++b) nv[base + 4 + b] = bcds[i][b];
    }
    const auto nv_path = tmp / "tpl_rom.nv";
    WriteBytes(nv_path, nv);

    hsc::MemmapLoader loader;
    std::string err;
    CHECK(loader.Initialize(mm_dir, assets_dir, err), "Template test MemmapLoader initializes");

    hsc::HighScoreData d;
    std::string detail;
    CHECK(hsc::ExtractPinMameNv(nv_path, loader, "Template Test", d, detail) == hsc::ExtractionStatus::Ok,
          "Template repeat NVRAM extracts OK");
    CHECK(d.mode_champions.size() == 3 &&
          d.mode_champions[0].label == "Buy-In High Score #1" &&
          d.mode_champions[1].label == "Buy-In High Score #2" &&
          d.mode_champions[2].label == "Buy-In High Score #3" &&
          d.mode_champions[0].value_formatted == "2,600,000,000",
          "Repeat {#} placeholder expands to #1..#3 cleanly without duplicate suffix");

    // Verify both HUD and DMD render 2-page cards with long labels + billion-scale mode scores cleanly
    const auto real_assets = hsc::FindDefaultAssetsDir();
    for (auto st : { hsc::CardStyle::FloatingHUD, hsc::CardStyle::TranslucentDMD }) {
        hsc::RenderSettings cfg;
        cfg.style = st;
        cfg.background_opacity = 65;
        std::vector<uint8_t> apng;
        std::string rerr;
        CHECK(hsc::RenderHighScoreCardApng(d, cfg, real_assets, apng, rerr) && !apng.empty(),
              "Renders billion-scale Buy-In mode champions cleanly in both styles");
    }

    std::filesystem::remove_all(tmp, ec);
}

} // namespace

int main() {
    TestSha256AndContentHash();
    TestSyntheticNvramDecoderAndMultiNv();
    TestVPRegExtractorFull();
    TestFreeTypeRenderersAndCompactApng();
    TestAtomicWriteAndThemeYamlSync();
    TestLocalFixturesIfPresent();
    TestStateCacheAndFastSkip();
    TestEnableForTableAndBatchGenerator();
    TestPagedUiMenuLayout();
    TestRepeatTemplateAndModeFormatting();

    if (g_failures > 0) {
        std::cerr << "\nTOTAL FAILURES: " << g_failures << "\n";
        return 1;
    }
    std::cout << "\nALL TESTS PASSED\n";
    return 0;
}
