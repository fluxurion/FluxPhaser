#include "SqlParser.h"
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace phaser {

namespace {

std::string Trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

std::string ToLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string ToUpper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string StripBackticks(const std::string& s) {
    std::string t = Trim(s);
    if (t.size() >= 2 && t.front() == '`' && t.back() == '`') return t.substr(1, t.size() - 2);
    return t;
}

std::string ParseSqlStr(const std::string& raw) {
    std::string s = Trim(raw);
    if (ToUpper(s) == "NULL") return "";
    if (s.size() >= 2 && s.front() == '\'' && s.back() == '\'') {
        std::string inner = s.substr(1, s.size() - 2);
        std::string out;
        out.reserve(inner.size());
        for (size_t i = 0; i < inner.size(); ++i) {
            if (inner[i] == '\'' && i + 1 < inner.size() && inner[i + 1] == '\'') {
                out += '\'';
                ++i;
            } else if (inner[i] == '\\' && i + 1 < inner.size()) {
                out += inner[i + 1];
                ++i;
            } else {
                out += inner[i];
            }
        }
        return out;
    }
    return s;
}

int64_t ParseI64(const std::string& raw, int64_t def = 0) {
    std::string s = Trim(raw);
    if (s.empty() || ToUpper(s) == "NULL") return def;
    char* end = nullptr;
    long long v = std::strtoll(s.c_str(), &end, 0);
    return (end == s.c_str()) ? def : static_cast<int64_t>(v);
}

uint64_t ParseU64(const std::string& raw, uint64_t def = 0) {
    std::string s = Trim(raw);
    if (s.empty() || ToUpper(s) == "NULL") return def;
    char* end = nullptr;
    unsigned long long v = std::strtoull(s.c_str(), &end, 0);
    return (end == s.c_str()) ? def : static_cast<uint64_t>(v);
}

std::vector<std::string> SplitStatements(const std::string& sql) {
    std::string clean = sql;
    if (clean.size() >= 3 &&
        static_cast<unsigned char>(clean[0]) == 0xEF &&
        static_cast<unsigned char>(clean[1]) == 0xBB &&
        static_cast<unsigned char>(clean[2]) == 0xBF) {
        clean = clean.substr(3);
    }

    std::vector<std::string> stmts;
    std::string cur;
    bool in_quote = false;
    bool in_line_comment = false;

    for (size_t i = 0; i < clean.size(); ++i) {
        char c = clean[i];
        if (in_line_comment) {
            if (c == '\n') in_line_comment = false;
            continue;
        }
        if (in_quote) {
            cur += c;
            if (c == '\'' && i + 1 < clean.size() && clean[i + 1] == '\'') {
                cur += clean[i + 1];
                ++i;
            } else if (c == '\\' && i + 1 < clean.size()) {
                cur += clean[i + 1];
                ++i;
            } else if (c == '\'') {
                in_quote = false;
            }
            continue;
        }
        if (c == '-' && i + 1 < clean.size() && clean[i + 1] == '-') {
            in_line_comment = true;
            ++i;
            continue;
        }
        if (c == '#') {
            in_line_comment = true;
            continue;
        }
        if (c == '\'') {
            in_quote = true;
            cur += c;
            continue;
        }
        if (c == ';') {
            std::string trimmed = Trim(cur);
            if (!trimmed.empty()) stmts.push_back(std::move(trimmed));
            cur.clear();
        } else {
            cur += c;
        }
    }
    std::string rem = Trim(cur);
    if (!rem.empty()) stmts.push_back(std::move(rem));
    return stmts;
}

size_t FindValuesKeyword(const std::string& stmt) {
    bool in_quote = false;
    for (size_t i = 0; i < stmt.size(); ++i) {
        char c = stmt[i];
        if (in_quote) {
            if (c == '\'' && i + 1 < stmt.size() && stmt[i + 1] == '\'') { ++i; continue; }
            if (c == '\\' && i + 1 < stmt.size()) { ++i; continue; }
            if (c == '\'') in_quote = false;
            continue;
        }
        if (c == '\'') { in_quote = true; continue; }
        if (i + 6 <= stmt.size()) {
            bool prev_ok = (i == 0) || !std::isalnum(static_cast<unsigned char>(stmt[i - 1]));
            bool next_ok = (i + 6 == stmt.size()) || !std::isalnum(static_cast<unsigned char>(stmt[i + 6]));
            if (prev_ok && next_ok && ToUpper(stmt.substr(i, 6)) == "VALUES") return i;
        }
    }
    return std::string::npos;
}

std::vector<std::string> ExtractColumns(const std::string& header) {
    auto open = header.find('(');
    auto close = header.rfind(')');
    if (open == std::string::npos || close == std::string::npos || close <= open) return {};
    std::vector<std::string> cols;
    std::stringstream ss(header.substr(open + 1, close - open - 1));
    std::string col;
    while (std::getline(ss, col, ',')) {
        std::string c = ToLower(StripBackticks(col));
        if (!c.empty()) cols.push_back(std::move(c));
    }
    return cols;
}

std::vector<std::vector<std::string>> ExtractTuples(const std::string& after_values) {
    std::vector<std::vector<std::string>> tuples;
    bool in_quote = false;
    int depth = 0;
    std::vector<std::string> cur_tuple;
    std::string cur_val;

    for (size_t i = 0; i < after_values.size(); ++i) {
        char c = after_values[i];
        if (in_quote) {
            cur_val += c;
            if (c == '\'' && i + 1 < after_values.size() && after_values[i + 1] == '\'') {
                cur_val += after_values[i + 1];
                ++i;
            } else if (c == '\\' && i + 1 < after_values.size()) {
                cur_val += after_values[i + 1];
                ++i;
            } else if (c == '\'') {
                in_quote = false;
            }
            continue;
        }
        if (c == '\'') {
            in_quote = true;
            cur_val += c;
            continue;
        }
        if (c == '(') {
            ++depth;
            if (depth == 1) { cur_tuple.clear(); cur_val.clear(); }
            else cur_val += c;
        } else if (c == ')') {
            --depth;
            if (depth == 0) {
                cur_tuple.push_back(Trim(cur_val));
                tuples.push_back(std::move(cur_tuple));
                cur_tuple.clear();
                cur_val.clear();
            } else if (depth > 0) cur_val += c;
        } else if (c == ',' && depth == 1) {
            cur_tuple.push_back(Trim(cur_val));
            cur_val.clear();
        } else if (depth >= 1) {
            cur_val += c;
        }
    }
    return tuples;
}

} // namespace

ZoneWorkspace ParsePhasingSql(const std::string& sql) {
    ZoneWorkspace ws;
    auto statements = SplitStatements(sql);

    for (const auto& stmt : statements) {
        size_t values_pos = FindValuesKeyword(stmt);
        if (values_pos == std::string::npos) continue;

        std::string header = stmt.substr(0, values_pos);
        std::string upper_hdr = ToUpper(header);
        if (upper_hdr.find("INSERT") == std::string::npos) continue;

        auto cols = ExtractColumns(header);
        auto tuples = ExtractTuples(stmt.substr(values_pos + 6));

        if (upper_hdr.find("PHASE_DEFINITIONS") != std::string::npos) {
            static const std::vector<std::string> def_cols = {
                "zoneid", "entry", "phasemask", "phaseid", "preloadmapid", "visiblemapid", "uiworldmapareaid", "flags", "comment"
            };
            for (const auto& t : tuples) {
                PhaseDefinitionRow row;
                const auto& use_cols = (cols.size() == t.size()) ? cols : def_cols;
                for (size_t i = 0; i < t.size() && i < use_cols.size(); ++i) {
                    const std::string& c = use_cols[i];
                    if (c == "zoneid") row.zone_id = static_cast<uint32_t>(ParseU64(t[i]));
                    else if (c == "entry") row.entry = static_cast<uint16_t>(ParseU64(t[i]));
                    else if (c == "phasemask") row.phasemask = ParseU64(t[i]);
                    else if (c == "phaseid") row.phase_id = ParseSqlStr(t[i]);
                    else if (c == "preloadmapid") row.preload_map_id = static_cast<uint16_t>(ParseU64(t[i]));
                    else if (c == "visiblemapid") row.visible_map_id = static_cast<uint16_t>(ParseU64(t[i]));
                    else if (c == "uiworldmapareaid") row.ui_world_map_area_id = static_cast<uint16_t>(ParseU64(t[i]));
                    else if (c == "flags") row.flags = static_cast<uint8_t>(ParseU64(t[i]));
                    else if (c == "comment") row.comment = ParseSqlStr(t[i]);
                }
                if (ws.zone_id == 0 && row.zone_id > 0) ws.zone_id = row.zone_id;
                ws.phase_defs.push_back(std::move(row));
            }
        } else if (upper_hdr.find("CONDITIONS") != std::string::npos) {
            static const std::vector<std::string> def_cols = {
                "sourcetypeorreferenceid", "sourcegroup", "sourceentry", "sourceid", "elsegroup",
                "conditiontypeorreference", "conditiontarget", "conditionvalue1", "conditionvalue2", "conditionvalue3",
                "negativecondition", "errortextid", "scriptname", "comment"
            };
            for (const auto& t : tuples) {
                if (t.size() < 11) continue;
                ConditionRow row;
                const auto& use_cols = (cols.size() == t.size()) ? cols : def_cols;
                for (size_t i = 0; i < t.size() && i < use_cols.size(); ++i) {
                    const std::string& c = use_cols[i];
                    if (c == "sourcetypeorreferenceid") row.source_type = static_cast<int32_t>(ParseI64(t[i]));
                    else if (c == "sourcegroup") row.source_group = static_cast<uint32_t>(ParseU64(t[i]));
                    else if (c == "sourceentry") row.source_entry = static_cast<int32_t>(ParseI64(t[i]));
                    else if (c == "sourceid") row.source_id = static_cast<uint32_t>(ParseU64(t[i]));
                    else if (c == "elsegroup") row.else_group = static_cast<uint32_t>(ParseU64(t[i]));
                    else if (c == "conditiontypeorreference") row.condition_type = static_cast<int32_t>(ParseI64(t[i]));
                    else if (c == "conditiontarget") row.condition_target = static_cast<uint8_t>(ParseU64(t[i]));
                    else if (c == "conditionvalue1") row.val1 = static_cast<uint32_t>(ParseU64(t[i]));
                    else if (c == "conditionvalue2") row.val2 = static_cast<uint32_t>(ParseU64(t[i]));
                    else if (c == "conditionvalue3") row.val3 = static_cast<uint32_t>(ParseU64(t[i]));
                    else if (c == "negativecondition") row.negative = (ParseI64(t[i]) != 0 || ToLower(Trim(t[i])) == "true");
                    else if (c == "errortextid") row.error_text_id = static_cast<uint32_t>(ParseU64(t[i]));
                    else if (c == "scriptname") row.script_name = ParseSqlStr(t[i]);
                    else if (c == "comment") row.comment = ParseSqlStr(t[i]);
                }
                if (row.source_type == 35) {
                    ws.terrain_conds.push_back(std::move(row));
                } else {
                    if (ws.zone_id == 0 && row.source_type == 23 && row.source_group > 0) ws.zone_id = row.source_group;
                    ws.phase_conds.push_back(std::move(row));
                }
            }
        } else if (upper_hdr.find("PHASE_AREA") != std::string::npos) {
            for (const auto& t : tuples) {
                if (t.size() >= 2) {
                    ws.phase_areas.push_back({static_cast<uint32_t>(ParseU64(t[0])), static_cast<uint32_t>(ParseU64(t[1])), false});
                }
            }
        } else if (upper_hdr.find("TERRAIN_SWAP_DEFAULTS") != std::string::npos) {
            for (const auto& t : tuples) {
                if (t.size() >= 2) {
                    TerrainSwapDefaultRow row{static_cast<uint32_t>(ParseU64(t[0])), static_cast<uint32_t>(ParseU64(t[1]))};
                    if (ws.map_id == 0 && row.map_id > 0) ws.map_id = row.map_id;
                    ws.terrain_defaults.push_back(row);
                }
            }
        } else if (upper_hdr.find("TERRAIN_WORLDMAP") != std::string::npos) {
            for (const auto& t : tuples) {
                if (t.size() >= 2) {
                    ws.terrain_worldmaps.push_back({static_cast<uint32_t>(ParseU64(t[0])), static_cast<uint32_t>(ParseU64(t[1]))});
                }
            }
        }
    }

    return ws;
}

} // namespace phaser
