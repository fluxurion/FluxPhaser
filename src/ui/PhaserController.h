#pragma once

#include "../core/WorkspaceTools.h"
#include "../core/Storage.h"
#include "../db/MySqlClient.h"

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/EventListener.h>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace Rml {
class Context;
class ElementDocument;
} // namespace Rml

namespace phaser {

class PhaserController {
public:
    PhaserController(Rml::Context* context, std::string ui_root);
    ~PhaserController();

    bool Initialize();
    void Tick();
    bool HandleGlobalKey(int sdl_keycode, bool ctrl);

    bool IsLightTheme() const { return settings_.theme == Theme::Light; }
    int ActiveModuleIndex() const { return static_cast<int>(active_module_); }

    void SetFullscreenHandler(std::function<void()> toggle_cb, std::function<bool()> query_cb) {
        toggle_fullscreen_ = std::move(toggle_cb);
        is_fullscreen_ = std::move(query_cb);
    }
    void RenderTopbarPublic() { RenderTopbar(); }

    void RunSmokeExercise();

private:
    enum class Module { PhaseDefs = 0, PhaseArea = 1, Terrain = 2, PhaseNames = 3, Spawns = 4, Templates = 5, SqlStudio = 6 };
    enum class ModalType { None, Db, ConfirmRun, ExportUpdate, ZoneBrowser };
    enum class PopupType { None, ConditionSelect, FlagsSelect };

    struct DomListener;
    friend struct DomListener;

    void OnDomEvent(Rml::Event& ev);
    void HandleClick(Rml::Element* target);
    void HandleInputChange(Rml::Element* target, bool from_enter = false);

    void RenderAll();
    void RenderSidebar();
    void RenderTopbar();
    void RenderContent();
    void RenderPhaseDefs();
    void RenderPhaseArea();
    void RenderTerrain();
    void RenderPhaseNames();
    void RenderSpawns();
    void RenderTemplates();
    void RenderSqlStudio();
    void RenderModal();
    void RenderPopup();
    void RenderToast();
    void ApplyBodyThemeClass();

    void ShowToast(const std::string& msg, const std::string& kind = "info");
    std::string T(const std::string& key) const;
    std::string ResolvePhaseNamesList(const std::string& space_ids) const;
    std::string LookupPhaseName(uint32_t id) const;
    uint32_t EffectiveActiveZoneId() const;
    std::string GetActiveZoneSummaryText() const;
    std::string BuildSidebarZoneListRml() const;
    std::string BuildSpawnsListRml() const;

    void LoadFromDbForActiveModule();
    void RefreshZonesSummary();
    void LoadZoneFromDb(uint32_t zone_id);
    void LoadZoneSpawnsFromDb(uint32_t zone_id);
    void SearchCreatureSpawns(bool by_guid);
    void AddPhaseToActiveZone();
    void DuplicatePhaseDef(size_t pd_idx);
    void AddNewZoneSpawn(bool is_gameobject, const std::string& phase_id);
    void DuplicateZoneSpawn(size_t idx);
    void ApplyPreset(const std::string& preset_id, bool append);
    void ConvertAreaToPhaseDef(size_t area_idx);
    void AddQuickGate(size_t pd_idx, const std::string& kind);
    void RunGeneratedSqlOnDb();
    void ExportSqlToFile();
    void WriteHeronCoreUpdateFile();
    void CopySqlToClipboard();
    void RunAsyncDb(std::function<std::function<void()>()> work);
    PhaseWorkspaceData BuildWorkspaceData() const;
    WorkspaceSession CaptureSession() const;
    void RestoreSession(const WorkspaceSession& session);
    void RecordWorkspaceEdit(WorkspaceSession before);
    bool HandleWorkspaceAction(const std::string& action);
    std::string BuildWorkspacePanelRml() const;
    void CheckProjectBaseline();

    WorkspaceSession zone_baseline_;
    std::vector<WorkspaceSession> undo_, redo_;
    std::string project_status_;
    std::string sim_zone_, sim_area_, sim_map_ = "0", sim_level_ = "1", sim_quests_, sim_auras_;
    bool show_export_changes_ = false;
    bool show_simulation_ = false;

    Rml::Context* context_ = nullptr;
    Rml::ElementDocument* doc_ = nullptr;
    std::string ui_root_;
    std::unique_ptr<DomListener> listener_;

    Storage storage_;
    AppSettings settings_;
    MySqlClient db_;
    bool connected_ = false;
    Module active_module_ = Module::PhaseDefs;

    // Workspace data
    std::vector<PhaseDefinitionRow> phase_defs_;
    std::vector<PhaseAreaRow> phase_areas_;
    std::set<uint32_t> clear_phase_area_ids_;
    std::vector<PhaseNameRow> phase_names_;
    std::vector<TerrainSwapDefaultRow> terrain_swaps_;
    std::vector<TerrainWorldMapRow> terrain_worldmaps_;
    std::vector<SpellPhaseRow> spell_phases_;
    std::vector<PhaseConditionRow> conditions_;
    std::vector<SpawnPhaseBatch> spawn_batches_;
    std::vector<ZoneSpawnRow> zone_spawns_;

    std::string db_filter_;
    std::string sidebar_zone_filter_;
    uint32_t active_zone_id_ = 0;
    std::string zone_input_str_;
    std::string phase_list_filter_;
    std::vector<ZonePhaseSummary> db_zones_;
    std::string zone_picker_filter_;
    bool zones_loading_ = false;
    bool spawns_loading_ = false;
    std::string spawn_type_filter_ = "all";
    std::string spawn_phase_filter_;
    std::string spawn_search_filter_;
    std::string creature_search_input_;
    bool creature_search_active_ = false;
    bool creature_search_truncated_ = false;
    std::set<uint64_t> creature_search_guids_;
    std::set<uint64_t> expanded_phase_defs_;
    bool phase_name_table_exists_ = false;
    SqlExecResult last_exec_;
    bool has_exec_result_ = false;
    bool exec_busy_ = false;

    // Export Update modal state
    std::string export_slug_ = "phasing_update";
    std::string export_title_;
    bool export_clear_phase_area_ = false;
    bool export_include_phase_name_ = false;

    // Modals & Popups
    ModalType active_modal_ = ModalType::None;
    DbConfig modal_db_;
    std::string modal_db_msg_;
    bool modal_db_ok_ = false;
    bool modal_db_busy_ = false;

    PopupType active_popup_ = PopupType::None;
    int popup_x_ = 100;
    int popup_y_ = 100;
    size_t popup_index_ = 0;
    int popup_cur_val_ = 0;
    std::string popup_filter_;

    // Toast
    std::string toast_msg_;
    std::string toast_kind_ = "info";
    std::chrono::steady_clock::time_point toast_until_;

    std::function<void()> toggle_fullscreen_;
    std::function<bool()> is_fullscreen_;
    std::vector<std::future<std::function<void()>>> pending_tasks_;
};

} // namespace phaser
