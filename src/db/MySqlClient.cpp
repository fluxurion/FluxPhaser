#include "MySqlClient.h"
#include "../core/PhaseSqlGenerator.h"

#include <mysql.h>
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <unordered_set>

namespace phaser {

namespace {

std::string SafeStr(const char* p, unsigned long len) {
    if (!p) return "";
    return std::string(p, len);
}

int64_t SafeI64(const char* p) {
    return p ? std::strtoll(p, nullptr, 10) : 0;
}

uint32_t SafeU32(const char* p) {
    return p ? static_cast<uint32_t>(std::strtoul(p, nullptr, 10)) : 0;
}

uint64_t SafeU64(const char* p) {
    return p ? std::strtoull(p, nullptr, 10) : 0;
}

float SafeF32(const char* p) {
    return p ? std::strtof(p, nullptr) : 0.0f;
}

bool IsDigits(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    }
    return true;
}

std::string UpperPrefix(const std::string& s) {
    std::string u;
    for (char c : s) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!u.empty()) break;
            continue;
        }
        u += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (u.size() >= 12) break;
    }
    return u;
}

} // namespace

MySqlClient::MySqlClient() {
    mysql_library_init(0, nullptr, nullptr);
}

MySqlClient::~MySqlClient() {
    Disconnect();
}

MYSQL* MySqlClient::OpenRawConnection(const DbConfig& cfg, std::string& out_error) const {
    MYSQL* m = mysql_init(nullptr);
    if (!m) {
        out_error = "mysql_init failed";
        return nullptr;
    }
    unsigned int timeout = 5;
    mysql_options(m, MYSQL_OPT_CONNECT_TIMEOUT, &timeout);
    mysql_options(m, MYSQL_SET_CHARSET_NAME, "utf8mb4");

    if (!mysql_real_connect(
            m,
            cfg.host.c_str(),
            cfg.user.c_str(),
            cfg.password.c_str(),
            cfg.database.c_str(),
            cfg.port,
            nullptr,
            0)) {
        out_error = mysql_error(m);
        mysql_close(m);
        return nullptr;
    }
    return m;
}

std::string MySqlClient::Escape(MYSQL* conn, const std::string& s) const {
    if (!conn || s.empty()) return "";
    std::string out(s.size() * 2 + 1, '\0');
    unsigned long len = mysql_real_escape_string(conn, out.data(), s.c_str(), static_cast<unsigned long>(s.size()));
    out.resize(len);
    return out;
}

bool MySqlClient::TestConnection(const DbConfig& cfg, std::string& out_message) {
    std::string err;
    MYSQL* m = OpenRawConnection(cfg, err);
    if (!m) {
        out_message = err;
        return false;
    }
    out_message = "Connection OK (" + cfg.database + "@" + cfg.host + ")";
    mysql_close(m);
    return true;
}

bool MySqlClient::Connect(const DbConfig& cfg, std::string& out_message) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (conn_) {
        mysql_close(conn_);
        conn_ = nullptr;
    }
    std::string err;
    conn_ = OpenRawConnection(cfg, err);
    if (!conn_) {
        out_message = err;
        return false;
    }
    out_message = "Connected to " + cfg.database + "@" + cfg.host;
    return true;
}

void MySqlClient::Disconnect() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (conn_) {
        mysql_close(conn_);
        conn_ = nullptr;
    }
}

bool MySqlClient::IsConnected() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return conn_ != nullptr;
}

