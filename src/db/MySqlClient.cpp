#include "MySqlClient.h"
#include "../core/SqlGenerator.h"

#include <mysql.h>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>

namespace phaser {

namespace {

std::string SafeStr(const char* p, unsigned long len) {
    return p ? std::string(p, len) : "";
}

int64_t SafeI64(const char* p) {
    return p ? std::strtoll(p, nullptr, 10) : 0;
}

uint64_t SafeU64(const char* p) {
    return p ? std::strtoull(p, nullptr, 10) : 0;
}

uint32_t SafeU32(const char* p) {
    return p ? static_cast<uint32_t>(std::strtoull(p, nullptr, 10)) : 0;
}

float SafeF32(const char* p) {
    return p ? std::strtof(p, nullptr) : 0.0f;
}

} // namespace

MySqlClient::MySqlClient() {
    mysql_library_init(0, nullptr, nullptr);
}

MySqlClient::~MySqlClient() {
    Disconnect();
    mysql_library_end();
}

MYSQL* MySqlClient::OpenRaw(const DbConfig& cfg, std::string& out_err) const {
    MYSQL* m = mysql_init(nullptr);
    if (!m) { out_err = "mysql_init failed"; return nullptr; }
    unsigned int timeout = 5;
    mysql_options(m, MYSQL_OPT_CONNECT_TIMEOUT, &timeout);
    mysql_options(m, MYSQL_SET_CHARSET_NAME, "utf8mb4");
    if (!mysql_real_connect(m, cfg.host.c_str(), cfg.user.c_str(), cfg.password.c_str(), cfg.database.c_str(), cfg.port, nullptr, 0)) {
        out_err = std::string("Connection failed: ") + mysql_error(m);
        mysql_close(m);
        return nullptr;
    }
    return m;
}

std::string MySqlClient::Escape(MYSQL* conn, const std::string& s) const {
    std::string out(s.size() * 2 + 1, '\0');
    unsigned long len = mysql_real_escape_string(conn, out.data(), s.c_str(), static_cast<unsigned long>(s.size()));
    out.resize(len);
    return out;
}

bool MySqlClient::Exec(MYSQL* conn, const std::string& sql, std::string& out_err) const {
    if (mysql_real_query(conn, sql.c_str(), static_cast<unsigned long>(sql.size())) != 0) {
        out_err = std::string("Query failed: ") + mysql_error(conn);
        return false;
    }
    return true;
}

bool MySqlClient::TestConnection(const DbConfig& cfg, std::string& out_msg) {
    std::string err;
    MYSQL* m = OpenRaw(cfg, err);
    if (!m) { out_msg = err; return false; }
    mysql_close(m);
    out_msg = "Connection successful";
    return true;
}

bool MySqlClient::Connect(const DbConfig& cfg, std::string& out_msg) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (conn_) { mysql_close(conn_); conn_ = nullptr; }
    std::string err;
    MYSQL* m = OpenRaw(cfg, err);
    if (!m) { out_msg = err; return false; }
    conn_ = m;
    out_msg = "Connected to " + cfg.host + ":" + std::to_string(cfg.port) + " / " + cfg.database;
    return true;
}

void MySqlClient::Disconnect() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (conn_) { mysql_close(conn_); conn_ = nullptr; }
}

bool MySqlClient::IsConnected() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return conn_ != nullptr;
}

bool MySqlClient::QueryConditions(
    MYSQL* conn,
    const std::string& where_order,
    std::vector<ConditionRow>& out_rows,
    std::string& out_err) const {
    out_rows.clear();
    std::string sql =
        "SELECT SourceTypeOrReferenceId, SourceGroup, SourceEntry, SourceId, ElseGroup, "
        "ConditionTypeOrReference, ConditionTarget, ConditionValue1, ConditionValue2, ConditionValue3, "
        "NegativeCondition, ErrorTextId, COALESCE(ScriptName, ''), COALESCE(Comment, '') "
        "FROM conditions " + where_order;
    if (!Exec(conn, sql, out_err)) {
        // Fallback if Comment column doesn't exist
        sql = "SELECT SourceTypeOrReferenceId, SourceGroup, SourceEntry, SourceId, ElseGroup, "
              "ConditionTypeOrReference, ConditionTarget, ConditionValue1, ConditionValue2, ConditionValue3, "
              "NegativeCondition, ErrorTextId, COALESCE(ScriptName, ''), '' "
              "FROM conditions " + where_order;
        if (!Exec(conn, sql, out_err)) return false;
    }

    MYSQL_RES* res = mysql_store_result(conn);
    if (!res) { out_err = mysql_error(conn); return false; }
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != nullptr) {
        unsigned long* lens = mysql_fetch_lengths(res);
        ConditionRow c;
        c.source_type = static_cast<int32_t>(SafeI64(row[0]));
        c.source_group = SafeU32(row[1]);
        c.source_entry = static_cast<int32_t>(SafeI64(row[2]));
        c.source_id = SafeU32(row[3]);
        c.else_group = SafeU32(row[4]);
        c.condition_type = static_cast<int32_t>(SafeI64(row[5]));
        c.condition_target = static_cast<uint8_t>(SafeU32(row[6]));
        c.val1 = SafeU32(row[7]);
        c.val2 = SafeU32(row[8]);
        c.val3 = SafeU32(row[9]);
        c.negative = SafeU32(row[10]) != 0;
        c.error_text_id = SafeU32(row[11]);
        c.script_name = SafeStr(row[12], lens[12]);
        c.comment = SafeStr(row[13], lens[13]);
        out_rows.push_back(std::move(c));
    }
    mysql_free_result(res);
    return true;
}

