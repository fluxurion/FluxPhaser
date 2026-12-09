#pragma once

#include "../core/PhaseTypes.h"
#include <mutex>
#include <string>
#include <vector>

struct MYSQL;

namespace phaser {

struct SqlExecResult {
    bool ok = false;
    int executed_statements = 0;
    uint64_t total_affected_rows = 0;
    std::string message;
    std::string failed_statement;
};

class MySqlClient {
public:
    MySqlClient();
    ~MySqlClient();

    MySqlClient(const MySqlClient&) = delete;
    MySqlClient& operator=(const MySqlClient&) = delete;

    bool TestConnection(const DbConfig& cfg, std::string& out_message);
    bool Connect(const DbConfig& cfg, std::string& out_message);
    void Disconnect();
    bool IsConnected() const;

    bool LoadPhaseDefinitions(
        const std::string& filter,
        std::vector<PhaseDefinitionRow>& out_defs,
        std::vector<PhaseConditionRow>& out_conds,
        std::string& out_error);

    bool LoadZonesSummary(
        std::vector<ZonePhaseSummary>& out_zones,
        std::string& out_error);

    bool LoadZoneExact(
        uint32_t zone_id,
        std::vector<PhaseDefinitionRow>& out_defs,
        std::vector<PhaseConditionRow>& out_conds,
        std::vector<PhaseAreaRow>& out_areas,
        std::string& out_error);

    bool LoadZoneSpawns(
        uint32_t zone_id,
        const std::vector<uint32_t>& phase_ids,
        std::vector<ZoneSpawnRow>& out_spawns,
        std::string& out_error,
        uint64_t creature_id = 0,
        bool by_guid = false);

    bool FindCreatureSpawns(uint64_t id, bool by_guid, std::vector<ZoneSpawnRow>& out_spawns, std::string& out_error);

    bool LoadPhaseAreas(
        const std::string& filter,
        std::vector<PhaseAreaRow>& out_areas,
        std::string& out_error);

    bool LoadTerrainSwaps(
        std::vector<TerrainSwapDefaultRow>& out_swaps,
        std::vector<TerrainWorldMapRow>& out_worldmaps,
        std::vector<PhaseConditionRow>& out_conds,
        std::string& out_error);

    bool LoadSpellPhases(
        std::vector<SpellPhaseRow>& out_spells,
        std::string& out_error);

    bool LoadPhaseNames(
        std::vector<PhaseNameRow>& out_names,
        bool& out_table_exists,
        std::string& out_error);

    SqlExecResult ExecuteSqlBatch(const std::string& sql_script);

private:
    MYSQL* OpenRawConnection(const DbConfig& cfg, std::string& out_error) const;
    std::string Escape(MYSQL* conn, const std::string& s) const;
    bool QueryConditions(MYSQL* conn, const std::string& where_sql, std::vector<PhaseConditionRow>& out_rows, std::string& out_error) const;

    mutable std::mutex mutex_;
    MYSQL* conn_ = nullptr;
};

} // namespace phaser