bool MySqlClient::QueryConditions(
    MYSQL* conn,
    const std::string& where_sql,
    std::vector<PhaseConditionRow>& out_rows,
    std::string& out_error) const {
    out_rows.clear();
    std::string sql =
        "SELECT SourceTypeOrReferenceId, SourceGroup, SourceEntry, SourceId, ElseGroup, "
        "ConditionTypeOrReference, ConditionTarget, ConditionValue1, ConditionValue2, ConditionValue3, "
        "NegativeCondition, ErrorTextId, ScriptName, Comment FROM conditions " + where_sql;

    if (mysql_real_query(conn, sql.c_str(), static_cast<unsigned long>(sql.size())) != 0) {
        out_error = std::string("Query failed: ") + mysql_error(conn);
        return false;
    }
    MYSQL_RES* res = mysql_store_result(conn);
    if (!res) {
        out_error = std::string("Store result failed: ") + mysql_error(conn);
        return false;
    }
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != nullptr) {
        unsigned long* lens = mysql_fetch_lengths(res);
        PhaseConditionRow c;
        int i = 0;
        c.source_type = static_cast<int32_t>(SafeI64(row[i++]));
        c.source_group = SafeU32(row[i++]);
        c.source_entry = static_cast<int32_t>(SafeI64(row[i++]));
        c.source_id = SafeU32(row[i++]);
        c.else_group = SafeU32(row[i++]);
        c.condition_type = static_cast<int32_t>(SafeI64(row[i++]));
        c.condition_target = static_cast<uint8_t>(SafeU32(row[i++]));
        c.value1 = static_cast<int32_t>(SafeI64(row[i++]));
        c.value2 = static_cast<int32_t>(SafeI64(row[i++]));
        c.value3 = static_cast<int32_t>(SafeI64(row[i++]));
        c.negative = SafeU32(row[i++]) != 0;
        c.error_text_id = SafeU32(row[i++]);
        c.script_name = SafeStr(row[i], lens[i]); ++i;
        c.comment = SafeStr(row[i], lens[i]);
        out_rows.push_back(std::move(c));
    }
    mysql_free_result(res);
    return true;
}

bool MySqlClient::LoadPhaseDefinitions(
    const std::string& filter,
    std::vector<PhaseDefinitionRow>& out_defs,
    std::vector<PhaseConditionRow>& out_conds,
    std::string& out_error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_error = "Not connected to database"; return false; }
    out_defs.clear();
    out_conds.clear();

    std::ostringstream sql;
    sql << "SELECT zoneId, entry, phasemask, phaseId, PreloadMapID, VisibleMapID, UiWorldMapAreaID, flags, comment "
           "FROM phase_definitions ";
    if (!filter.empty()) {
        std::string esc = Escape(conn_, filter);
        if (IsDigits(filter)) {
            sql << "WHERE zoneId = " << filter << " OR phaseId LIKE '%" << esc << "%' OR comment LIKE '%" << esc << "%' ";
        } else {
            sql << "WHERE phaseId LIKE '%" << esc << "%' OR comment LIKE '%" << esc << "%' ";
        }
    }
    sql << "ORDER BY zoneId, entry LIMIT 250";

    std::string q = sql.str();
    if (mysql_real_query(conn_, q.c_str(), static_cast<unsigned long>(q.size())) != 0) {
        out_error = std::string("Query failed: ") + mysql_error(conn_);
        return false;
    }
    MYSQL_RES* res = mysql_store_result(conn_);
    if (!res) { out_error = mysql_error(conn_); return false; }

    std::unordered_set<uint32_t> zones;
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != nullptr) {
        unsigned long* lens = mysql_fetch_lengths(res);
        PhaseDefinitionRow d;
        d.zone_id = SafeU32(row[0]);
        d.entry = static_cast<uint16_t>(SafeU32(row[1]));
        d.phasemask = SafeU64(row[2]);
        d.phase_id = SafeStr(row[3], lens[3]);
        d.preload_map_id = static_cast<uint16_t>(SafeU32(row[4]));
        d.visible_map_id = static_cast<uint16_t>(SafeU32(row[5]));
        d.ui_worldmap_area_id = static_cast<uint16_t>(SafeU32(row[6]));
        d.flags = static_cast<uint8_t>(SafeU32(row[7]));
        d.comment = SafeStr(row[8], lens[8]);
        zones.insert(d.zone_id);
        out_defs.push_back(std::move(d));
    }
    mysql_free_result(res);

    if (!zones.empty()) {
        std::ostringstream in_z;
        bool first = true;
        for (uint32_t z : zones) {
            if (!first) in_z << ",";
            in_z << z;
            first = false;
        }
        std::string where = "WHERE SourceTypeOrReferenceId = 23 AND SourceGroup IN (" + in_z.str() +
                            ") ORDER BY SourceGroup, SourceEntry, ElseGroup";
        std::string cerr;
        QueryConditions(conn_, where, out_conds, cerr);
    }
    return true;
}

