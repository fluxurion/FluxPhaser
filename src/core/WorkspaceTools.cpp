#include "WorkspaceTools.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <charconv>
#include <sstream>
#include <stdexcept>

namespace phaser {
using nlohmann::json;
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PhaseDefinitionRow, zone_id, entry, phasemask, phase_id, preload_map_id, visible_map_id, ui_worldmap_area_id, flags, comment)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PhaseAreaRow, area_id, phase_id, comment, disabled)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PhaseNameRow, id, name)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(TerrainSwapDefaultRow, map_id, terrain_swap_map, comment)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(TerrainWorldMapRow, terrain_swap_map, world_map_area, comment)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(SpellPhaseRow, spell_id, phasemask, terrain_swap_map, phase_id)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(SpawnPhaseBatch, table, filter_mode, filter_value, phase_id, phase_mask)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ZoneSpawnRow, is_gameobject, guid, entry, name, map, zone_id, area_id, phase_mask, phase_id, orig_phase_id, orig_phase_mask, pos_x, pos_y, pos_z, orientation, spawn_time, is_new, dirty, marked_delete)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PhaseConditionRow, source_type, source_group, source_entry, source_id, else_group, condition_type, condition_target, value1, value2, value3, negative, error_text_id, script_name, comment)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PhaseWorkspaceData, clear_phase_area_ids, phase_defs, phase_areas, phase_names, terrain_swaps, terrain_worldmaps, spell_phases, conditions, spawn_batches, zone_spawns, include_create_phase_name, include_phase_name_sql, clear_phase_area_for_zones, update_title)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(WorkspaceSession, workspace, zone, export_slug, db_defs, db_conditions, db_areas, db_zone)

bool WorkspaceSession::operator==(const WorkspaceSession& other) const {
    return json(*this) == json(other);
}

std::string EncodeWorkspaceSession(const WorkspaceSession& session) {
    return json{{"format", "FluxPhaser"}, {"version", 1}, {"session", session}}.dump(2);
}

WorkspaceSession DecodeWorkspaceSession(const std::string& text) {
    auto data = json::parse(text);
    if (data.at("format") != "FluxPhaser" || data.at("version") != 1)
        throw std::runtime_error("Unsupported FluxPhaser project format");
    return data.at("session").get<WorkspaceSession>();
}

namespace {
template<class Rows>
auto CanonicalRows(const Rows& rows) {
    std::multiset<json> result;
    for (const auto& row : rows) result.emplace(row);
    return result;
}

std::set<uint32_t> PhaseIds(const std::string& text) {
    std::set<uint32_t> ids;
    std::istringstream in(text);
    for (std::string word; in >> word;) {
        uint32_t id = 0;
        auto [end, ec] = std::from_chars(word.data(), word.data() + word.size(), id);
        if (ec == std::errc{} && end == word.data() + word.size() && id) ids.insert(id);
    }
    return ids;
}

std::string PhaseInfo(const std::string& phase, uint32_t mask) {
    return "PhaseId=" + phase + ", phaseMask=" + std::to_string(mask);
}
} // namespace

std::vector<std::string> CompareZoneBaseline(const WorkspaceSession& saved, const WorkspaceSession& current) {
    std::vector<std::string> changed;
    if (!saved.db_zone || saved.db_zone != current.db_zone) return {"Zone baseline unavailable"};
    if (CanonicalRows(saved.db_defs) != CanonicalRows(current.db_defs)) changed.push_back("phase_definitions");
    if (CanonicalRows(saved.db_conditions) != CanonicalRows(current.db_conditions)) changed.push_back("conditions (SourceType 23)");
    if (CanonicalRows(saved.db_areas) != CanonicalRows(current.db_areas)) changed.push_back("phase_area");
    return changed;
}