bool MySqlClient::FetchZoneOverview(std::vector<ZoneSummary>& out_zones, std::string& out_err) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_err = "Not connected to database"; return false; }
    out_zones.clear();

    const std::string sql =
        "SELECT zoneId, COUNT(*) AS cnt, COALESCE(MIN(comment), '') "
        "FROM phase_definitions GROUP BY zoneId ORDER BY zoneId ASC";
    if (!Exec(conn_, sql, out_err)) return false;

    MYSQL_RES* res = mysql_store_result(conn_);
    if (!res) { out_err = mysql_error(conn_); return false; }
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != nullptr) {
        unsigned long* lens = mysql_fetch_lengths(res);
        out_zones.push_back({SafeU32(row[0]), SafeU32(row[1]), SafeStr(row[2], lens[2])});
    }
    mysql_free_result(res);
    return true;
}

bool MySqlClient::LoadZoneWorkspace(
    uint32_t zone_id,
    uint32_t optional_map_id,
    ZoneWorkspace& out_ws,
    std::string& out_err) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_err = "Not connected to database"; return false; }

    out_ws = ZoneWorkspace{};
    out_ws.zone_id = zone_id;
    out_ws.map_id = optional_map_id;

    // 1. phase_definitions
    {
        std::string sql =
            "SELECT zoneId, entry, phasemask, COALESCE(phaseId, ''), PreloadMapID, VisibleMapID, "
            "UiWorldMapAreaID, flags, COALESCE(comment, '') "
            "FROM phase_definitions WHERE zoneId = " + std::to_string(zone_id) + " ORDER BY entry ASC";
        if (!Exec(conn_, sql, out_err)) return false;
        MYSQL_RES* res = mysql_store_result(conn_);
        if (!res) { out_err = mysql_error(conn_); return false; }
        MYSQL_ROW row;
        while ((row = mysql_fetch_row(res)) != nullptr) {
            unsigned long* lens = mysql_fetch_lengths(res);
            PhaseDefinitionRow pd;
            pd.zone_id = SafeU32(row[0]);
            pd.entry = static_cast<uint16_t>(SafeU32(row[1]));
            pd.phasemask = SafeU64(row[2]);
            pd.phase_id = SafeStr(row[3], lens[3]);
            pd.preload_map_id = static_cast<uint16_t>(SafeU32(row[4]));
            pd.visible_map_id = static_cast<uint16_t>(SafeU32(row[5]));
            pd.ui_world_map_area_id = static_cast<uint16_t>(SafeU32(row[6]));
            pd.flags = static_cast<uint8_t>(SafeU32(row[7]));
            pd.comment = SafeStr(row[8], lens[8]);
            out_ws.phase_defs.push_back(std::move(pd));
        }
        mysql_free_result(res);
    }

    // 2. conditions (SourceType = 23)
    if (!QueryConditions(conn_, "WHERE SourceTypeOrReferenceId = 23 AND SourceGroup = " + std::to_string(zone_id) + " ORDER BY SourceEntry, ElseGroup", out_ws.phase_conds, out_err)) {
        return false;
    }

    // 3. phase_area
    {
        std::string sql = "SELECT AreaId, PhaseId FROM phase_area WHERE AreaId = " + std::to_string(zone_id);
        if (Exec(conn_, sql, out_err)) {
            if (MYSQL_RES* res = mysql_store_result(conn_)) {
                MYSQL_ROW row;
                while ((row = mysql_fetch_row(res)) != nullptr) {
                    out_ws.phase_areas.push_back({SafeU32(row[0]), SafeU32(row[1]), false});
                }
                mysql_free_result(res);
            }
        }
    }

    // 4. Spawns (creatures + gameobjects in zone/area)
    auto load_spawns = [&](const std::string& c_where, const std::string& g_where) {
        std::string csql =
            "SELECT c.guid, c.id, COALESCE(w.Name1, CONCAT('NPC #', c.id)), c.map, c.zoneId, c.areaId, "
            "c.position_x, c.position_y, c.position_z, c.phaseMask, COALESCE(c.PhaseId, '') "
            "FROM creature c LEFT JOIN creature_template_wdb w ON w.Entry = c.id " + c_where + " ORDER BY c.guid LIMIT 1500";
        if (Exec(conn_, csql, out_err)) {
            if (MYSQL_RES* res = mysql_store_result(conn_)) {
                MYSQL_ROW row;
                while ((row = mysql_fetch_row(res)) != nullptr) {
                    unsigned long* lens = mysql_fetch_lengths(res);
                    SpawnPhaseRow sp;
                    sp.is_gameobject = false;
                    sp.guid = SafeU64(row[0]);
                    sp.entry = SafeU32(row[1]);
                    sp.name = SafeStr(row[2], lens[2]);
                    sp.map = SafeU32(row[3]);
                    sp.zone_id = SafeU32(row[4]);
                    sp.area_id = SafeU32(row[5]);
                    sp.x = SafeF32(row[6]);
                    sp.y = SafeF32(row[7]);
                    sp.z = SafeF32(row[8]);
                    sp.orig_phase_mask = sp.phase_mask = SafeU32(row[9]);
                    sp.orig_phase_id = sp.phase_id = SafeStr(row[10], lens[10]);
                    if (out_ws.map_id == 0 && sp.map > 0) out_ws.map_id = sp.map;
                    out_ws.spawns.push_back(std::move(sp));
                }
                mysql_free_result(res);
            }
        }

        std::string gsql =
            "SELECT g.guid, g.id, COALESCE(gt.name, CONCAT('GO #', g.id)), g.map, g.zoneId, g.areaId, "
            "g.position_x, g.position_y, g.position_z, g.phaseMask, COALESCE(g.PhaseId, '') "
            "FROM gameobject g LEFT JOIN gameobject_template gt ON gt.entry = g.id " + g_where + " ORDER BY g.guid LIMIT 1000";
        if (Exec(conn_, gsql, out_err)) {
            if (MYSQL_RES* res = mysql_store_result(conn_)) {
                MYSQL_ROW row;
                while ((row = mysql_fetch_row(res)) != nullptr) {
                    unsigned long* lens = mysql_fetch_lengths(res);
                    SpawnPhaseRow sp;
                    sp.is_gameobject = true;
                    sp.guid = SafeU64(row[0]);
                    sp.entry = SafeU32(row[1]);
                    sp.name = SafeStr(row[2], lens[2]);
                    sp.map = SafeU32(row[3]);
                    sp.zone_id = SafeU32(row[4]);
                    sp.area_id = SafeU32(row[5]);
                    sp.x = SafeF32(row[6]);
                    sp.y = SafeF32(row[7]);
                    sp.z = SafeF32(row[8]);
                    sp.orig_phase_mask = sp.phase_mask = SafeU32(row[9]);
                    sp.orig_phase_id = sp.phase_id = SafeStr(row[10], lens[10]);
                    if (out_ws.map_id == 0 && sp.map > 0) out_ws.map_id = sp.map;
                    out_ws.spawns.push_back(std::move(sp));
                }
                mysql_free_result(res);
            }
        }
    };

    if (zone_id > 0) {
        std::string z = std::to_string(zone_id);
        load_spawns("WHERE (c.zoneId = " + z + " OR c.areaId = " + z + ")", "WHERE (g.zoneId = " + z + " OR g.areaId = " + z + ")");
    } else if (optional_map_id > 0) {
        std::string m = std::to_string(optional_map_id);
        load_spawns("WHERE c.map = " + m, "WHERE g.map = " + m);
    }

    // 5. Terrain swaps for map_id
    if (out_ws.map_id > 0) {
        std::string sql = "SELECT MapId, TerrainSwapMap FROM terrain_swap_defaults WHERE MapId = " + std::to_string(out_ws.map_id);
        if (Exec(conn_, sql, out_err)) {
            if (MYSQL_RES* res = mysql_store_result(conn_)) {
                MYSQL_ROW row;
                while ((row = mysql_fetch_row(res)) != nullptr) {
                    out_ws.terrain_defaults.push_back({SafeU32(row[0]), SafeU32(row[1])});
                }
                mysql_free_result(res);
            }
        }
        if (!out_ws.terrain_defaults.empty()) {
            std::ostringstream in_swaps;
            for (size_t i = 0; i < out_ws.terrain_defaults.size(); ++i) {
                if (i > 0) in_swaps << ",";
                in_swaps << out_ws.terrain_defaults[i].terrain_swap_map;
            }
            std::string wm_sql = "SELECT TerrainSwapMap, WorldMapArea FROM terrain_worldmap WHERE TerrainSwapMap IN (" + in_swaps.str() + ")";
            if (Exec(conn_, wm_sql, out_err)) {
                if (MYSQL_RES* res = mysql_store_result(conn_)) {
                    MYSQL_ROW row;
                    while ((row = mysql_fetch_row(res)) != nullptr) {
                        out_ws.terrain_worldmaps.push_back({SafeU32(row[0]), SafeU32(row[1])});
                    }
                    mysql_free_result(res);
                }
            }
            std::string dummy;
            QueryConditions(conn_, "WHERE SourceTypeOrReferenceId = 35 AND SourceEntry IN (" + in_swaps.str() + ") ORDER BY SourceEntry, ElseGroup", out_ws.terrain_conds, dummy);
        }
    }

    out_err.clear();
    return true;
}

