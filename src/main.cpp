#include "core/I18n.h"
#include "core/PhaseMetadata.h"
#include "core/PhasePresets.h"
#include "core/PhaseSqlGenerator.h"
#include "platform/WinPlatform.h"
#include "ui/AppWindow.h"

#include <iostream>
#include <string>

namespace {

int RunSelfTests() {
    using namespace phaser;
    std::cout << "Running FluxPhaser C++ self-tests..." << std::endl;

    if (GetConditionTypes().size() != 77) return 10;
    if (!IsAllowedForPhaseDefinition(8)) return 11;
    if (!IsAllowedForPhaseDefinition(14)) return 12;
    if (IsAllowedForPhaseDefinition(72)) return 13; // QUESTSTATE not in HeronCore PhaseDef whitelist
    if (GetPhasePresets().size() != 5) return 14;

    PhaseWorkspaceData ws;
    ws.phase_names.push_back({2407, "Quest Stage Phase"});
    ws.include_phase_name_sql = true;
    ws.clear_phase_area_for_zones = true;
    ws.update_title = "Gilneas - test phase update";
    ws.phase_defs.push_back({8490, 1, 0, "2407", 0, 0, 0, 0x01, "Zone phase test"});
    ws.phase_areas.push_back({8717, 169, "Default area phase", true});
    ws.terrain_swaps.push_back({1643, 1945, "Kul Tiras swap"});
    ws.terrain_worldmaps.push_back({1945, 1161, "Boralus map"});
    ws.spell_phases.push_back({74391, 0, 0, 2407});
    ws.conditions.push_back({23, 8490, 1, 0, 0, 8, 0, 50001, 0, 0, false, 0, "", "Quest rewarded"});
    ws.conditions.push_back({35, 0, 1945, 0, 0, 8, 0, 52000, 0, 0, false, 0, "", "Terrain swap cond"});
    ws.spawn_batches.push_back({"creature", "entry", "12345", "2407", 1});

    std::string sql = GenerateFullPhasingSQL(ws, true);
    if (sql.find("`phase_definitions`") == std::string::npos) return 20;
    if (sql.find("DELETE FROM `phase_definitions` WHERE `zoneId` IN (8490);") == std::string::npos) return 21;
    if (sql.find("DELETE FROM `phase_area` WHERE `AreaId` IN (8490, 8717);") == std::string::npos) return 22;
    if (sql.find("`phase_name`") == std::string::npos) return 23;
    if (sql.find("`disables`") == std::string::npos) return 24;
    if (sql.find("`terrain_swap_defaults`") == std::string::npos) return 25;
    if (sql.find("`terrain_worldmap`") == std::string::npos) return 26;
    if (sql.find("`spell_phase`") == std::string::npos) return 27;
    if (sql.find("UPDATE `creature` SET `PhaseId` = '2407'") == std::string::npos) return 28;
    if (sql.find("DELETE FROM `conditions` WHERE `SourceTypeOrReferenceId` = 23 AND `SourceGroup` IN (8490);") == std::string::npos) return 29;

    auto stmts = SplitSqlStatements(sql);
    if (stmts.size() < 14) return 30;
    if (HighlightSqlToRml(sql).find("sql-kw") == std::string::npos) return 31;
    if (Tr(Lang::Hu, "navPhaseDefs").empty()) return 32;
    if (SanitizeUpdateSlug("Gilneas Zone Phases!") != "gilneas_zone_phases") return 33;
    std::string next_upd = DetectNextHeronCoreUpdateNumber("E:/heroncore/sql/updates/world");
    if (next_upd.size() != 4) return 34;

    std::cout << "All FluxPhaser self-tests PASSED! (" << stmts.size() << " SQL statements)" << std::endl;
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
    if (self_test) return RunSelfTests();

    phaser::AppWindow app;
    return app.Run(smoke_test);
}
