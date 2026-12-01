#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace phaser {

enum class Lang {
    En = 0,
    Hu = 1,
};

enum class Theme {
    Dark = 0,
    Light = 1,
};

enum PhaseDefinitionFlags : uint8_t {
    PHASE_FLAG_OVERWRITE_EXISTING = 0x01,
    PHASE_FLAG_NO_MORE_PHASES     = 0x02,
    PHASE_FLAG_NEGATE_PHASE       = 0x04,
};

struct PhaseDefinitionRow {
    uint32_t zone_id = 0;
    uint16_t entry = 1;
    uint64_t phasemask = 0;
    std::string phase_id; // space-separated PhaseIds e.g. "170" or "2407 10277"
    uint16_t preload_map_id = 0;
    uint16_t visible_map_id = 0;
    uint16_t ui_world_map_area_id = 0;
    uint8_t flags = 0;
    std::string comment;
};

// HeronCore 14-column conditions (with Comment, no ErrorType)
struct ConditionRow {
    int32_t source_type = 23; // 23 = PHASE_DEFINITION, 35 = TERRAIN_SWAP
    uint32_t source_group = 0; // zoneId for type 23; 0 for type 35
    int32_t source_entry = 0;  // phase_definitions.entry for 23; TerrainSwapMap for 35
    uint32_t source_id = 0;
    uint32_t else_group = 0;
    int32_t condition_type = 0;
    uint8_t condition_target = 0;
    uint32_t val1 = 0;
    uint32_t val2 = 0;
    uint32_t val3 = 0;
    bool negative = false;
    uint32_t error_text_id = 0;
    std::string script_name;
    std::string comment;
};

struct PhaseAreaRow {
    uint32_t area_id = 0;
    uint32_t phase_id = 0;
    bool marked_delete = false;
};

struct TerrainSwapDefaultRow {
    uint32_t map_id = 0;
    uint32_t terrain_swap_map = 0;
};

struct TerrainWorldMapRow {
    uint32_t terrain_swap_map = 0;
    uint32_t world_map_area = 0;
};

struct SpawnPhaseRow {
    bool is_gameobject = false;
    uint64_t guid = 0;
    uint32_t entry = 0;
    std::string name;
    uint32_t map = 0;
    uint32_t zone_id = 0;
    uint32_t area_id = 0;
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    uint32_t orig_phase_mask = 1;
    std::string orig_phase_id;
    uint32_t phase_mask = 1;
    std::string phase_id;

    bool Modified() const {
        return phase_mask != orig_phase_mask || phase_id != orig_phase_id;
    }
};

struct AuditIssue {
    std::string severity; // "error", "warn", "info"
    std::string category;
    std::string message;
    std::string fix_action; // optional quick-fix id
    uint16_t fix_entry = 0;
};

struct ZoneSummary {
    uint32_t zone_id = 0;
    uint32_t phase_count = 0;
    std::string sample_comment;
};

struct ZoneWorkspace {
    uint32_t zone_id = 0;
    uint32_t map_id = 0;
    std::vector<PhaseDefinitionRow> phase_defs;
    std::vector<ConditionRow> phase_conds;   // SourceType = 23
    std::vector<TerrainSwapDefaultRow> terrain_defaults;
    std::vector<TerrainWorldMapRow> terrain_worldmaps;
    std::vector<ConditionRow> terrain_conds; // SourceType = 35
    std::vector<PhaseAreaRow> phase_areas;
    std::vector<SpawnPhaseRow> spawns;

    bool include_phases_in_sql = true;
    bool include_terrain_in_sql = true;
    bool include_phase_area_in_sql = true;
    bool include_spawns_in_sql = true;
    bool include_catchall_phasemask_cleanup = false;
};

struct DbConfig {
    std::string host = "127.0.0.1";
    uint16_t port = 3306;
    std::string user = "trinity";
    std::string password = "trinity";
    std::string database = "world";
};

struct RecentZone {
    uint32_t zone_id = 0;
    uint32_t map_id = 0;
    size_t phase_count = 0;
    size_t cond_count = 0;
    std::string summary;
    int64_t timestamp = 0;
};

struct AppSettings {
    Lang lang = Lang::En;
    Theme theme = Theme::Dark;
    DbConfig db;
    bool has_saved_db = false;
};

} // namespace phaser