bool MySqlClient::LoadSpawnsByMap(
    uint32_t map_id,
    bool legacy_mask_only,
    std::vector<SpawnPhaseRow>& out_spawns,
    std::string& out_err) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_err = "Not connected to database"; return false; }
    out_spawns.clear();

    std::string mask_cond = legacy_mask_only ? " AND phaseMask > 1" : "";
    std::string csql =
        "SELECT c.guid, c.id, COALESCE(w.Name1, CONCAT('NPC #', c.id)), c.map, c.zoneId, c.areaId, "
        "c.position_x, c.position_y, c.position_z, c.phaseMask, COALESCE(c.PhaseId, '') "
        "FROM creature c LEFT JOIN creature_template_wdb w ON w.Entry = c.id "
        "WHERE c.map = " + std::to_string(map_id) + (legacy_mask_only ? " AND c.phaseMask > 1" : "") + " ORDER BY c.guid LIMIT 2000";
    if (!Exec(conn_, csql, out_err)) return false;
    if (MYSQL_RES* res = mysql_store_result(conn_)) {
        MYSQL_ROW row;
        while ((row = mysql_fetch_row(res)) != nullptr) {
            unsigned long* lens = mysql_fetch_lengths(res);
            SpawnPhaseRow sp;
            sp.is_gameobject = false;
            sp.guid = SafeU64(row[0]);
            sp.entry = SafeU32(row[1]);
            sp.name = SafeStr(row[2], lens[2]);
            sp.map = SafeU32(row[3]);
            sp.zone_id = SafeU32(row[4]);
            sp.area_id = SafeU32(row[5]);
            sp.x = SafeF32(row[6]);
            sp.y = SafeF32(row[7]);
            sp.z = SafeF32(row[8]);
            sp.orig_phase_mask = sp.phase_mask = SafeU32(row[9]);
            sp.orig_phase_id = sp.phase_id = SafeStr(row[10], lens[10]);
            out_spawns.push_back(std::move(sp));
        }
        mysql_free_result(res);
    }

    std::string gsql =
        "SELECT g.guid, g.id, COALESCE(gt.name, CONCAT('GO #', g.id)), g.map, g.zoneId, g.areaId, "
        "g.position_x, g.position_y, g.position_z, g.phaseMask, COALESCE(g.PhaseId, '') "
        "FROM gameobject g LEFT JOIN gameobject_template gt ON gt.entry = g.id "
        "WHERE g.map = " + std::to_string(map_id) + (legacy_mask_only ? " AND g.phaseMask > 1" : "") + " ORDER BY g.guid LIMIT 1000";
    if (Exec(conn_, gsql, out_err)) {
        if (MYSQL_RES* res = mysql_store_result(conn_)) {
            MYSQL_ROW row;
            while ((row = mysql_fetch_row(res)) != nullptr) {
                unsigned long* lens = mysql_fetch_lengths(res);
                SpawnPhaseRow sp;
                sp.is_gameobject = true;
                sp.guid = SafeU64(row[0]);
                sp.entry = SafeU32(row[1]);
                sp.name = SafeStr(row[2], lens[2]);
                sp.map = SafeU32(row[3]);
                sp.zone_id = SafeU32(row[4]);
                sp.area_id = SafeU32(row[5]);
                sp.x = SafeF32(row[6]);
                sp.y = SafeF32(row[7]);
                sp.z = SafeF32(row[8]);
                sp.orig_phase_mask = sp.phase_mask = SafeU32(row[9]);
                sp.orig_phase_id = sp.phase_id = SafeStr(row[10], lens[10]);
                out_spawns.push_back(std::move(sp));
            }
            mysql_free_result(res);
        }
    }
    return true;
}

