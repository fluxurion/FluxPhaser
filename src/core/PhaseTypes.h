#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace phaser {

enum class Lang { En = 0, Hu = 1 };
enum class Theme { Dark = 0, Light = 1 };

struct EnumOption {
    int value = 0;
    std::string label;
    std::string comment;
};

struct ConditionFieldMeta {
    std::string label_en;
    std::string label_hu;
};

struct ConditionTypeMeta {
    bool has_value1 = false;
    bool has_value2 = false;
    bool has_value3 = false;
    bool has_target = true;
    ConditionFieldMeta value1;
    ConditionFieldMeta value2;
    ConditionFieldMeta value3;
};

// HeronCore `phase_definitions` table
struct PhaseDefinitionRow {
    uint32_t zone_id = 0;
    uint16_t entry = 1;
    uint64_t phasemask = 0;
    std::string phase_id;          // space-separated Phase IDs e.g. "2407 10277"
    uint16_t preload_map_id = 0;   // TerrainSwapMap in OnAreaChange / OnConditionChange
    uint16_t visible_map_id = 0;
    uint16_t ui_worldmap_area_id = 0;
    uint8_t flags = 0;             // PhasingFlags: 0x01 OVERWRITE, 0x02 NO_MORE, 0x04 NEGATE
    std::string comment;
};

// HeronCore `phase_area` table (+ `disables` sourceType=11)
struct PhaseAreaRow {
    uint32_t area_id = 0;
    uint32_t phase_id = 169;
    std::string comment;
    bool disabled = false;
};

// Optional `phase_name` registry
struct PhaseNameRow {
    uint32_t id = 0;
    std::string name;
};

// HeronCore `terrain_swap_defaults` table
struct TerrainSwapDefaultRow {
    uint32_t map_id = 0;
    uint32_t terrain_swap_map = 0;
    std::string comment;
};

// HeronCore `terrain_worldmap` table
struct TerrainWorldMapRow {
    uint32_t terrain_swap_map = 0;
    uint32_t world_map_area = 0;
    std::string comment;
};

// HeronCore `spell_phase` table
struct SpellPhaseRow {
    uint32_t spell_id = 0;
    uint64_t phasemask = 0;
    uint16_t terrain_swap_map = 0;
    int32_t phase_id = 0;
};

// Spawn batch helper (`creature`, `gameobject`, `conversation`, `eventobject`)
struct SpawnPhaseBatch {
    std::string table = "creature";       // creature | gameobject | conversation | eventobject
    std::string filter_mode = "entry";    // guid_list | entry | zone_id | area_id
    std::string filter_value;             // e.g. "12345" or "101,102"
    std::string phase_id;                 // space-separated phase IDs e.g. "2407"
    uint32_t phase_mask = 1;
};

// Individual NPC (`creature`) or GameObject (`gameobject`) spawn row in a zone
struct ZoneSpawnRow {
    bool is_gameobject = false;    // false = creature, true = gameobject
    uint64_t guid = 0;
    uint32_t entry = 0;
    std::string name;
    uint16_t map = 0;
    uint32_t zone_id = 0;
    uint32_t area_id = 0;
    uint32_t phase_mask = 1;
    std::string phase_id = "169";
    std::string orig_phase_id = "169";
    uint32_t orig_phase_mask = 1;
    float pos_x = 0.0f;
    float pos_y = 0.0f;
    float pos_z = 0.0f;
    float orientation = 0.0f;
    int32_t spawn_time = 300;
    bool is_new = false;
    bool dirty = false;
    bool marked_delete = false;
};

// HeronCore `conditions` row for SourceType 23 (PHASE_DEFINITION) or 35 (TERRAIN_SWAP)
struct PhaseConditionRow {
    int32_t source_type = 23;     // 23 = PHASE_DEFINITION, 35 = TERRAIN_SWAP
    uint32_t source_group = 0;    // zoneId for 23, 0 for 35
    int32_t source_entry = 1;     // phase_definitions.entry for 23, TerrainSwapMap for 35
    uint32_t source_id = 0;
    uint32_t else_group = 0;
    int32_t condition_type = 8;   // e.g. 8=QUESTREWARDED, 9=QUESTTAKEN, 14=QUEST_NONE
    uint8_t condition_target = 0;
    int32_t value1 = 0;
    int32_t value2 = 0;
    int32_t value3 = 0;
    bool negative = false;
    uint32_t error_text_id = 0;
    std::string script_name;
    std::string comment;
};

struct PhasePreset {
    std::string id;
    std::string name_en;
    std::string name_hu;
    std::string desc_en;
    std::string desc_hu;
    std::string category;
    std::vector<PhaseDefinitionRow> phase_defs;
    std::vector<PhaseAreaRow> phase_areas;
    std::vector<PhaseNameRow> phase_names;
    std::vector<TerrainSwapDefaultRow> terrain_swaps;
    std::vector<TerrainWorldMapRow> terrain_worldmaps;
    std::vector<PhaseConditionRow> conditions;
};

// Summary of an existing zone in `phase_definitions`
struct ZonePhaseSummary {
    uint32_t zone_id = 0;
    int phase_count = 0;
    std::string sample_phases;
    std::string sample_comment;
};

struct DbConfig {
    std::string host = "127.0.0.1";
    uint16_t port = 3306;
    std::string user = "trinity";
    std::string password = "trinity";
    std::string database = "bfa_world";
};

struct AppSettings {
    Lang lang = Lang::En;
    Theme theme = Theme::Dark;
    DbConfig db;
    bool has_saved_db = false;
    bool create_phase_name_table = true;
    std::string heroncore_updates_dir = "E:/heroncore/sql/updates/world";
};

} // namespace phaser
