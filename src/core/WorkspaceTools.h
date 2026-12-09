#pragma once

#include "PhaseSqlGenerator.h"
#include <map>
#include <set>
#include <string>

namespace phaser {

struct WorkspaceSession {
    PhaseWorkspaceData workspace;
    uint32_t zone = 0;
    std::string export_slug;
    // Exact zone data from the last successful load, not a copy of edited rows.
    std::vector<PhaseDefinitionRow> db_defs;
    std::vector<PhaseConditionRow> db_conditions;
    std::vector<PhaseAreaRow> db_areas;
    uint32_t db_zone = 0;
    bool operator==(const WorkspaceSession&) const;
};

std::string EncodeWorkspaceSession(const WorkspaceSession& session);
WorkspaceSession DecodeWorkspaceSession(const std::string& text);
std::map<std::string, std::vector<std::string>> DescribeExport(const WorkspaceSession& session);
std::vector<std::string> CompareZoneBaseline(const WorkspaceSession& saved, const WorkspaceSession& current);

struct SimulationInput {
    enum class QuestStatus { None, Taken, Complete, Rewarded, Failed };
    uint32_t zone = 0;
    uint32_t area = 0;
    uint32_t map = 0;
    int level = 1;
    std::map<uint32_t, QuestStatus> quests;
    std::set<uint32_t> auras;
};

struct SimulationResult {
    std::set<uint32_t> phases;
    std::set<uint32_t> swaps;
    std::vector<std::string> trace;
    std::vector<std::string> matching_spawns;
    bool uncertain = false;
};

SimulationResult SimulatePhasing(const PhaseWorkspaceData& ws, const SimulationInput& input);

} // namespace phaser