bool MySqlClient::LoadZonesSummary(
    std::vector<ZonePhaseSummary>& out_zones,
    std::string& out_error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_error = "Not connected to database"; return false; }
    out_zones.clear();

    std::string q =
        "SELECT zoneId, COUNT(*) AS cnt, "
        "COALESCE(SUBSTRING_INDEX(GROUP_CONCAT(DISTINCT NULLIF(phaseId,'') ORDER BY entry SEPARATOR ', '), ', ', 4), ''), "
        "COALESCE(MIN(NULLIF(comment,'')), '') "
        "FROM phase_definitions GROUP BY zoneId ORDER BY zoneId";
    if (mysql_real_query(conn_, q.c_str(), static_cast<unsigned long>(q.size())) != 0) {
        out_error = std::string("Query failed: ") + mysql_error(conn_);
        return false;
    }
    MYSQL_RES* res = mysql_store_result(conn_);
    if (!res) { out_error = mysql_error(conn_); return false; }

    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != nullptr) {
        unsigned long* lens = mysql_fetch_lengths(res);
        ZonePhaseSummary z;
        z.zone_id = SafeU32(row[0]);
        z.phase_count = static_cast<int>(SafeI64(row[1]));
        z.sample_phases = SafeStr(row[2], lens[2]);
        z.sample_comment = SafeStr(row[3], lens[3]);
        out_zones.push_back(std::move(z));
    }
    mysql_free_result(res);
    return true;
}

bool MySqlClient::LoadZoneExact(
    uint32_t zone_id,
    std::vector<PhaseDefinitionRow>& out_defs,
    std::vector<PhaseConditionRow>& out_conds,
    std::vector<PhaseAreaRow>& out_areas,
    std::string& out_error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_error = "Not connected to database"; return false; }
    out_defs.clear();
    out_conds.clear();
    out_areas.clear();

    std::string q =
        "SELECT zoneId, entry, phasemask, phaseId, PreloadMapID, VisibleMapID, UiWorldMapAreaID, flags, comment "
        "FROM phase_definitions WHERE zoneId = " + std::to_string(zone_id) + " ORDER BY entry";
    if (mysql_real_query(conn_, q.c_str(), static_cast<unsigned long>(q.size())) != 0) {
        out_error = std::string("Query failed: ") + mysql_error(conn_);
        return false;
    }
    MYSQL_RES* res = mysql_store_result(conn_);
    if (!res) { out_error = mysql_error(conn_); return false; }

    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != nullptr) {
        unsigned long* lens = mysql_fetch_lengths(res);
        PhaseDefinitionRow d;
        d.zone_id = SafeU32(row[0]);
        d.entry = static_cast<uint16_t>(SafeU32(row[1]));
        d.phasemask = SafeU64(row[2]);
        d.phase_id = SafeStr(row[3], lens[3]);
        d.preload_map_id = static_cast<uint16_t>(SafeU32(row[4]));
        d.visible_map_id = static_cast<uint16_t>(SafeU32(row[5]));
        d.ui_worldmap_area_id = static_cast<uint16_t>(SafeU32(row[6]));
        d.flags = static_cast<uint8_t>(SafeU32(row[7]));
        d.comment = SafeStr(row[8], lens[8]);
        out_defs.push_back(std::move(d));
    }
    mysql_free_result(res);

    std::string cerr;
    QueryConditions(
        conn_,
        "WHERE SourceTypeOrReferenceId = 23 AND SourceGroup = " + std::to_string(zone_id) + " ORDER BY SourceEntry, ElseGroup",
        out_conds,
        cerr);

    // Also load any phase_area entries matching this zone/area id
    std::unordered_set<uint32_t> disabled_phases;
    std::string dis_sql = "SELECT entry FROM disables WHERE sourceType = 11";
    if (mysql_real_query(conn_, dis_sql.c_str(), static_cast<unsigned long>(dis_sql.size())) == 0) {
        if (MYSQL_RES* dres = mysql_store_result(conn_)) {
            MYSQL_ROW drow;
            while ((drow = mysql_fetch_row(dres)) != nullptr) disabled_phases.insert(SafeU32(drow[0]));
            mysql_free_result(dres);
        }
    }
    std::string pa_sql = "SELECT AreaId, PhaseId, Comment FROM phase_area WHERE AreaId = " + std::to_string(zone_id) + " ORDER BY PhaseId";
    if (mysql_real_query(conn_, pa_sql.c_str(), static_cast<unsigned long>(pa_sql.size())) == 0) {
        if (MYSQL_RES* ares = mysql_store_result(conn_)) {
            MYSQL_ROW arow;
            while ((arow = mysql_fetch_row(ares)) != nullptr) {
                unsigned long* lens = mysql_fetch_lengths(ares);
                uint32_t pid = SafeU32(arow[1]);
                out_areas.push_back({SafeU32(arow[0]), pid, SafeStr(arow[2], lens[2]), disabled_phases.count(pid) > 0});
            }
            mysql_free_result(ares);
        }
    }
    return true;
}

