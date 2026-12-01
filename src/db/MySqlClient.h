#pragma once

#include "../core/PhaseTypes.h"
#include <mutex>
#include <string>
#include <vector>

struct MYSQL;

namespace phaser {

class MySqlClient {
public:
    MySqlClient();
    ~MySqlClient();

    MySqlClient(const MySqlClient&) = delete;
    MySqlClient& operator=(const MySqlClient&) = delete;

    bool TestConnection(const DbConfig& cfg, std::string& out_msg);
    bool Connect(const DbConfig& cfg, std::string& out_msg);
    void Disconnect();
    bool IsConnected() const;

    bool FetchZoneOverview(std::vector<ZoneSummary>& out_zones, std::string& out_err);

    bool LoadZoneWorkspace(
        uint32_t zone_id,
        uint32_t optional_map_id,
        ZoneWorkspace& out_ws,
        std::string& out_err);

    bool LoadSpawnsByMap(
        uint32_t map_id,
        bool legacy_mask_only,
        std::vector<SpawnPhaseRow>& out_spawns,
        std::string& out_err);

    bool LoadTerrainSwapsByMap(
        uint32_t map_id,
        std::vector<TerrainSwapDefaultRow>& out_defaults,
        std::vector<TerrainWorldMapRow>& out_worldmaps,
        std::vector<ConditionRow>& out_conds,
        std::string& out_err);

    bool ApplyWorkspaceToDb(const ZoneWorkspace& ws, std::string& out_err);

private:
    MYSQL* OpenRaw(const DbConfig& cfg, std::string& out_err) const;
    std::string Escape(MYSQL* conn, const std::string& s) const;
    bool Exec(MYSQL* conn, const std::string& sql, std::string& out_err) const;

    bool QueryConditions(
        MYSQL* conn,
        const std::string& where_order,
        std::vector<ConditionRow>& out_rows,
        std::string& out_err) const;

    mutable std::mutex mutex_;
    MYSQL* conn_ = nullptr;
};

} // namespace phaser
