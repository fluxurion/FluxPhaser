#include "PhaserController.h"
#include "../platform/WinPlatform.h"

#include <sstream>
#include <stdexcept>

namespace phaser {

WorkspaceSession PhaserController::CaptureSession() const {
    auto session = zone_baseline_;
    session.workspace = BuildWorkspaceData();
    session.zone = active_zone_id_;
    session.export_slug = export_slug_;
    return session;
}

void PhaserController::RestoreSession(const WorkspaceSession& session) {
    const auto& w = session.workspace;
    phase_defs_ = w.phase_defs;
    phase_areas_ = w.phase_areas;
    clear_phase_area_ids_ = {w.clear_phase_area_ids.begin(), w.clear_phase_area_ids.end()};
    phase_names_ = w.phase_names;
    terrain_swaps_ = w.terrain_swaps;
    terrain_worldmaps_ = w.terrain_worldmaps;
    spell_phases_ = w.spell_phases;
    conditions_ = w.conditions;
    spawn_batches_ = w.spawn_batches;
    zone_spawns_ = w.zone_spawns;
    settings_.create_phase_name_table = w.include_create_phase_name;
    export_include_phase_name_ = w.include_phase_name_sql;
    export_clear_phase_area_ = w.clear_phase_area_for_zones;
    export_title_ = w.update_title;
    export_slug_ = session.export_slug;
    active_zone_id_ = session.zone;
    zone_input_str_ = session.zone ? std::to_string(session.zone) : "";
    expanded_phase_defs_.clear();
    phase_list_filter_.clear();
    spawn_phase_filter_.clear();
    zone_baseline_ = session;
    zone_baseline_.workspace = {};
}

void PhaserController::RecordWorkspaceEdit(WorkspaceSession before) {
    if (before == CaptureSession()) return;
    if (undo_.size() >= 20) undo_.erase(undo_.begin());
    undo_.push_back(std::move(before));
    redo_.clear();
}

bool PhaserController::HandleWorkspaceAction(const std::string& action) {
    if (action == "undo-workspace" || action == "redo-workspace") {
        if (!pending_tasks_.empty()) { ShowToast("Wait for the DB operation to finish"); return true; }
        auto& from = action == "undo-workspace" ? undo_ : redo_;
        auto& to = action == "undo-workspace" ? redo_ : undo_;
        if (from.empty()) { ShowToast("No workspace edits to " + action.substr(0, 4)); return true; }
        to.push_back(CaptureSession());
        RestoreSession(from.back());
        from.pop_back();
        project_status_.clear();
        active_modal_ = ModalType::None;
        active_popup_ = PopupType::None;
        RenderAll();
        ShowToast(action == "undo-workspace" ? "Workspace edit undone" : "Workspace edit redone");
        return true;
    }
    if (action == "show-export-changes" || action == "show-simulation") {
        if (action == "show-export-changes") show_export_changes_ = !show_export_changes_;
        else {
            show_simulation_ = !show_simulation_;
            if (sim_zone_.empty()) sim_zone_ = std::to_string(EffectiveActiveZoneId());
        }
        RenderSqlStudio();
        return true;
    }
    if (action == "run-simulation") { RenderSqlStudio(); return true; }
    if (action == "check-project-db") { CheckProjectBaseline(); return true; }
    if (action != "open-project" && action != "save-project") return false;
    if (!pending_tasks_.empty()) { ShowToast("Wait for the DB operation to finish"); return true; }
    try {
        std::string error;
        if (action == "save-project") {
            auto path = SaveFileDialogSql("workspace.fluxphaser", "Save FluxPhaser project", true);
            if (path.empty()) return true;
            if (!WriteTextFileUtf8(path, EncodeWorkspaceSession(CaptureSession()), error))
                throw std::runtime_error(error.empty() ? "Project write failed" : error);
            ShowToast("Project saved", "success");
        } else {
            auto path = OpenFileDialogSql("Open FluxPhaser project", true);
            if (path.empty()) return true;
            std::string text;
            if (!ReadTextFileUtf8(path, text, error)) throw std::runtime_error(error);
            auto session = DecodeWorkspaceSession(text);
            RestoreSession(session);
            active_module_ = Module::SqlStudio;
            show_export_changes_ = true;
            sim_zone_ = std::to_string(EffectiveActiveZoneId());
            project_status_.clear();
            RenderAll();
            CheckProjectBaseline();
        }
    } catch (const std::exception& e) { ShowToast(e.what(), "error"); }
    return true;
}

void PhaserController::CheckProjectBaseline() {
    if (!zone_baseline_.db_zone || !connected_) {
        project_status_ = connected_ ? "No exact zone baseline saved for DB comparison." : "Offline: saved baseline has not been verified.";
        if (active_module_ == Module::SqlStudio) RenderSqlStudio();
        return;
    }
    if (!pending_tasks_.empty()) { ShowToast("Wait for the DB operation to finish"); return; }
    auto saved = zone_baseline_;
    project_status_ = "Checking saved zone baseline...";
    if (active_module_ == Module::SqlStudio) RenderSqlStudio();
    RunAsyncDb([this, saved]() -> std::function<void()> {
        WorkspaceSession current;
        current.db_zone = saved.db_zone;
        std::string error;
        bool ok = db_.LoadZoneExact(current.db_zone, current.db_defs, current.db_conditions, current.db_areas, error);
        auto changed = ok ? CompareZoneBaseline(saved, current) : std::vector<std::string>{};
        return [this, ok, error, changed, saved]() {
            if (!(zone_baseline_ == saved)) return;
            project_status_ = !ok ? "DB check failed: " + error : changed.empty() ? "Saved zone baseline matches the connected DB (zone definitions, gates and area rows only)." : "DB drift in zone " + std::to_string(saved.db_zone) + ":";
            for (const auto& table : changed) project_status_ += " " + table + ";";
            if (!ok || !changed.empty()) ShowToast(project_status_, "error");
            if (active_module_ == Module::SqlStudio) RenderSqlStudio();
        };
    });
}

std::string PhaserController::BuildWorkspacePanelRml() const {
    std::ostringstream html;
    html << "<div class=\"glass-card\">"
         << "<button class=\"btn-ghost\" data-action=\"show-export-changes\">" << (settings_.lang == Lang::Hu ? "Változáslista" : "Export changes") << "</button> "
         << "<button class=\"btn-ghost\" data-action=\"show-simulation\">" << (settings_.lang == Lang::Hu ? "Szimulátor" : "Simulator") << "</button> "
         << "<button class=\"btn-ghost\" data-action=\"check-project-db\">DB check</button>";
    if (!project_status_.empty()) html << "<div class=\"msg-banner\">" << EscapeXml(project_status_) << "</div>";
    if (show_export_changes_) {
        html << "<div class=\"module-sub\">Scope of generated SQL. Before values are loaded snapshots, not live DB counts. DELETE scopes can include rows not loaded here.</div>";
        for (const auto& [table, changes] : DescribeExport(CaptureSession())) {
            html << "<div class=\"field-label\">" << EscapeXml(table) << " (" << changes.size() << " preview entries)</div>";
            for (const auto& change : changes)
                html << (change.starts_with("DELETE") || change.starts_with("REPLACE") ? "<div class=\"msg-banner error\">" : "<div>") << EscapeXml(change) << "</div>";
        }
    }
    if (show_simulation_) {
        html << "<div class=\"module-sub\">Approximate workspace simulation, not a HeronCore runtime guarantee. Spawn matches only show PhaseId overlap, not full visibility.</div>";
        auto field = [&](const char* label, const char* key, const std::string& value) {
            html << "<div class=\"field-label\">" << label << "</div><input type=\"text\" class=\"text\" data-input=\"sim-" << key << "\" value=\"" << EscapeXml(value) << "\" />";
        };
        field("Zone ID", "zone", sim_zone_);
        field("Area ID (optional)", "area", sim_area_);
        field("Map ID", "map", sim_map_);
        field("Player level", "level", sim_level_);
        field("Quests: ID=status pairs (none, taken, complete, rewarded, failed)", "quests", sim_quests_);
        field("Active aura IDs (space separated)", "auras", sim_auras_);
        html << "<div><button class=\"btn-primary\" data-action=\"run-simulation\">Simulate</button></div>";
        try {
            auto number = [](const std::string& value) -> uint32_t {
                if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos) throw std::runtime_error("Expected a numeric ID or level");
                auto n = std::stoull(value);
                if (n > UINT32_MAX) throw std::runtime_error("Numeric input out of range");
                return static_cast<uint32_t>(n);
            };
            SimulationInput input;
            input.zone = number(sim_zone_);
            input.area = sim_area_.empty() ? 0 : number(sim_area_);
            input.map = number(sim_map_);
            auto level = number(sim_level_);
            if (!level || level > 255) throw std::runtime_error("Level must be 1–255");
            input.level = static_cast<int>(level);
            using Quest = SimulationInput::QuestStatus;
            const std::map<std::string, Quest> states{{"none", Quest::None}, {"taken", Quest::Taken}, {"complete", Quest::Complete}, {"rewarded", Quest::Rewarded}, {"failed", Quest::Failed}};
            std::istringstream quests(sim_quests_), auras(sim_auras_);
            for (std::string token; quests >> token;) {
                auto pos = token.find('=');
                if (pos == std::string::npos || !states.contains(token.substr(pos + 1))) throw std::runtime_error("Use quest pairs like 50001=rewarded 50002=taken");
                input.quests[number(token.substr(0, pos))] = states.at(token.substr(pos + 1));
            }
            for (std::string token; auras >> token;) input.auras.insert(number(token));
            auto result = SimulatePhasing(BuildWorkspaceData(), input);
            if (result.uncertain) html << "<div class=\"msg-banner error\">Partial result: unknown conditions or unsupported fields can change the final state.</div>";
            html << "<div>PhaseIds:";
            for (auto id : result.phases) html << ' ' << id;
            html << "</div><div>Terrain swaps:";
            for (auto id : result.swaps) html << ' ' << id;
            html << "</div><div class=\"field-label\">Evaluation trace</div>";
            for (const auto& line : result.trace) html << "<div>" << EscapeXml(line) << "</div>";
            html << "<div class=\"field-label\">Matching loaded spawns: " << result.matching_spawns.size() << "</div>";
            for (const auto& line : result.matching_spawns) html << "<div>" << EscapeXml(line) << "</div>";
        } catch (const std::exception& e) { html << "<div class=\"msg-banner error\">" << EscapeXml(e.what()) << "</div>"; }
    }
    html << "</div>";
    return html.str();
}

} // namespace phaser