bool MySqlClient::FindCreatureSpawns(uint64_t id, bool by_guid,
    std::vector<ZoneSpawnRow>& out_spawns, std::string& out_error) {
    if (id == 0) { out_error = "Creature ID must be positive"; return false; }
    return LoadZoneSpawns(0, {}, out_spawns, out_error, id, by_guid);
}

bool MySqlClient::LoadZoneSpawns(
    uint32_t zone_id,
    const std::vector<uint32_t>& phase_ids,
    std::vector<ZoneSpawnRow>& out_spawns,
    std::string& out_error,
    uint64_t creature_id,
    bool by_guid) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_error = "Not connected to database"; return false; }
    out_spawns.clear();

    std::unordered_set<uint32_t> unique_pids;
    std::vector<uint32_t> pids;
    for (uint32_t pid : phase_ids) {
        if (pid == 0 || pid == 169) continue;
        if (unique_pids.insert(pid).second) {
            pids.push_back(pid);
            if (pids.size() >= 20) break;
        }
    }
    if (zone_id == 0 && pids.empty() && creature_id == 0) {
        return true;
    }

    auto build_where = [&](const char* alias) {
        std::ostringstream w;
        bool has = false;
        if (zone_id > 0) {
            w << "(" << alias << ".zoneId = " << zone_id << " OR " << alias << ".areaId = " << zone_id << ")";
            has = true;
        }
        for (uint32_t pid : pids) {
            if (has) w << " OR ";
            w << "FIND_IN_SET('" << pid << "', REPLACE(COALESCE(" << alias << ".PhaseId, ''), ' ', ',')) > 0";
            has = true;
        }
        return w.str();
    };

    auto run_spawn_query = [&](bool is_go, const std::string& q) -> bool {
        if (mysql_real_query(conn_, q.c_str(), static_cast<unsigned long>(q.size())) != 0) {
            out_error = std::string("Spawn query failed: ") + mysql_error(conn_);
            return false;
        }
        MYSQL_RES* res = mysql_store_result(conn_);
        if (!res) {
            out_error = mysql_error(conn_);
            return false;
        }
        MYSQL_ROW row;
        while ((row = mysql_fetch_row(res)) != nullptr) {
            unsigned long* lens = mysql_fetch_lengths(res);
            ZoneSpawnRow s;
            s.is_gameobject = is_go;
            s.guid = SafeU64(row[0]);
            s.entry = SafeU32(row[1]);
            s.name = SafeStr(row[2], lens ? lens[2] : 0);
            s.map = static_cast<uint16_t>(SafeU32(row[3]));
            s.zone_id = SafeU32(row[4]);
            s.area_id = SafeU32(row[5]);
            s.phase_mask = SafeU32(row[6]);
            s.phase_id = SafeStr(row[7], lens ? lens[7] : 0);
            if (s.phase_id.empty()) s.phase_id = "169";
            s.orig_phase_id = s.phase_id;
            s.orig_phase_mask = s.phase_mask;
            s.pos_x = SafeF32(row[8]);
            s.pos_y = SafeF32(row[9]);
            s.pos_z = SafeF32(row[10]);
            s.orientation = SafeF32(row[11]);
            s.spawn_time = static_cast<int32_t>(SafeI64(row[12]));
            out_spawns.push_back(std::move(s));
        }
        mysql_free_result(res);
        return true;
    };

    const std::string creature_where = creature_id == 0 ? build_where("c") :
        std::string(by_guid ? "c.guid = " : "c.id = ") + std::to_string(creature_id);
    std::string cq =
        "SELECT c.guid, c.id, COALESCE(ct.Name1, ''), c.map, c.zoneId, c.areaId, "
        "c.phaseMask, COALESCE(c.PhaseId, ''), c.position_x, c.position_y, c.position_z, c.orientation, c.spawntimesecs "
        "FROM creature c LEFT JOIN creature_template_wdb ct ON ct.Entry = c.id "
        "WHERE (" + creature_where + ") ORDER BY c.PhaseId, c.id, c.guid LIMIT " + (creature_id ? "151" : "300");
    if (!run_spawn_query(false, cq)) return false;
    if (creature_id != 0) return true;

    std::string gq =
        "SELECT g.guid, g.id, COALESCE(gt.name, ''), g.map, g.zoneId, g.areaId, "
        "g.phaseMask, COALESCE(g.PhaseId, ''), g.position_x, g.position_y, g.position_z, g.orientation, g.spawntimesecs "
        "FROM gameobject g LEFT JOIN gameobject_template gt ON gt.entry = g.id "
        "WHERE (" + build_where("g") + ") ORDER BY g.PhaseId, g.id, g.guid LIMIT 300";
    if (!run_spawn_query(true, gq)) return false;

    return true;
}

