#pragma once

#include "PhaseTypes.h"
#include <string>
#include <vector>

namespace phaser {

std::string EscapeSqlString(const std::string& s);
std::string EscapeXml(const std::string& s);

struct PhaseWorkspaceData {
    std::vector<uint32_t> clear_phase_area_ids;
    std::vector<PhaseDefinitionRow> phase_defs;
    std::vector<PhaseAreaRow> phase_areas;
    std::vector<PhaseNameRow> phase_names;
    std::vector<TerrainSwapDefaultRow> terrain_swaps;
    std::vector<TerrainWorldMapRow> terrain_worldmaps;
    std::vector<SpellPhaseRow> spell_phases;
    std::vector<PhaseConditionRow> conditions;
    std::vector<SpawnPhaseBatch> spawn_batches;
    std::vector<ZoneSpawnRow> zone_spawns;
    bool include_create_phase_name = true;
    bool include_phase_name_sql = false;
    bool clear_phase_area_for_zones = false;
    std::string update_title;
};

std::string GenerateFullPhasingSQL(const PhaseWorkspaceData& data, bool include_header = true);
std::string HighlightSqlToRml(const std::string& sql);
std::vector<std::string> SplitSqlStatements(const std::string& sql);

std::string DetectNextHeronCoreUpdateNumber(const std::string& updates_dir);
std::string SanitizeUpdateSlug(const std::string& raw);

} // namespace phaser