std::map<std::string, std::vector<std::string>> DescribeExport(const WorkspaceSession& session) {
    const auto& ws = session.workspace;
    std::map<std::string, std::vector<std::string>> result;
    std::set<uint32_t> zones;
    std::set<uint32_t> areas(ws.clear_phase_area_ids.begin(), ws.clear_phase_area_ids.end());
    for (const auto& row : ws.phase_defs) zones.insert(row.zone_id);
    for (const auto& row : ws.phase_areas) areas.insert(row.area_id);
    if (ws.clear_phase_area_for_zones) areas.insert(zones.begin(), zones.end());
    for (const auto& old : session.db_areas) {
        if (areas.contains(old.area_id) && std::none_of(ws.phase_areas.begin(), ws.phase_areas.end(), [&](const auto& row) {
            return old.area_id == row.area_id && old.phase_id == row.phase_id;
        })) result["phase_area"].push_back("DELETE: AreaId " + std::to_string(old.area_id) + ", PhaseId " + std::to_string(old.phase_id));
    }
    for (const auto& old : session.db_defs) {
        if (zones.contains(old.zone_id) && std::none_of(ws.phase_defs.begin(), ws.phase_defs.end(), [&](const auto& row) {
            return old.zone_id == row.zone_id && old.entry == row.entry;
        })) result["phase_definitions"].push_back("DELETE: zone " + std::to_string(old.zone_id) + ", entry " + std::to_string(old.entry));
    }
    for (const auto& row : ws.phase_defs) {
        auto old = std::find_if(session.db_defs.begin(), session.db_defs.end(), [&](const auto& item) {
            return item.zone_id == row.zone_id && item.entry == row.entry;
        });
        if (old != session.db_defs.end() && json(*old) == json(row)) continue;
        result["phase_definitions"].push_back("Zone " + std::to_string(row.zone_id) + ", entry " + std::to_string(row.entry) + ": " +
            (old != session.db_defs.end() ? "PhaseId=" + old->phase_id : "not in loaded baseline") + " -> PhaseId=" + row.phase_id + " (flags " + std::to_string(row.flags) + ")");
    }
    for (const auto& row : ws.zone_spawns) {
        if (!row.dirty && !row.marked_delete && !row.is_new) continue;
        auto& list = result[row.is_gameobject ? "gameobject" : "creature"];
        std::string key = "GUID " + std::to_string(row.guid) + ": ";
        if (row.marked_delete) list.push_back("DELETE: " + key + PhaseInfo(row.orig_phase_id, row.orig_phase_mask));
        else if (row.is_new) list.push_back("REPLACE: " + key + PhaseInfo(row.phase_id, row.phase_mask));
        else list.push_back(key + PhaseInfo(row.orig_phase_id, row.orig_phase_mask) + " -> " + PhaseInfo(row.phase_id, row.phase_mask));
    }
    // Derive scope lines from the actual export, including replacement DELETEs.
    for (const auto& stmt : SplitSqlStatements(GenerateFullPhasingSQL(ws, false))) {
        auto first = stmt.find('`');
        if (first == std::string::npos) continue;
        auto last = stmt.find('`', first + 1);
        if (last == std::string::npos) continue;
        auto table = stmt.substr(first + 1, last - first - 1);
        auto where = stmt.find(" WHERE ", last);
        bool spawn = table == "creature" || table == "gameobject";
        if (stmt.starts_with("DELETE")) {
            if (!spawn && where != std::string::npos) result[table].push_back("DELETE scope: " + stmt.substr(where + 7));
        } else if (stmt.starts_with("INSERT")) {
            if (!spawn) result[table].push_back("INSERT: exported workspace rows (see SQL below)");
        } else if (stmt.starts_with("UPDATE") && where != std::string::npos) {
            if (!spawn || stmt.substr(where + 7).find("`guid` = ") != 0)
                result[table].push_back("UPDATE scope (live count unknown): " + stmt.substr(last + 1));
        } else if (stmt.starts_with("CREATE")) {
            result[table].push_back("CREATE TABLE IF NOT EXISTS");
        }
    }
    return result;
}

namespace {
enum class State { No, Yes, Unknown };
const char* Label(State s) { return s == State::Yes ? "pass" : s == State::No ? "fail" : "unknown"; }

State Evaluate(const PhaseConditionRow& c, const SimulationInput& in) {
    if (c.condition_target != 0 || !c.script_name.empty() || c.source_id != 0) return State::Unknown;
    using Quest = SimulationInput::QuestStatus;
    auto quest = in.quests.find(static_cast<uint32_t>(c.value1));
    bool pass = false;
    switch (c.condition_type) {
    case 0: pass = true; break;
    case 1: if (c.value2 || c.value3) return State::Unknown; pass = in.auras.contains(c.value1); break;
    case 4: pass = in.zone == static_cast<uint32_t>(c.value1); break;
    case 22: pass = in.map == static_cast<uint32_t>(c.value1); break;
    case 23: if (!in.area) return State::Unknown; pass = in.area == static_cast<uint32_t>(c.value1); break;
    case 8: case 9: case 14: case 28:
        if (quest == in.quests.end()) return State::Unknown;
        if (c.condition_type == 8) pass = quest->second == Quest::Rewarded;
        if (c.condition_type == 9) pass = quest->second == Quest::Taken;
        if (c.condition_type == 14) pass = quest->second == Quest::None;
        if (c.condition_type == 28) pass = quest->second == Quest::Complete;
        break;
    case 27:
        switch (c.value2) {
        case 0: pass = in.level == c.value1; break;
        case 1: pass = in.level > c.value1; break;
        case 2: pass = in.level < c.value1; break;
        case 3: pass = in.level >= c.value1; break;
        case 4: pass = in.level <= c.value1; break;
        default: return State::Unknown;
        }
        break;
    default: return State::Unknown;
    }
    return pass != c.negative ? State::Yes : State::No;
}
} // namespace

