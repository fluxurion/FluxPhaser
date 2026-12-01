#include "PhaseValidator.h"
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace phaser {

namespace {

std::vector<std::string> SplitPhaseIds(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream iss(s);
    std::string tok;
    while (iss >> tok) out.push_back(tok);
    return out;
}

} // namespace

std::vector<AuditIssue> AuditWorkspace(const ZoneWorkspace& ws) {
    std::vector<AuditIssue> issues;

    std::unordered_set<uint16_t> seen_entries;
    std::unordered_set<std::string> defined_phase_ids;

    for (const auto& pd : ws.phase_defs) {
        if (!seen_entries.insert(pd.entry).second) {
            issues.push_back({
                "error",
                "phase_definitions",
                "Duplicate entry #" + std::to_string(pd.entry) + " in zone " + std::to_string(pd.zone_id) + ".",
                "",
                pd.entry
            });
        }

        if ((pd.flags & PHASE_FLAG_OVERWRITE_EXISTING) && (pd.flags & PHASE_FLAG_NEGATE_PHASE)) {
            issues.push_back({
                "error",
                "phase_definitions",
                "Entry #" + std::to_string(pd.entry) + " sets both OVERWRITE_EXISTING (0x01) and NEGATE_PHASE (0x04); core ignores NEGATE.",
                "fix-flag-conflict",
                pd.entry
            });
        }

        if (pd.preload_map_id > 0 || pd.visible_map_id > 0) {
            issues.push_back({
                "warn",
                "terrain_swap",
                "Entry #" + std::to_string(pd.entry) + " uses legacy PreloadMapID/VisibleMapID on phase_definitions instead of SourceType=35 conditions.",
                "fix-clear-legacy-terrain",
                pd.entry
            });
        }

        for (const auto& pid : SplitPhaseIds(pd.phase_id)) {
            defined_phase_ids.insert(pid);
        }

        // Gather SourceType=23 conditions for this entry
        std::vector<const ConditionRow*> conds;
        for (const auto& c : ws.phase_conds) {
            if (c.source_type == 23 && c.source_entry == static_cast<int32_t>(pd.entry) &&
                (c.source_group == pd.zone_id || c.source_group == ws.zone_id)) {
                conds.push_back(&c);
            }
        }

        if (conds.empty()) {
            issues.push_back({
                "warn",
                "conditions",
                "Entry #" + std::to_string(pd.entry) + " (phaseId '" + pd.phase_id + "') has NO conditions (always active for all players in zone).",
                "",
                pd.entry
            });
        } else {
            // Check per ElseGroup for opening quest gate without closing quest gate
            std::unordered_map<uint32_t, std::vector<const ConditionRow*>> by_eg;
            for (const auto* c : conds) by_eg[c->else_group].push_back(c);

            for (const auto& [eg, group] : by_eg) {
                bool has_open = false;
                bool has_close = false;
                for (const auto* c : group) {
                    if ((c->condition_type == 8 && !c->negative) ||
                        (c->condition_type == 14 && c->negative) ||
                        (c->condition_type == 9 && !c->negative)) {
                        has_open = true;
                    }
                    if ((c->condition_type == 8 && c->negative) ||
                        (c->condition_type == 14 && !c->negative)) {
                        has_close = true;
                    }
                }
                if (has_open && !has_close && group.size() == 1) {
                    issues.push_back({
                        "info",
                        "conditions",
                        "Entry #" + std::to_string(pd.entry) + " ElseGroup " + std::to_string(eg) + " opens on a quest without a closing quest condition.",
                        "",
                        pd.entry
                    });
                }
            }
        }
    }

    // Conflicting phase_area rows
    int active_pa = 0;
    for (const auto& pa : ws.phase_areas) {
        if (!pa.marked_delete) ++active_pa;
    }
    if (active_pa > 0 && !ws.phase_defs.empty()) {
        issues.push_back({
            "warn",
            "phase_area",
            std::to_string(active_pa) + " unconditional phase_area row(s) exist on area " + std::to_string(ws.zone_id) + " alongside phase_definitions.",
            "fix-mark-phase-area-del",
            0
        });
    }

    // Legacy phaseMask > 1 & orphan PhaseIds on spawns
    int legacy_mask_count = 0;
    int orphan_spawn_count = 0;
    for (const auto& sp : ws.spawns) {
        if (sp.phase_mask > 1) ++legacy_mask_count;
        if (!sp.phase_id.empty() && !ws.phase_defs.empty()) {
            for (const auto& pid : SplitPhaseIds(sp.phase_id)) {
                if (pid != "169" && defined_phase_ids.find(pid) == defined_phase_ids.end()) {
                    ++orphan_spawn_count;
                    break;
                }
            }
        }
    }
    if (legacy_mask_count > 0) {
        issues.push_back({
            "warn",
            "spawns",
            std::to_string(legacy_mask_count) + " spawn(s) still have legacy phaseMask > 1 (should migrate to PhaseId + phaseMask = 1).",
            "fix-clear-legacy-masks",
            0
        });
    }
    if (orphan_spawn_count > 0) {
        issues.push_back({
            "info",
            "spawns",
            std::to_string(orphan_spawn_count) + " spawn(s) reference a PhaseId not listed in zone " + std::to_string(ws.zone_id) + " phase_definitions.",
            "",
            0
        });
    }

    return issues;
}

} // namespace phaser
