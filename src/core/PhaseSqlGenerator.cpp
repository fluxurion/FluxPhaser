#include "PhaseSqlGenerator.h"
#include <cctype>
#include <sstream>

namespace phaser {

std::string EscapeSqlString(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\'') out += "''";
        else out += c;
    }
    return out;
}

std::string EscapeXml(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c; break;
        }
    }
    return out;
}

std::string GenerateFullPhasingSQL(const PhaseWorkspaceData& data, bool include_header) {
    std::ostringstream oss;
    if (include_header) {
        oss << "-- FluxPhaser SQL Export (HeronCore Phasing Engine)\n\n";
    }

    // 1. phase_name
    if (!data.phase_names.empty()) {
        oss << "-- Phase Name Registry\n";
        if (data.include_create_phase_name) {
            oss << "CREATE TABLE IF NOT EXISTS `phase_name` (\n"
                << "  `ID` INT UNSIGNED NOT NULL,\n"
                << "  `Name` TEXT NOT NULL,\n"
                << "  PRIMARY KEY (`ID`)\n"
                << ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;\n";
        }
        for (const auto& pn : data.phase_names) {
            if (pn.id == 0) continue;
            oss << "DELETE FROM `phase_name` WHERE `ID` = " << pn.id << ";\n"
                << "INSERT INTO `phase_name` (`ID`, `Name`) VALUES (" << pn.id << ", '" << EscapeSqlString(pn.name) << "');\n";
        }
        oss << "\n";
    }

    // 2. phase_definitions
    if (!data.phase_defs.empty()) {
        oss << "-- Zone Phase Definitions (HeronCore phase_definitions)\n";
        for (const auto& pd : data.phase_defs) {
            oss << "DELETE FROM `phase_definitions` WHERE `zoneId` = " << pd.zone_id << " AND `entry` = " << pd.entry << ";\n"
                << "INSERT INTO `phase_definitions` (`zoneId`, `entry`, `phasemask`, `phaseId`, `PreloadMapID`, `VisibleMapID`, `UiWorldMapAreaID`, `flags`, `comment`) VALUES ("
                << pd.zone_id << ", " << pd.entry << ", " << pd.phasemask << ", '" << EscapeSqlString(pd.phase_id) << "', "
                << pd.preload_map_id << ", " << pd.visible_map_id << ", " << pd.ui_worldmap_area_id << ", "
                << static_cast<int>(pd.flags) << ", '" << EscapeSqlString(pd.comment) << "');\n";
        }
        oss << "\n";
    }

    // 3. phase_area + disables
    if (!data.phase_areas.empty()) {
        oss << "-- Area Default Phases (phase_area + disables)\n";
        for (const auto& pa : data.phase_areas) {
            oss << "DELETE FROM `phase_area` WHERE `AreaId` = " << pa.area_id << " AND `PhaseId` = " << pa.phase_id << ";\n"
                << "INSERT INTO `phase_area` (`AreaId`, `PhaseId`, `Comment`) VALUES ("
                << pa.area_id << ", " << pa.phase_id << ", '" << EscapeSqlString(pa.comment) << "');\n";
            if (pa.disabled) {
                oss << "DELETE FROM `disables` WHERE `sourceType` = 11 AND `entry` = " << pa.phase_id << ";\n"
                    << "INSERT INTO `disables` (`sourceType`, `entry`, `flags`, `params_0`, `params_1`, `comment`) VALUES ("
                    << "11, " << pa.phase_id << ", 0, '', '', '" << EscapeSqlString(pa.comment) << "');\n";
            }
        }
        oss << "\n";
    }

    // 4. terrain_swap_defaults & terrain_worldmap
    if (!data.terrain_swaps.empty()) {
        oss << "-- Terrain Swap Defaults\n";
        for (const auto& ts : data.terrain_swaps) {
            oss << "DELETE FROM `terrain_swap_defaults` WHERE `MapId` = " << ts.map_id << " AND `TerrainSwapMap` = " << ts.terrain_swap_map << ";\n"
                << "INSERT INTO `terrain_swap_defaults` (`MapId`, `TerrainSwapMap`, `Comment`) VALUES ("
                << ts.map_id << ", " << ts.terrain_swap_map << ", '" << EscapeSqlString(ts.comment) << "');\n";
        }
        oss << "\n";
    }
    if (!data.terrain_worldmaps.empty()) {
        oss << "-- Terrain WorldMap Swaps\n";
        for (const auto& tw : data.terrain_worldmaps) {
            oss << "DELETE FROM `terrain_worldmap` WHERE `TerrainSwapMap` = " << tw.terrain_swap_map << " AND `WorldMapArea` = " << tw.world_map_area << ";\n"
                << "INSERT INTO `terrain_worldmap` (`TerrainSwapMap`, `WorldMapArea`, `Comment`) VALUES ("
                << tw.terrain_swap_map << ", " << tw.world_map_area << ", '" << EscapeSqlString(tw.comment) << "');\n";
        }
        oss << "\n";
    }

    // 5. spell_phase
    if (!data.spell_phases.empty()) {
        oss << "-- Spell Phase Info\n";
        for (const auto& sp : data.spell_phases) {
            oss << "DELETE FROM `spell_phase` WHERE `id` = " << sp.spell_id << ";\n"
                << "INSERT INTO `spell_phase` (`id`, `phasemask`, `terrainswapmap`, `phaseId`) VALUES ("
                << sp.spell_id << ", " << sp.phasemask << ", " << sp.terrain_swap_map << ", " << sp.phase_id << ");\n";
        }
        oss << "\n";
    }

    // 6. conditions (HeronCore 14-column schema, SourceType 23 or 35)
    if (!data.conditions.empty()) {
        oss << "-- Phasing Conditions (HeronCore SourceType 23=PHASE_DEFINITION, 35=TERRAIN_SWAP)\n";
        for (const auto& c : data.conditions) {
            oss << "DELETE FROM `conditions` WHERE `SourceTypeOrReferenceId` = " << c.source_type
                << " AND `SourceGroup` = " << c.source_group
                << " AND `SourceEntry` = " << c.source_entry
                << " AND `SourceId` = " << c.source_id
                << " AND `ElseGroup` = " << c.else_group
                << " AND `ConditionTypeOrReference` = " << c.condition_type
                << " AND `ConditionTarget` = " << static_cast<int>(c.condition_target) << ";\n"
                << "INSERT INTO `conditions` (`SourceTypeOrReferenceId`, `SourceGroup`, `SourceEntry`, `SourceId`, "
                   "`ElseGroup`, `ConditionTypeOrReference`, `ConditionTarget`, "
                   "`ConditionValue1`, `ConditionValue2`, `ConditionValue3`, "
                   "`NegativeCondition`, `ErrorTextId`, `ScriptName`, `Comment`) VALUES ("
                << c.source_type << ", " << c.source_group << ", " << c.source_entry << ", " << c.source_id << ", "
                << c.else_group << ", " << c.condition_type << ", " << static_cast<int>(c.condition_target) << ", "
                << c.value1 << ", " << c.value2 << ", " << c.value3 << ", "
                << (c.negative ? 1 : 0) << ", " << c.error_text_id << ", '" << EscapeSqlString(c.script_name) << "', '"
                << EscapeSqlString(c.comment) << "');\n";
        }
        oss << "\n";
    }

    // 7. Spawn phase updates
    if (!data.spawn_batches.empty()) {
        oss << "-- Spawn Phase Updates\n";
        for (const auto& sb : data.spawn_batches) {
            if (sb.filter_value.empty()) continue;
            std::string tbl = sb.table.empty() ? "creature" : sb.table;
            std::string where;
            if (sb.filter_mode == "guid_list") {
                where = "`guid` IN (" + sb.filter_value + ")";
            } else if (sb.filter_mode == "zone_id") {
                where = "`zoneId` = " + sb.filter_value;
            } else if (sb.filter_mode == "area_id") {
                where = "`areaId` = " + sb.filter_value;
            } else {
                where = "`id` IN (" + sb.filter_value + ")";
            }
            oss << "UPDATE `" << tbl << "` SET `PhaseId` = '" << EscapeSqlString(sb.phase_id)
                << "', `phaseMask` = " << sb.phase_mask << " WHERE " << where << ";\n";
        }
    }

    return oss.str();
}