bool MySqlClient::LoadPhaseAreas(
    const std::string& filter,
    std::vector<PhaseAreaRow>& out_areas,
    std::string& out_error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_error = "Not connected to database"; return false; }
    out_areas.clear();

    std::unordered_set<uint32_t> disabled_phases;
    std::string dis_sql = "SELECT entry FROM disables WHERE sourceType = 11";
    if (mysql_real_query(conn_, dis_sql.c_str(), static_cast<unsigned long>(dis_sql.size())) == 0) {
        if (MYSQL_RES* dres = mysql_store_result(conn_)) {
            MYSQL_ROW drow;
            while ((drow = mysql_fetch_row(dres)) != nullptr) {
                disabled_phases.insert(SafeU32(drow[0]));
            }
            mysql_free_result(dres);
        }
    }

    std::ostringstream sql;
    sql << "SELECT AreaId, PhaseId, Comment FROM phase_area ";
    if (!filter.empty()) {
        std::string esc = Escape(conn_, filter);
        if (IsDigits(filter)) {
            sql << "WHERE AreaId = " << filter << " OR PhaseId = " << filter << " OR Comment LIKE '%" << esc << "%' ";
        } else {
            sql << "WHERE Comment LIKE '%" << esc << "%' ";
        }
    }
    sql << "ORDER BY AreaId, PhaseId LIMIT 250";

    std::string q = sql.str();
    if (mysql_real_query(conn_, q.c_str(), static_cast<unsigned long>(q.size())) != 0) {
        out_error = std::string("Query failed: ") + mysql_error(conn_);
        return false;
    }
    MYSQL_RES* res = mysql_store_result(conn_);
    if (!res) { out_error = mysql_error(conn_); return false; }

    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != nullptr) {
        unsigned long* lens = mysql_fetch_lengths(res);
        PhaseAreaRow a;
        a.area_id = SafeU32(row[0]);
        a.phase_id = SafeU32(row[1]);
        a.comment = SafeStr(row[2], lens[2]);
        a.disabled = disabled_phases.count(a.phase_id) > 0;
        out_areas.push_back(std::move(a));
    }
    mysql_free_result(res);
    return true;
}

bool MySqlClient::LoadTerrainSwaps(
    std::vector<TerrainSwapDefaultRow>& out_swaps,
    std::vector<TerrainWorldMapRow>& out_worldmaps,
    std::vector<PhaseConditionRow>& out_conds,
    std::string& out_error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_error = "Not connected to database"; return false; }
    out_swaps.clear();
    out_worldmaps.clear();
    out_conds.clear();

    {
        std::string q = "SELECT MapId, TerrainSwapMap, Comment FROM terrain_swap_defaults ORDER BY MapId, TerrainSwapMap LIMIT 200";
        if (mysql_real_query(conn_, q.c_str(), static_cast<unsigned long>(q.size())) != 0) {
            out_error = mysql_error(conn_);
            return false;
        }
        MYSQL_RES* res = mysql_store_result(conn_);
        if (res) {
            MYSQL_ROW row;
            while ((row = mysql_fetch_row(res)) != nullptr) {
                unsigned long* lens = mysql_fetch_lengths(res);
                out_swaps.push_back({SafeU32(row[0]), SafeU32(row[1]), SafeStr(row[2], lens[2])});
            }
            mysql_free_result(res);
        }
    }
    {
        std::string q = "SELECT TerrainSwapMap, WorldMapArea, Comment FROM terrain_worldmap ORDER BY TerrainSwapMap LIMIT 200";
        if (mysql_real_query(conn_, q.c_str(), static_cast<unsigned long>(q.size())) == 0) {
            if (MYSQL_RES* res = mysql_store_result(conn_)) {
                MYSQL_ROW row;
                while ((row = mysql_fetch_row(res)) != nullptr) {
                    unsigned long* lens = mysql_fetch_lengths(res);
                    out_worldmaps.push_back({SafeU32(row[0]), SafeU32(row[1]), SafeStr(row[2], lens[2])});
                }
                mysql_free_result(res);
            }
        }
    }
    std::string cerr;
    QueryConditions(conn_, "WHERE SourceTypeOrReferenceId = 35 ORDER BY SourceEntry, ElseGroup LIMIT 200", out_conds, cerr);
    return true;
}

