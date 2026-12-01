#include "core/ConditionMeta.h"
#include "core/PhaseValidator.h"
#include "core/SqlGenerator.h"
#include "core/SqlParser.h"
#include "platform/WinPlatform.h"
#include "ui/AppWindow.h"

#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>

namespace {

int RunSelfTest() {
    using namespace phaser;
    std::cout << "Running FluxPhaser self-tests..." << std::endl;

    // 1. All 77 HeronCore condition types (0..76)
    const auto& conds = GetAllConditionTypes();
    if (conds.size() != 77) {
        std::cerr << "FAIL: Expected 77 HeronCore condition types, got " << conds.size() << std::endl;
        return 1;
    }
    auto meta47 = GetConditionFieldMeta(47);
    auto meta72 = GetConditionFieldMeta(72);
    if (!meta47.val1.used || !meta72.val1.used || !meta72.val2.used) {
        std::cerr << "FAIL: Condition metadata incomplete" << std::endl;
        return 1;
    }

    // 2. Quest-Gate presets & Quest Range
    auto qr = MakeQuestRange(23, 4714, 2, 0, 14098, 14154, true);
    if (qr.size() != 2 || qr[0].condition_type != 8 || qr[0].negative != false ||
        qr[1].condition_type != 8 || qr[1].negative != true) {
        std::cerr << "FAIL: MakeQuestRange returned unexpected conditions" << std::endl;
        return 1;
    }

    // 3. Audit diagnostics
    ZoneWorkspace ws;
    ws.zone_id = 4714;
    ws.map_id = 654;
    PhaseDefinitionRow p1;
    p1.zone_id = 4714;
    p1.entry = 1;
    p1.phase_id = "170";
    p1.flags = PHASE_FLAG_OVERWRITE_EXISTING | PHASE_FLAG_NEGATE_PHASE;
    p1.preload_map_id = 654;
    ws.phase_defs.push_back(p1);
    auto issues = AuditWorkspace(ws);
    bool found_flag_err = false;
    bool found_legacy_map = false;
    for (const auto& it : issues) {
        if (it.fix_action == "fix-flag-conflict") found_flag_err = true;
        if (it.fix_action == "fix-clear-legacy-terrain") found_legacy_map = true;
    }
    if (!found_flag_err || !found_legacy_map) {
        std::cerr << "FAIL: AuditWorkspace did not flag conflict or legacy map" << std::endl;
        return 1;
    }

    // 4. Round-trip Generate -> Parse
    ws.phase_defs[0].flags = PHASE_FLAG_OVERWRITE_EXISTING;
    ws.phase_defs[0].preload_map_id = 0;
    ws.phase_conds = qr;
    ws.terrain_defaults.push_back({654, 655});
    ws.terrain_worldmaps.push_back({655, 539});
    ws.terrain_conds.push_back(MakeQuestTaken(35, 0, 655, 0, 14098));
    ws.phase_areas.push_back({4755, 171, false});

    std::string sql = GenerateWorkspaceSql(ws, true);
    ZoneWorkspace rt = ParsePhasingSql(sql);
    if (rt.phase_defs.size() != 1 || rt.phase_conds.size() != 2 ||
        rt.terrain_defaults.size() != 1 || rt.terrain_worldmaps.size() != 1 ||
        rt.terrain_conds.size() != 1 || rt.phase_areas.size() != 1) {
        std::cerr << "FAIL: SQL round-trip mismatch" << std::endl;
        return 1;
    }

    // 5. Real HeronCore SQL update files (if present)
    namespace fs = std::filesystem;
    const char* samples[] = {
        "E:/Heroncore/sql/updates/world/0211_world_gilneas_phase_definitions_and_terrain.sql",
        "E:/Heroncore/sql/updates/world/0213_world_ebon_hold_phase_definitions.sql",
        "E:/Heroncore/sql/updates/world/0075_world_silithus_wound_zone_9310_phasing.sql",
    };
    for (const char* p : samples) {
        if (fs::exists(p)) {
            std::string content, err;
            if (!ReadTextFileUtf8(p, content, err)) {
                std::cerr << "FAIL reading " << p << ": " << err << std::endl;
                return 1;
            }
            ZoneWorkspace parsed = ParsePhasingSql(content);
            if (parsed.phase_defs.empty() && parsed.phase_areas.empty()) {
                std::cerr << "FAIL parsing " << p << ": zero phasing rows" << std::endl;
                return 1;
            }
            std::cout << "Parsed " << fs::path(p).filename().string()
                      << ": phase_defs=" << parsed.phase_defs.size()
                      << ", conds23=" << parsed.phase_conds.size()
                      << ", terrain_defs=" << parsed.terrain_defaults.size()
                      << ", conds35=" << parsed.terrain_conds.size()
                      << ", phase_area=" << parsed.phase_areas.size() << std::endl;
        }
    }

    std::cout << "All FluxPhaser self-tests PASSED!" << std::endl;
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    bool self_test = false;
    bool smoke_test = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--self-test") self_test = true;
        else if (arg == "--smoke-test") smoke_test = true;
    }

    if (self_test || smoke_test) {
        phaser::AttachParentConsoleForCli();
    }

    if (self_test) {
        return RunSelfTest();
    }

    phaser::AppWindow app;
    return app.Run(smoke_test);
}