bool MySqlClient::LoadTerrainSwapsByMap(
    uint32_t map_id,
    std::vector<TerrainSwapDefaultRow>& out_defaults,
    std::vector<TerrainWorldMapRow>& out_worldmaps,
    std::vector<ConditionRow>& out_conds,
    std::string& out_err) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_err = "Not connected to database"; return false; }
    out_defaults.clear();
    out_worldmaps.clear();
    out_conds.clear();

    std::string sql = "SELECT MapId, TerrainSwapMap FROM terrain_swap_defaults WHERE MapId = " + std::to_string(map_id);
    if (!Exec(conn_, sql, out_err)) return false;
    if (MYSQL_RES* res = mysql_store_result(conn_)) {
        MYSQL_ROW row;
        while ((row = mysql_fetch_row(res)) != nullptr) {
            out_defaults.push_back({SafeU32(row[0]), SafeU32(row[1])});
        }
        mysql_free_result(res);
    }

    if (!out_defaults.empty()) {
        std::ostringstream in_swaps;
        for (size_t i = 0; i < out_defaults.size(); ++i) {
            if (i > 0) in_swaps << ",";
            in_swaps << out_defaults[i].terrain_swap_map;
        }
        std::string wm_sql = "SELECT TerrainSwapMap, WorldMapArea FROM terrain_worldmap WHERE TerrainSwapMap IN (" + in_swaps.str() + ")";
        if (Exec(conn_, wm_sql, out_err)) {
            if (MYSQL_RES* res = mysql_store_result(conn_)) {
                MYSQL_ROW row;
                while ((row = mysql_fetch_row(res)) != nullptr) {
                    out_worldmaps.push_back({SafeU32(row[0]), SafeU32(row[1])});
                }
                mysql_free_result(res);
            }
        }
        if (!QueryConditions(conn_, "WHERE SourceTypeOrReferenceId = 35 AND SourceEntry IN (" + in_swaps.str() + ") ORDER BY SourceEntry, ElseGroup", out_conds, out_err)) {
            return false;
        }
    }
    return true;
}