bool MySqlClient::LoadSpellPhases(
    std::vector<SpellPhaseRow>& out_spells,
    std::string& out_error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_error = "Not connected to database"; return false; }
    out_spells.clear();

    std::string q = "SELECT id, phasemask, terrainswapmap, phaseId FROM spell_phase ORDER BY id LIMIT 200";
    if (mysql_real_query(conn_, q.c_str(), static_cast<unsigned long>(q.size())) != 0) {
        out_error = mysql_error(conn_);
        return false;
    }
    MYSQL_RES* res = mysql_store_result(conn_);
    if (!res) { out_error = mysql_error(conn_); return false; }
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != nullptr) {
        out_spells.push_back({
            SafeU32(row[0]),
            SafeU64(row[1]),
            static_cast<uint16_t>(SafeU32(row[2])),
            static_cast<int32_t>(SafeI64(row[3]))
        });
    }
    mysql_free_result(res);
    return true;
}

bool MySqlClient::LoadPhaseNames(
    std::vector<PhaseNameRow>& out_names,
    bool& out_table_exists,
    std::string& out_error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!conn_) { out_error = "Not connected to database"; return false; }
    out_names.clear();
    out_table_exists = false;

    std::string chk = "SHOW TABLES LIKE 'phase_name'";
    if (mysql_real_query(conn_, chk.c_str(), static_cast<unsigned long>(chk.size())) != 0) {
        out_error = mysql_error(conn_);
        return false;
    }
    MYSQL_RES* cres = mysql_store_result(conn_);
    if (cres) {
        out_table_exists = (mysql_fetch_row(cres) != nullptr);
        mysql_free_result(cres);
    }
    if (!out_table_exists) return true;

    std::string q = "SELECT ID, Name FROM phase_name ORDER BY ID LIMIT 500";
    if (mysql_real_query(conn_, q.c_str(), static_cast<unsigned long>(q.size())) != 0) {
        out_error = mysql_error(conn_);
        return false;
    }
    MYSQL_RES* res = mysql_store_result(conn_);
    if (!res) { out_error = mysql_error(conn_); return false; }
    MYSQL_ROW row;
    while ((row = mysql_fetch_row(res)) != nullptr) {
        unsigned long* lens = mysql_fetch_lengths(res);
        out_names.push_back({SafeU32(row[0]), SafeStr(row[1], lens[1])});
    }
    mysql_free_result(res);
    return true;
}

SqlExecResult MySqlClient::ExecuteSqlBatch(const std::string& sql_script) {
    std::lock_guard<std::mutex> lock(mutex_);
    SqlExecResult res;
    if (!conn_) {
        res.message = "Not connected to database";
        return res;
    }

    auto stmts = SplitSqlStatements(sql_script);
    if (stmts.empty()) {
        res.message = "No SQL statements to execute";
        return res;
    }

    if (mysql_real_query(conn_, "START TRANSACTION", 17) != 0) {
        res.message = std::string("START TRANSACTION failed: ") + mysql_error(conn_);
        return res;
    }

    for (const auto& s : stmts) {
        if (mysql_real_query(conn_, s.c_str(), static_cast<unsigned long>(s.size())) != 0) {
            std::string err = mysql_error(conn_);
            mysql_real_query(conn_, "ROLLBACK", 8);
            res.ok = false;
            res.message = "SQL Error (rolled back): " + err;
            res.failed_statement = s;
            return res;
        }
        ++res.executed_statements;
        std::string pfx = UpperPrefix(s);
        if (pfx != "CREATE" && pfx != "SELECT" && pfx != "SHOW") {
            my_ulonglong aff = mysql_affected_rows(conn_);
            if (aff != static_cast<my_ulonglong>(-1)) {
                res.total_affected_rows += static_cast<uint64_t>(aff);
            }
        }
        // Drain any result sets just in case
        if (MYSQL_RES* r = mysql_store_result(conn_)) {
            mysql_free_result(r);
        }
    }

    if (mysql_real_query(conn_, "COMMIT", 6) != 0) {
        res.ok = false;
        res.message = std::string("COMMIT failed: ") + mysql_error(conn_);
        return res;
    }

    res.ok = true;
    res.message = "Executed " + std::to_string(res.executed_statements) + " statements (" +
                  std::to_string(res.total_affected_rows) + " affected rows)";
    return res;
}

} // namespace phaser