SimulationResult SimulatePhasing(const PhaseWorkspaceData& ws, const SimulationInput& in) {
    SimulationResult out;
    auto gate = [&](int type, uint32_t group, int entry, const std::string& name) {
        std::map<uint32_t, State> groups;
        for (const auto& c : ws.conditions) {
            if (c.source_type != type || c.source_group != group || c.source_entry != entry) continue;
            State s = Evaluate(c, in);
            out.trace.push_back(name + " / ElseGroup " + std::to_string(c.else_group) + " / " +
                (c.negative ? "NOT " : "") + "type " + std::to_string(c.condition_type) + " (" +
                std::to_string(c.value1) + ", " + std::to_string(c.value2) + ", " + std::to_string(c.value3) + "): " + Label(s));
            auto& g = groups.try_emplace(c.else_group, State::Yes).first->second;
            if (s == State::No || (s == State::Unknown && g == State::Yes)) g = s;
        }
        State state = groups.empty() ? State::Yes : State::No;
        for (const auto& [id, status] : groups) {
            out.trace.push_back(name + " / ElseGroup " + std::to_string(id) + ": " + Label(status));
            if (status == State::Yes || (status == State::Unknown && state == State::No)) state = status;
        }
        if (state == State::Unknown) out.uncertain = true;
        out.trace.push_back(name + ": " + Label(state) + (groups.empty() ? " (no loaded conditions)" : ""));
        return state == State::Yes;
    };
    for (const auto& row : ws.phase_areas) {
        if (in.area && in.area == row.area_id && !row.disabled) {
            out.phases.insert(row.phase_id);
            out.trace.push_back("phase_area: added PhaseId " + std::to_string(row.phase_id));
        }
    }
    std::vector<const PhaseDefinitionRow*> defs;
    for (const auto& row : ws.phase_defs) if (row.zone_id == in.zone) defs.push_back(&row);
    std::stable_sort(defs.begin(), defs.end(), [](auto a, auto b) { return a->entry < b->entry; });
    bool stopped = false;
    for (auto row : defs) {
        std::string name = "Entry " + std::to_string(row->entry);
        if (stopped) { out.trace.push_back(name + ": skipped (NO_MORE_PHASES)"); continue; }
        if (!gate(23, row->zone_id, row->entry, name)) continue;
        if ((row->flags & 5) == 5 || row->flags & ~7) {
            out.uncertain = true;
            out.trace.push_back(name + ": unsupported or conflicting flags");
            continue;
        }
        if (row->flags & 1) { out.phases.clear(); out.trace.push_back(name + ": overwrite previous PhaseIds"); }
        for (auto id : PhaseIds(row->phase_id)) {
            if (row->flags & 4) out.phases.erase(id); else out.phases.insert(id);
        }
        if (row->preload_map_id) out.swaps.insert(row->preload_map_id);
        stopped = (row->flags & 2) != 0;
        if (row->phasemask || row->visible_map_id || row->ui_worldmap_area_id) {
            out.uncertain = true;
            out.trace.push_back(name + ": legacy mask / map fields are not fully modeled");
        }
    }
    for (const auto& swap : ws.terrain_swaps) {
        if (swap.map_id == in.map && gate(35, 0, static_cast<int>(swap.terrain_swap_map), "Terrain swap " + std::to_string(swap.terrain_swap_map)))
            out.swaps.insert(swap.terrain_swap_map);
    }
    for (const auto& spawn : ws.zone_spawns) {
        if (spawn.marked_delete || spawn.map != in.map || spawn.zone_id != in.zone) continue;
        auto ids = PhaseIds(spawn.phase_id);
        if (std::any_of(ids.begin(), ids.end(), [&](auto id) { return out.phases.contains(id); }))
            out.matching_spawns.push_back(std::string(spawn.is_gameobject ? "gameobject " : "creature ") + std::to_string(spawn.guid) + " - " + spawn.name + " (PhaseId=" + spawn.phase_id + ")");
    }
    return out;
}

} // namespace phaser
