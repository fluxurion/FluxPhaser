#pragma once

#include "../core/PhaseTypes.h"
#include "../core/Storage.h"
#include "../db/MySqlClient.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/EventListener.h>

#include <cstdint>
#include <future>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace phaser {

enum class ActiveTab {
    Phases = 0,
    Terrain = 1,
    Spawns = 2,
    Audit = 3,
    Sql = 4,
};

enum class ActiveModal {
    None = 0,
    Db = 1,
    Options = 2,
    ImportSql = 3,
    NewZone = 4,
    QuestRange = 5,
};

enum class SpawnFilter {
    All = 0,
    Creatures = 1,
    GameObjects = 2,
    LegacyMask = 3,
    Unphased = 4,
};

class PhaserController {
public:
    PhaserController(Rml::Context* context, std::string ui_root);
    ~PhaserController();

    PhaserController(const PhaserController&) = delete;
    PhaserController& operator=(const PhaserController&) = delete;

    bool Initialize();
    void Tick();
    bool HandleGlobalKey(int sdl_keycode, bool ctrl);

    bool IsLightTheme() const { return settings_.theme == Theme::Light; }
    bool IsWelcomeView() const { return !has_workspace_; }

    void RunSmokeExercise();

private:
    class DomListener final : public Rml::EventListener {
    public:
        explicit DomListener(PhaserController* owner) : owner_(owner) {}
        void ProcessEvent(Rml::Event& event) override;
    private:
        PhaserController* owner_;
    };

    void BindEvents();
    void ApplyThemeClass();
    void RenderAll();
    void RenderSidebar();
    void RenderTopbar();
    void RenderContent();
    void RenderWelcome();
    void RenderPhasesTab();
    void RenderTerrainTab();
    void RenderSpawnsTab();
    void RenderAuditTab();
    void RenderSqlTab();
    void RenderModal();
    void RenderPopup();
    void RenderToast();

    void HandleClick(Rml::Element* target);
    void HandleChange(Rml::Element* target, const Rml::Event& event);

    // Actions
    void OpenSampleGilneas();
    void StartLoadZone(uint32_t zone_id, uint32_t map_id);
    void StartFetchZoneOverview();
    void StartLoadSpawns(uint32_t map_id, bool legacy_only);
    void StartApplyToDb();
    void StartTestDbConnection();
    void StartConnectDb();

    void ExportSqlToFile();
    void CopySqlToClipboard();
    void ImportSqlFromFile();
    void ImportSqlFromText(const std::string& sql);

    void AddPhaseDefinition();
    void RenumberPhaseEntries();
    void DuplicatePhase(size_t phase_idx);
    void MovePhase(size_t phase_idx, int delta);
    void DeletePhase(size_t phase_idx);

    void AddCondition(int32_t source_type, uint32_t source_group, int32_t source_entry, uint32_t else_group);
    void ApplyPreset(size_t phase_idx, int32_t source_type, int32_t source_entry, uint32_t else_group, const std::string& preset_kind);
    void ApplyQuickFix(const std::string& action, uint16_t fix_entry);

    void ApplyPhaseToSelectedSpawns(const std::string& phase_id);
    void ClearLegacyMaskOnSelectedSpawns();
    void MapMaskToPhaseId(uint32_t mask, const std::string& phase_id);

    std::vector<ConditionRow>& CondVecForType(int32_t source_type);
    const std::vector<ConditionRow>& CondVecForType(int32_t source_type) const;

    void ShowToast(const std::string& msg, const std::string& kind = "info");
    const std::string& T(const std::string& key) const;
    std::vector<size_t> FilteredSpawnIndices() const;

    Rml::Context* context_ = nullptr;
    Rml::ElementDocument* doc_ = nullptr;
    std::string ui_root_;
    std::unique_ptr<DomListener> listener_;

    Storage storage_;
    MySqlClient db_;
    AppSettings settings_;
    std::vector<RecentZone> recent_zones_;

    bool db_connected_ = false;
    std::vector<ZoneSummary> db_zones_;
    std::string zone_filter_;

    bool has_workspace_ = false;
    ZoneWorkspace ws_;
    ActiveTab active_tab_ = ActiveTab::Phases;
    ActiveModal active_modal_ = ActiveModal::None;

    // Sidebar load inputs
    std::string sidebar_zone_input_;
    std::string sidebar_map_input_;

    // UI transient state
    std::set<uint16_t> collapsed_phases_;
    std::map<int, std::string> preset_num_inputs_; // keyed by source_entry or -1 for terrain
    std::string new_phase_area_area_;
    std::string new_phase_area_phase_;
    std::string new_terrain_map_;
    std::string new_terrain_swap_;
    std::string new_wm_swap_;
    std::string new_wm_area_;
    std::string new_terrain_cond_entry_;

    // Spawns state
    SpawnFilter spawn_filter_ = SpawnFilter::All;
    std::string spawn_search_;
    std::set<uint64_t> selected_spawn_keys_; // high bit 63 = is_gameobject, low = guid
    std::string bulk_spawn_phase_id_;
    std::string map_mask_src_ = "2";
    std::string map_mask_dst_ = "170";
    std::string spawn_load_map_id_;

    // Modals transient state
    DbConfig db_draft_;
    std::string db_modal_status_;
    bool db_modal_success_ = false;
    bool db_busy_ = false;

    std::string import_sql_text_;
    std::string new_zone_id_input_;
    std::string new_zone_map_input_;

    // Quest Range Modal state
    int32_t qr_source_type_ = 23;
    int32_t qr_source_entry_ = 1;
    uint32_t qr_else_group_ = 0;
    std::string qr_start_quest_;
    std::string qr_end_quest_;
    bool qr_start_rewarded_ = true;

    // Floating Condition Type Popup
    bool cond_popup_open_ = false;
    int32_t cond_popup_source_type_ = 23;
    size_t cond_popup_index_ = 0;
    std::string cond_popup_filter_;
    float cond_popup_x_ = 260.0f;
    float cond_popup_y_ = 180.0f;

    // Toast
    std::string toast_msg_;
    std::string toast_kind_ = "info";
    int toast_ticks_left_ = 0;

    // Async DB futures
    struct OverviewResult { bool ok = false; std::vector<ZoneSummary> zones; std::string err; };
    struct WorkspaceLoadResult { bool ok = false; ZoneWorkspace ws; std::string err; };
    struct SpawnsLoadResult { bool ok = false; uint32_t map_id = 0; std::vector<SpawnPhaseRow> spawns; std::string err; };
    struct DbOpResult { bool ok = false; std::string msg; };

    std::future<OverviewResult> fut_overview_;
    bool pending_overview_ = false;

    std::future<WorkspaceLoadResult> fut_workspace_;
    bool pending_workspace_ = false;

    std::future<SpawnsLoadResult> fut_spawns_;
    bool pending_spawns_ = false;

    std::future<DbOpResult> fut_db_test_;
    bool pending_db_test_ = false;

    std::future<DbOpResult> fut_db_connect_;
    bool pending_db_connect_ = false;

    std::future<DbOpResult> fut_db_apply_;
    bool pending_db_apply_ = false;
};

} // namespace phaser