std::string HighlightSqlToRml(const std::string& sql) {
    static const char* keywords[] = {
        "INSERT", "INTO", "DELETE", "FROM", "WHERE", "VALUES", "UPDATE", "SET",
        "SELECT", "CREATE", "TABLE", "IF", "NOT", "EXISTS", "AND", "IN",
        "PRIMARY", "KEY", "INT", "UNSIGNED", "NULL", "TEXT", "ENGINE", "DEFAULT", "CHARSET"
    };
    auto is_kw = [&](const std::string& w) {
        std::string u;
        u.reserve(w.size());
        for (char c : w) u += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        for (const char* kw : keywords) if (u == kw) return true;
        return false;
    };

    std::string out;
    out.reserve(sql.size() * 2);
    size_t i = 0;
    const size_t n = sql.size();
    while (i < n) {
        if (sql[i] == '-' && i + 1 < n && sql[i + 1] == '-') {
            size_t end = sql.find('\n', i);
            if (end == std::string::npos) end = n;
            out += "<span class=\"sql-cmt\">" + EscapeXml(sql.substr(i, end - i)) + "</span>";
            i = end;
        } else if (sql[i] == '`') {
            size_t end = sql.find('`', i + 1);
            if (end == std::string::npos) { out += EscapeXml(sql.substr(i, 1)); ++i; }
            else {
                out += "<span class=\"sql-col\">" + EscapeXml(sql.substr(i, end - i + 1)) + "</span>";
                i = end + 1;
            }
        } else if (sql[i] == '\'') {
            size_t end = i + 1;
            while (end < n) {
                if (sql[end] == '\'') {
                    if (end + 1 < n && sql[end + 1] == '\'') { end += 2; continue; }
                    ++end; break;
                }
                ++end;
            }
            out += "<span class=\"sql-str\">" + EscapeXml(sql.substr(i, end - i)) + "</span>";
            i = end;
        } else if (std::isalpha(static_cast<unsigned char>(sql[i])) || sql[i] == '_') {
            size_t end = i + 1;
            while (end < n && (std::isalnum(static_cast<unsigned char>(sql[end])) || sql[end] == '_')) ++end;
            std::string word = sql.substr(i, end - i);
            if (is_kw(word)) out += "<span class=\"sql-kw\">" + EscapeXml(word) + "</span>";
            else out += EscapeXml(word);
            i = end;
        } else if (std::isdigit(static_cast<unsigned char>(sql[i])) ||
                   (sql[i] == '-' && i + 1 < n && std::isdigit(static_cast<unsigned char>(sql[i + 1])))) {
            size_t end = i + 1;
            while (end < n && (std::isdigit(static_cast<unsigned char>(sql[end])) || sql[end] == '.')) ++end;
            out += "<span class=\"sql-num\">" + EscapeXml(sql.substr(i, end - i)) + "</span>";
            i = end;
        } else if (sql[i] == '\n') {
            out += "<br/>"; ++i;
        } else if (sql[i] == '\r') {
            ++i;
        } else {
            out += EscapeXml(sql.substr(i, 1)); ++i;
        }
    }
    return out;
}