bool MySqlClient::ApplyWorkspaceToDb(const ZoneWorkspace& ws, std::string& out_err) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_err = "Not connected to database"; return false; }

    std::string full_sql = GenerateWorkspaceSql(ws, false);
    if (full_sql.empty()) { out_err = "Nothing to apply"; return false; }

    if (!Exec(conn_, "START TRANSACTION", out_err)) return false;

    // Split on ';' outside quotes and execute each statement
    std::string cur;
    bool in_quote = false;
    auto run_stmt = [&](const std::string& stmt) -> bool {
        size_t s = 0;
        while (s < stmt.size() && std::isspace(static_cast<unsigned char>(stmt[s]))) ++s;
        if (s >= stmt.size()) return true;
        if (!Exec(conn_, stmt.substr(s), out_err)) {
            std::string dummy;
            Exec(conn_, "ROLLBACK", dummy);
            return false;
        }
        return true;
    };

    for (size_t i = 0; i < full_sql.size(); ++i) {
        char c = full_sql[i];
        if (!in_quote && c == '-' && i + 1 < full_sql.size() && full_sql[i + 1] == '-') {
            while (i < full_sql.size() && full_sql[i] != '\n') ++i;
            continue;
        }
        if (in_quote) {
            cur += c;
            if (c == '\'' && i + 1 < full_sql.size() && full_sql[i + 1] == '\'') {
                cur += full_sql[i + 1];
                ++i;
            } else if (c == '\'') {
                in_quote = false;
            }
            continue;
        }
        if (c == '\'') {
            in_quote = true;
            cur += c;
            continue;
        }
        if (c == ';') {
            if (!run_stmt(cur)) return false;
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!run_stmt(cur)) return false;

    return Exec(conn_, "COMMIT", out_err);
}

} // namespace phaser