std::vector<std::string> SplitSqlStatements(const std::string& sql) {
    std::vector<std::string> stmts;
    std::string cur;
    bool in_quote = false;
    bool in_line_comment = false;

    auto trim = [](const std::string& s) {
        size_t a = 0;
        while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
        size_t b = s.size();
        while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
        return s.substr(a, b - a);
    };

    for (size_t i = 0; i < sql.size(); ++i) {
        char c = sql[i];
        if (in_line_comment) {
            if (c == '\n') in_line_comment = false;
            continue;
        }
        if (in_quote) {
            cur += c;
            if (c == '\'') {
                if (i + 1 < sql.size() && sql[i + 1] == '\'') { cur += sql[i + 1]; ++i; }
                else in_quote = false;
            } else if (c == '\\' && i + 1 < sql.size()) {
                cur += sql[i + 1]; ++i;
            }
            continue;
        }
        if (c == '-' && i + 1 < sql.size() && sql[i + 1] == '-') { in_line_comment = true; ++i; continue; }
        if (c == '#') { in_line_comment = true; continue; }
        if (c == '\'') { in_quote = true; cur += c; continue; }
        if (c == ';') {
            std::string t = trim(cur);
            if (!t.empty()) stmts.push_back(std::move(t));
            cur.clear();
        } else {
            cur += c;
        }
    }
    std::string rem = trim(cur);
    if (!rem.empty()) stmts.push_back(std::move(rem));
    return stmts;
}

} // namespace phaser
